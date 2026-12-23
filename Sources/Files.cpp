#include "Veilstone.hpp"
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <sys/resource.h>

namespace veil {
namespace {
std::atomic<bool> interrupted{false};
static_assert(std::atomic<bool>::is_always_lock_free);
void stop(int) { interrupted = true; }
constexpr int directoryFlags = O_CLOEXEC | O_RDONLY | O_DIRECTORY | O_NOFOLLOW;

bool same(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

bool sameTime(timespec a, timespec b) {
    return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec;
}

void ensureUnused(int dir, const fs::path& name) {
    struct stat st{};
    if (::fstatat(dir, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0)
        throw Error("目标已存在，未覆盖。请换一个输出名称。");
    if (errno != ENOENT) ioError("无法检查目标路径");
}
} // namespace

void installSignals() {
    ::umask(0077);
    struct rlimit noCore{0, 0};
    ::setrlimit(RLIMIT_CORE, &noCore);
    struct sigaction action{};
    action.sa_handler = stop;
    sigemptyset(&action.sa_mask);
    for (const int sig : {SIGINT, SIGTERM, SIGHUP}) ::sigaction(sig, &action, nullptr);
}

void setCancelled(bool value) { interrupted = value; }

void checkCancelled() {
    if (interrupted) throw Error("操作已取消。");
}

[[noreturn]] void ioError(const std::string& context) {
    const int err = errno;
    checkCancelled();
    throw Error(context + " (" + std::strerror(err) + ")");
}

std::string display(const std::string& raw) {
    std::string result;
    for (unsigned char c : raw) {
        if (c < 32 || c == 127) result += '?';
        else result += static_cast<char>(c);
    }
    return result;
}

std::string randomName() {
    Byte r[10];
    char hex[sizeof r * 2 + 1];
    randombytes_buf(r, sizeof r);
    sodium_bin2hex(hex, sizeof hex, r, sizeof r);
    return hex;
}

void FD::finish() {
    if (::fsync(fd) != 0) ioError("无法同步输出文件");
    if (::close(std::exchange(fd, -1)) != 0) ioError("无法关闭输出文件");
}

struct stat fileStatus(int fd) {
    struct stat st{};
    if (::fstat(fd, &st)) ioError("无法读取文件属性");
    return st;
}

void requireUnchanged(int fd, const struct stat& before) {
    const auto after = fileStatus(fd);
    // macOS can attach access metadata to a folder on first use. Track its
    // directory entries via size/mtime, and retain the ctime guard on file data.
    if (before.st_size != after.st_size || !sameTime(before.st_mtimespec, after.st_mtimespec) ||
        (!S_ISDIR(before.st_mode) && !sameTime(before.st_ctimespec, after.st_ctimespec)))
        throw Error("处理期间源文件或目录发生变化，请重试。");
}

void writeAll(int fd, const void* bytes, size_t length) {
    const Byte* p = static_cast<const Byte*>(bytes);
    while (length) {
        checkCancelled();
        const ssize_t n = ::write(fd, p, length);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) ioError("写入失败");
        if (n == 0) throw Error("无法继续写入。");
        length -= static_cast<size_t>(n);
        p += n;
    }
}

size_t readBlock(int fd, void* bytes, size_t capacity) {
    size_t count = 0;
    while (count < capacity) {
        checkCancelled();
        const ssize_t n = ::read(fd, static_cast<Byte*>(bytes) + count, capacity - count);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) ioError("读取失败");
        if (!n) break;
        count += static_cast<size_t>(n);
    }
    return count;
}

FD openSource(int parent, const fs::path& name) {
    struct stat st{};
    if (::fstatat(parent, name.c_str(), &st, AT_SYMLINK_NOFOLLOW)) ioError("无法访问 " + display(name));
    if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))
        throw Error("暂不支持符号链接或特殊文件，已停止处理 " + display(name));
    FD input(::openat(parent, name.c_str(), O_CLOEXEC | O_RDONLY | O_NOFOLLOW | O_NONBLOCK));
    if (input.fd < 0) ioError("无法打开 " + display(name));
    const auto opened = fileStatus(input.fd);
    if (!same(opened, st) || (st.st_mode & S_IFMT) != (opened.st_mode & S_IFMT))
        throw Error("输入路径已变化，请重试。");
    return input;
}

Destination::Destination(fs::path target) : path(fs::absolute(target)), parent(-1) {
    const auto name = path.filename();
    if (name.empty() || name == "." || name == "..")
        throw Error("输出需要指定一个尚不存在的名称。");
    path = fs::canonical(path.parent_path()) / name;
    parent.fd = ::open(path.parent_path().c_str(), directoryFlags);
    if (parent.fd < 0) ioError("无法打开保存位置，请选择可写入的文件夹");
    ensureUnused(parent.fd, name);
}

void Destination::rejectInside(int inputDir) const {
    const auto root = fileStatus(inputDir);
    FD here(::dup(parent.fd));
    while (true) {
        const auto now = fileStatus(here.fd);
        if (same(now, root)) throw Error("请将输出放在源文件夹之外。");
        // Only identity is needed to reject a destination inside the input.
        // Do not request permission to list the contents of every ancestor.
        FD up(::openat(here.fd, "..", O_SEARCH | O_NOFOLLOW | O_CLOEXEC));
        if (up.fd < 0) ioError("无法确认输出位置");
        if (same(now, fileStatus(up.fd))) return;
        std::swap(here.fd, up.fd);
    }
}

Staging::Staging(const Destination& out, bool dir)
    : dest(out), name(".veilstone-" + randomName() + ".tmp"), directory(dir), handle(-1) {
    const int parent = dest.parent.fd;
    if (dir) {
        if (::mkdirat(parent, name.c_str(), 0700)) ioError("无法创建还原目录");
        handle.fd = ::openat(parent, name.c_str(), directoryFlags);
        if (handle.fd < 0) {
            ::unlinkat(parent, name.c_str(), AT_REMOVEDIR);
            ioError("无法打开还原目录");
        }
    } else {
        handle.fd = ::openat(parent, name.c_str(), O_CLOEXEC | O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (handle.fd < 0) ioError("无法创建压缩包");
    }
    pending = true;
}

Staging::~Staging() {
    if (!pending) return;
    std::error_code ec;
    const fs::path temp = dest.path.parent_path() / name;
    if (directory) {
        struct stat referenced{}, current{};
        if (::fstat(handle.fd, &referenced) || ::lstat(temp.c_str(), &current) || !same(referenced, current)) {
            std::cerr << "临时目录已变化，未清理 " << display(temp) << '\n';
            return;
        }
        fs::remove_all(temp, ec);
    } else if (::unlinkat(dest.parent.fd, name.c_str(), 0) && errno != ENOENT) {
        ec.assign(errno, std::generic_category());
    }
    if (ec) std::cerr << "请检查未清理的临时项目 " << display(temp) << '\n';
}

void Staging::publish() {
    checkCancelled();
    if (!directory) handle.finish();
    const int parent = dest.parent.fd;
    checkCancelled();
    if (::renameatx_np(parent, name.c_str(), parent, dest.path.filename().c_str(), RENAME_EXCL)) {
        if (errno == EEXIST) throw Error("目标已被占用，没有覆盖已有内容。");
        ioError("无法安全地保存结果");
    }
    pending = false;
    if (::fsync(parent) != 0)
        std::cerr << "提示  已完成写入，但文件系统未确认目录同步。请保留原件。\n";
}
} // namespace veil
