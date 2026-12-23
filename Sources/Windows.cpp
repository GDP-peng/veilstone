#include "Veilstone.hpp"
#include <windows.h>
#include <sddl.h>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <streambuf>

namespace veil {
namespace {
volatile LONG stopped = 0;
BOOL WINAPI control(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    InterlockedExchange(&stopped, 1);
    return TRUE;
}
// Write Unicode directly on a real console. When redirected, keep stdout/stderr UTF-8.
// This leaves the user's console code page untouched.
class ConsoleOutput : public std::streambuf {
    std::ostream& stream;
    HANDLE output;
    std::streambuf* original = nullptr;
public:
    ConsoleOutput(std::ostream& out, DWORD id) : stream(out), output(GetStdHandle(id)) {
        DWORD mode;
        if (GetConsoleMode(output, &mode)) original = stream.rdbuf(this);
    }
    ~ConsoleOutput() override {
        if (original) stream.rdbuf(original);
    }
    std::streamsize xsputn(const char* s, std::streamsize n) override {
        const auto text = wide(std::string_view(s, static_cast<size_t>(n)));
        size_t pos = 0;
        while (pos < text.size()) {
            DWORD count = 0;
            if (!WriteConsoleW(output, text.data() + pos, static_cast<DWORD>(text.size() - pos),
                               &count, nullptr) || !count) return 0;
            pos += count;
        }
        return n;
    }
    int_type overflow(int_type c) override {
        if (traits_type::eq_int_type(c, traits_type::eof())) return traits_type::not_eof(c);
        const char ch = traits_type::to_char_type(c);
        return xsputn(&ch, 1) == 1 ? c : traits_type::eof();
    }
};

[[noreturn]] void winError(const std::string& message) {
    const auto code = GetLastError();
    checkCancelled();
    if (code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS)
        throw Error("目标已存在或包含同名条目，没有覆盖已有内容。");
    if (code == ERROR_DISK_FULL) throw Error("磁盘剩余空间不足。");
    throw Error(message + "（Windows " + std::to_string(code) + "）");
}

struct ConsoleMode {
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD saved = 0;
    explicit ConsoleMode(bool secret) {
        if (!GetConsoleMode(input, &saved))
            throw Error("请在 Windows 终端中输入，或使用 --password-stdin 从管道读取密码。");
        DWORD flags = saved | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT;
        if (secret) flags &= ~ENABLE_ECHO_INPUT;
        if (!SetConsoleMode(input, flags)) winError("无法设置终端输入模式");
    }
    ~ConsoleMode() { SetConsoleMode(input, saved); }
};

// Keep passwords out of narrow code pages and restore the console on every exit path.
struct InputLine {
    std::vector<wchar_t> data = std::vector<wchar_t>(32768);
    DWORD length = 0;
    ~InputLine() { sodium_memzero(data.data(), data.size() * sizeof(wchar_t)); }
    bool read(const char* prompt = nullptr) {
        ConsoleMode console(prompt != nullptr);
        if (prompt) std::cerr << prompt << std::flush;
        BOOL ok = ReadConsoleW(console.input, data.data(), static_cast<DWORD>(data.size()), &length, nullptr);
        if (prompt) std::cerr << '\n';
        checkCancelled();
        if (!ok || !length) return false;
        if (data[length-1] != L'\n' && data[length-1] != L'\r') throw Error("输入过长。");
        while (length && (data[length-1] == L'\n' || data[length-1] == L'\r')) --length;
        if (std::find(data.begin(), data.begin() + length, L'\0') != data.begin() + length)
            throw Error("输入不能包含 NUL。");
        return true;
    }
};

HANDLE native(int fd) { return reinterpret_cast<HANDLE>(_get_osfhandle(fd)); }

FD adopt(HANDLE handle, bool writing = false) {
    if (handle == INVALID_HANDLE_VALUE) winError("无法打开文件或目录");
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle),
                                  _O_BINARY | _O_NOINHERIT | (writing ? _O_WRONLY : _O_RDONLY));
    if (fd < 0) { CloseHandle(handle); ioError("无法分配文件描述符"); }
    return FD(fd);
}

fs::path extended(const fs::path& input) {
    auto s = input.lexically_normal().wstring();
    if (s.starts_with(LR"(\\.\)") || s.starts_with(LR"(\\?\GLOBALROOT)"))
        throw Error("不支持设备路径。");
    if (s.starts_with(LR"(\\?\)")) return s;
    if (s.starts_with(LR"(\\)")) return LR"(\\?\UNC\)" + s.substr(2);
    return LR"(\\?\)" + s;
}

FD openPath(const fs::path& path, bool parentOnly = false) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) winError("找不到路径或无权访问 " + display(pathText(path)));
    if (attr & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))
        throw Error("暂不支持链接、目录联接和其他重解析点。");
    const bool dir = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (parentOnly && !dir) throw Error("输出的上级路径不是目录。");
    // Pin directories and prevent replacement. Deny concurrent writers of file data.
    FD result = adopt(CreateFileW(path.c_str(), dir ? FILE_READ_ATTRIBUTES | FILE_LIST_DIRECTORY : GENERIC_READ,
                         FILE_SHARE_READ | (dir ? FILE_SHARE_WRITE : 0), nullptr, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (GetFileType(native(result.fd)) != FILE_TYPE_DISK ||
        S_ISDIR(fileStatus(result.fd).st_mode) != dir)
        throw Error("输入路径已变化或不是普通文件。");
    return result;
}

// Give the current user and SYSTEM access. Child files inherit this ACL on NTFS.
class PrivateSecurity {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
public:
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};
    PrivateSecurity() {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) winError("无法获取用户身份");
        alignas(TOKEN_USER) Byte bytes[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
        DWORD size = 0;
        BOOL ok = GetTokenInformation(token, TokenUser, bytes, sizeof bytes, &size);
        CloseHandle(token);
        if (!ok) winError("无法读取用户身份");
        LPWSTR sid = nullptr;
        if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes)->User.Sid, &sid))
            winError("无法转换用户身份");
        std::wstring sddl = std::wstring(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;") + sid + L")";
        LocalFree(sid);
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr))
            winError("无法设置输出权限");
        attributes.lpSecurityDescriptor = descriptor;
    }
    ~PrivateSecurity() { LocalFree(descriptor); }
};

FD createNew(const fs::path& path, bool directory, SECURITY_ATTRIBUTES* security) {
    if (!directory)
        return adopt(CreateFileW(path.c_str(), GENERIC_WRITE | FILE_READ_ATTRIBUTES, 0, security,
                                 CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr), true);
    if (!CreateDirectoryW(path.c_str(), security)) winError("无法创建新目录");
    try { return openPath(path, true); }
    catch (...) { RemoveDirectoryW(path.c_str()); throw; }
}

uint64_t pair64(DWORD high, DWORD low) {
    return (static_cast<uint64_t>(high) << 32) | low;
}
constexpr int64_t epoch = 116444736000000000LL;
} // namespace

std::string utf8(std::wstring_view input) {
    if (input.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()),
                                nullptr, 0, nullptr, nullptr);
    if (!n) throw Error("不是有效的 Unicode 文本。");
    std::string text(n, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()),
                             text.data(), n, nullptr, nullptr)) winError("文本转换失败");
    return text;
}
std::wstring wide(std::string_view input) {
    if (input.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()), nullptr, 0);
    if (!n) throw Error("不是有效的 UTF-8 路径。");
    std::wstring text(n, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()), text.data(), n))
        winError("路径转换失败");
    return text;
}
bool readLine(std::string& text) {
    InputLine line;
    if (!line.read()) return false;
    text = utf8({line.data.data(), line.length});
    return true;
}
void readWindowsPassword(Password& password, const char* prompt) {
    InputLine line;
    if (!line.read(prompt)) throw Error("未收到密码输入，操作已停止。");
    if (!line.length) return;
    int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, line.data.data(), line.length,
                                  password.value.data(), 1024, nullptr, nullptr);
    if (!size) throw Error("密码应为有效的 Unicode 文本，最多 1024 个 UTF-8 字节。");
    password.size = static_cast<size_t>(size);
}

void installSignals() {
    SetConsoleCtrlHandler(control, TRUE);
    static ConsoleOutput out(std::cout, STD_OUTPUT_HANDLE);
    static ConsoleOutput err(std::cerr, STD_ERROR_HANDLE);
    _setmode(STDIN_FILENO, _O_BINARY);
}
void setCancelled(bool value) { InterlockedExchange(&stopped, value ? 1 : 0); }
void checkCancelled() {
    if (InterlockedCompareExchange(&stopped, 0, 0)) throw Error("操作已取消。");
}
[[noreturn]] void ioError(const std::string& context) {
    checkCancelled();
    throw Error(context + " (" + std::strerror(errno) + ")");
}
std::string display(const std::string& raw) {
    std::string text = raw;
    for (char& c : text) if (static_cast<unsigned char>(c) < 32 || c == 127) c = '?';
    return text;
}
std::string randomName() {
    Byte r[10];
    char hex[sizeof r * 2 + 1];
    randombytes_buf(r, sizeof r);
    sodium_bin2hex(hex, sizeof hex, r, sizeof r);
    return hex;
}

void FD::finish() {
    if (_commit(fd) != 0) ioError("无法同步文件");
    if (_close(std::exchange(fd, -1))) ioError("无法关闭文件");
}
void writeAll(int fd, const void* bytes, size_t length) {
    auto* p = static_cast<const Byte*>(bytes);
    while (length) {
        checkCancelled();
        int n = _write(fd, p, static_cast<unsigned>(length));
        if (n <= 0) ioError("写入失败");
        p += n;
        length -= n;
    }
}
size_t readBlock(int fd, void* bytes, size_t capacity) {
    size_t spent = 0;
    while (spent < capacity) {
        checkCancelled();
        int n = _read(fd, static_cast<Byte*>(bytes) + spent, static_cast<unsigned>(capacity - spent));
        if (n < 0) ioError("读取失败");
        if (!n) break;
        spent += n;
    }
    return spent;
}

FileInfo fileStatus(int fd) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(native(fd), &info)) winError("无法读取文件属性");
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))
        throw Error("不支持重解析点或设备。");
    const auto size = pair64(info.nFileSizeHigh, info.nFileSizeLow);
    const auto ft = pair64(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime);
    if (size > INT64_MAX || ft > INT64_MAX) throw Error("文件大小或时间超出范围。");
    int64_t ticks = static_cast<int64_t>(ft) - epoch;
    auto sec = ticks / 10000000, rem = ticks % 10000000;
    if (rem < 0) { --sec; rem += 10000000; }
    const unsigned mode = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? _S_IFDIR : _S_IFREG;
    return {static_cast<int64_t>(size), mode, {static_cast<time_t>(sec), static_cast<long>(rem * 100)},
            info.dwVolumeSerialNumber, pair64(info.nFileIndexHigh, info.nFileIndexLow), ft};
}
void setModified(int fd, int64_t seconds, long nsec) {
    if (seconds < -11644473600LL || seconds > 910692730084LL || nsec < 0 || nsec >= 1000000000)
        throw Error("归档时间超出 Windows 支持的范围。");
    auto ticks = static_cast<uint64_t>(seconds + 11644473600LL) * 10000000 + nsec / 100;
    FILETIME time{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
    if (!SetFileTime(native(fd), nullptr, nullptr, &time)) winError("无法设置修改时间");
}
void requireUnchanged(int fd, const FileInfo& before) {
    const auto after = fileStatus(fd);
    if (before.index != after.index || before.volume != after.volume ||
        before.st_size != after.st_size || before.modified != after.modified)
        throw Error("处理期间源文件或目录发生变化，请重试。");
}

fs::path handlePath(int fd) {
    std::wstring path(32768, L'\0');
    const auto n = GetFinalPathNameByHandleW(native(fd), path.data(), static_cast<DWORD>(path.size()), FILE_NAME_NORMALIZED);
    if (!n || n >= path.size()) winError("无法确定实际路径");
    path.resize(n);
    return fs::path(path);
}

void checkComponent(const std::wstring& leaf) {
    if (leaf.empty() || leaf.size() > 255 || leaf.back() == L'.' || leaf.back() == L' ' ||
        leaf.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos ||
        std::any_of(leaf.begin(), leaf.end(), [](wchar_t c) { return c < 32; }))
        throw Error("文件名包含 Windows 不支持的字符或路径成分。");
    std::wstring stem = leaf.substr(0, leaf.find(L'.'));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    for (auto& c : stem) if (c >= L'a' && c <= L'z') c -= 32;
    if (stem == L"CON" || stem == L"AUX" || stem == L"PRN" || stem == L"NUL" ||
        stem == L"CONIN$" || stem == L"CONOUT$" ||
        (stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
         std::wstring_view(L"0123456789¹²³").find(stem[3]) != std::wstring_view::npos))
        throw Error("Windows 不允许使用设备保留名。");
}

FD openSource(int parent, const fs::path& name) {
    checkComponent(name.filename().wstring());
    if (parent == sourceRoot) return openPath(extended(name));
    if (name != name.filename()) throw Error("无效的子目录路径。");
    return openPath(handlePath(parent) / name);
}
FD windowsTarget(int parent, const std::string& name, bool dir) {
    const auto leaf = wide(name);
    checkComponent(leaf);
    return createNew(handlePath(parent) / leaf, dir, nullptr);
}

Destination::Destination(fs::path target)
    : path(fs::absolute(target).lexically_normal()), parent(-1) {
    checkComponent(path.filename().wstring());
    FD dir = openPath(extended(path.parent_path()), true);
    std::swap(parent.fd, dir.fd);
    const auto dest = handlePath(parent.fd) / path.filename();
    if (GetFileAttributesW(dest.c_str()) != INVALID_FILE_ATTRIBUTES)
        throw Error("目标已存在，未覆盖。请换一个输出名称。");
    if (GetLastError() != ERROR_FILE_NOT_FOUND) winError("无法确认输出位置");
}

void Destination::rejectInside(int inputDir) const {
    std::wstring source = handlePath(inputDir).wstring() + L"\\";
    std::wstring target = handlePath(parent.fd).wstring() + L"\\";
    const int n = static_cast<int>(source.size());
    if (target.size() >= source.size() && CompareStringOrdinal(source.data(), n, target.data(), n, TRUE) == CSTR_EQUAL)
        throw Error("请将输出放在源文件夹之外。");
}

Staging::Staging(const Destination& out, bool dir)
    : dest(out), name(".veilstone-" + randomName() + ".tmp"), directory(dir), handle(-1) {
    PrivateSecurity security;
    FD created = createNew(handlePath(dest.parent.fd) / textPath(name), dir, &security.attributes);
    std::swap(handle.fd, created.fd);
    pending = true;
}
Staging::~Staging() {
    if (!pending) return;
    try {
        auto tmp = handlePath(dest.parent.fd) / textPath(name);
        if (handle.fd != -1) _close(std::exchange(handle.fd, -1));
        std::error_code ec;
        if (directory) fs::remove_all(tmp, ec);
        else fs::remove(tmp, ec);
        if (ec) std::cerr << "请检查未清理的临时项目 " << display(name) << '\n';
    } catch (...) {
        std::cerr << "请检查未清理的临时项目 " << display(name) << '\n';
    }
}
void Staging::publish() {
    checkCancelled();
    const auto dir = handlePath(dest.parent.fd);
    const auto tmp = dir / textPath(name);
    const auto target = dir / dest.path.filename();
    if (!directory) handle.finish();
    else _close(std::exchange(handle.fd, -1));
    checkCancelled();
    // No MOVEFILE_REPLACE_EXISTING. Concurrently created destinations must win.
    if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) winError("无法安全保存结果");
    pending = false;
}
} // namespace veil
