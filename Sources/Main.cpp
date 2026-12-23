#include "Veilstone.hpp"
#include <clocale>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace veil {
namespace {
#ifdef _WIN32
constexpr char version[] = "Veilstone 0.1.0  ·  Windows x64";
#else
constexpr char version[] = "Veilstone 0.1.0  ·  macOS arm64";
constexpr int sourceRoot = AT_FDCWD;
bool readLine(std::string& text) { return static_cast<bool>(std::getline(std::cin, text)); }
#endif
constexpr char helpText[] = R"(
本地文件压缩加密   默认保留原件，不覆盖已有文件

  ./veilstone                              进入交互模式，可拖入路径
  ./veilstone encrypt 文件或文件夹 [-o 新文件]  压缩加密，默认输出随机名称
  ./veilstone verify 加密文件                 只验证密码和完整性
  ./veilstone decrypt 加密文件 [-o 新目录]    验证后还原，默认新建目录
  ./veilstone compare 原件 还原文件           逐字节比较两个普通文件

输出默认保存在输入旁边。一次处理一个文件或整个文件夹。
密码在终端隐藏输入。自动化时用 --password-stdin 从管道读取一行。
不要将密码放在命令行参数中。密码遗失无法重置。
)";

std::string units(uint64_t bytes) {
    const char* labels[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double amount = static_cast<double>(bytes);
    int i = 0;
    while (amount >= 1024 && i < 4) { amount /= 1024; ++i; }
    std::ostringstream result;
    result << std::fixed << std::setprecision(i == 0 ? 0 : 2) << amount << ' ' << labels[i];
    return result.str();
}

void note(const std::string& text) {
    if (::isatty(STDERR_FILENO)) std::cerr << "  " << text << '\n';
}

void report(const Stats& stats, uint64_t size, bool encrypted) {
    std::cerr << (encrypted ? "已加密" : "已还原") << "  " << stats.files << " 个文件  ·  "
              << stats.folders << " 个文件夹  ·  " << units(stats.bytes);
    if (encrypted) std::cerr << " → " << units(size);
    std::cerr << '\n';
}

void printPath(const fs::path& path) {
    const auto text = pathText(path);
    std::cout << (isatty(STDOUT_FILENO) ? display(text) : text) << std::endl;
}

// Also used by the portable Windows self-test, without an external comparison utility.
void compareFiles(const fs::path& left, const fs::path& right) {
    FD a = openSource(sourceRoot, fs::absolute(left));
    FD b = openSource(sourceRoot, fs::absolute(right));
    const auto beforeA = fileStatus(a.fd);
    const auto beforeB = fileStatus(b.fd);
    if (S_ISDIR(beforeA.st_mode) || S_ISDIR(beforeB.st_mode)) throw Error("只能比对普通文件。");
    struct Scratch {
        std::array<Byte, 65536> x{}, y{};
        ~Scratch() { sodium_memzero(x.data(), x.size()); sodium_memzero(y.data(), y.size()); }
    } buf;
    for (;;) {
        const auto leftBytes = readBlock(a.fd, buf.x.data(), buf.x.size());
        const auto rightBytes = readBlock(b.fd, buf.y.data(), buf.y.size());
        if (leftBytes != rightBytes || std::memcmp(buf.x.data(), buf.y.data(), leftBytes))
            throw Error("两个文件的内容不同。");
        if (!leftBytes) break;
    }
    requireUnchanged(a.fd, beforeA);
    requireUnchanged(b.fd, beforeB);
    std::cout << "比对通过  ·  两个文件逐字节一致。" << std::endl;
}

fs::path stripLastSlash(fs::path p) {
    while (!p.empty() && p != p.root_path() && p.filename().empty()) p = p.parent_path();
    return p;
}

Options parse(int argc, char** argv) {
    Options options{};
    const std::string action = argv[1];
    if (action == "encrypt") options.action = Action::Encrypt;
    else if (action == "decrypt") options.action = Action::Decrypt;
    else if (action == "verify") options.action = Action::Verify;
    else throw Error("未知命令，请运行 ./veilstone --help 查看用法。");

    bool literal = false;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (!literal && arg == "--") literal = true;
        else if (!literal && (arg == "-o" || arg == "--output")) {
            if (!options.output.empty() || ++i >= argc || !*argv[i]) throw Error("请指定一个输出路径。");
            options.output = textPath(argv[i]);
        } else if (!literal && arg == "--password-stdin") options.automated = true;
        else if (!literal && arg.starts_with('-')) throw Error("未知选项。路径以 - 开头时请在它前面加 --。");
        else if (!options.input.empty()) throw Error("每次请选择一项，多个文件可放入同一文件夹。");
        else options.input = textPath(arg);
    }
    if (options.input.empty()) throw Error("缺少输入路径，运行 ./veilstone --help 查看用法。");
    if (options.action == Action::Verify && !options.output.empty()) throw Error("校验不需要输出路径。");
    return options;
}

// Terminal inserts shell-escaped paths when a file is dragged in. Never evaluate shell input.
fs::path dropped(std::string str) {
    while (!str.empty() && str.back() == ' ') str.pop_back();
    if (str.size() >= 2 && (str.front() == '\'' || str.front() == '"') && str.front() == str.back())
        str = str.substr(1, str.size() - 2);
#ifdef _WIN32
    return textPath(str);
#else
    std::error_code ec;
    if (fs::exists(str, ec)) return str;
    std::string result;
    for (size_t i = 0; i < str.size(); ++i) {
        if (str[i] == '\\' && i + 1 < str.size()) ++i;
        result += str[i];
    }
    return result;
#endif
}

void interactive() {
    std::cerr << "\n  " << version << "\n  本地处理  ·  保留原件  ·  忘记密码无法恢复\n";
    fs::path recent;
    while (true) {
        checkCancelled();
        std::cerr << "\n  1  压缩加密     2  解密还原     3  校验文件     Q  退出\n  选择操作 [1]  ";
        std::string choice, text;
        if (!readLine(choice) || choice == "Q" || choice == "q") return;
        Options options{};
        if (choice.empty() || choice == "1") options.action = Action::Encrypt;
        else if (choice == "2") options.action = Action::Decrypt;
        else if (choice == "3") options.action = Action::Verify;
        else { std::cerr << "  请输入 1、2、3 或 Q。\n"; continue; }
        const bool reuse = options.action != Action::Encrypt && !recent.empty();
        std::cerr << ((options.action == Action::Encrypt) ? "  拖入一个文件或文件夹" : "  拖入加密文件");
        if (reuse) std::cerr << "（直接回车使用 " << display(pathText(recent.filename())) << "）";
        std::cerr << "，按回车继续  ";
        if (!readLine(text)) return;
        if (text.empty() && !reuse) continue;
        try {
            options.input = text.empty() ? recent : dropped(text);
            const auto result = run(options);
            recent = options.action == Action::Encrypt ? result : options.input;
        } catch (const std::exception& error) {
            checkCancelled();
            std::cerr << "  未完成  " << display(error.what()) << '\n';
        }
    }
}
} // namespace

fs::path run(Options opts) {
    const bool encrypt = opts.action == Action::Encrypt;
    const bool verify = opts.action == Action::Verify;
    auto src = stripLastSlash(fs::absolute(opts.input));
    if (src.filename() == "." || src.filename() == "..") src = fs::canonical(src);
    if (src.filename().empty()) throw Error("请选择单个文件或文件夹。");
    auto input = openSource(sourceRoot, src);
    const auto initial = fileStatus(input.fd);
    const bool folder = S_ISDIR(initial.st_mode);
    if (folder && !encrypt) throw Error("请选择单个加密文件。");

    if (encrypt) {
        Destination out(opts.output.empty() ? src.parent_path() / randomName() : opts.output);
        if (folder) out.rejectInside(input.fd);
        Password password;
        password.read(opts.automated, true);
        note("正在压缩并加密…");
        Staging stage(out, false);
        Encoder stream(stage.handle.fd, password);
        sodium_memzero(password.value.data(), password.value.size());
        auto stats = pack(input.fd, pathText(src.filename()), stream);
        auto size = fileStatus(stage.handle.fd).st_size;
        stage.publish();
        report(stats, size, true);
        printPath(out.path);
        return out.path;
    }

    Salt salt{};
    Header header{};
    if (readBlock(input.fd, salt.data(), salt.size()) != salt.size() ||
        readBlock(input.fd, header.data(), header.size()) != header.size() ||
        initial.st_size < static_cast<off_t>(salt.size() + header.size() + overhead))
        throw Error("输入过短，无法读取完整的加密文件。");

    Password password;
    password.read(opts.automated, false);
    note("正在验证密码和完整性…");
    const Key key(password, salt);
    sodium_memzero(password.value.data(), password.value.size());
    // Authenticate the entire source before staging any plaintext. A second
    // authenticated pass prevents a file swap or edit between verification and extraction.
    Decoder(input.fd, header, key).verify();
    requireUnchanged(input.fd, initial);
    if (verify) {
        std::cout << "校验通过  ·  密码正确，加密数据完整。" << std::endl;
        return {};
    }
    checkCancelled();
    Destination out(opts.output.empty() ? src.parent_path() / ("restored-" + randomName().substr(0, 8))
                                        : stripLastSlash(opts.output));
#ifdef _WIN32
    if (::_lseeki64(input.fd, static_cast<int64_t>(salt.size() + header.size()), SEEK_SET) < 0)
#else
    if (::lseek(input.fd, static_cast<off_t>(salt.size() + header.size()), SEEK_SET) < 0)
#endif
        ioError("无法重新读取加密文件");
    note("校验通过，正在还原…");
    Staging stage(out, true);
    Decoder stream(input.fd, header, key);
    const auto stats = unpack(stream, stage.handle.fd);
    requireUnchanged(input.fd, initial);
    stage.publish();
    report(stats, 0, false);
    printPath(out.path);
    return out.path;
}
} // namespace veil

#ifdef _WIN32
int wmain(int argc, wchar_t** raw) {
#else
int main(int argc, char** argv) {
#endif
    using namespace veil;
    try {
#ifdef _WIN32
        std::setlocale(LC_ALL, ".UTF8");
        std::vector<std::string> arguments;
        std::vector<char*> pointers;
        for (int i = 0; i < argc; ++i) arguments.emplace_back(utf8(raw[i]));
        for (auto& arg : arguments) pointers.push_back(arg.data());
        char** argv = pointers.data();
#else
        if (!std::setlocale(LC_ALL, "en_US.UTF-8")) std::setlocale(LC_ALL, "");
#endif
        installSignals();
        if (sodium_init() < 0) throw Error("无法初始化 libsodium。");
        if (argc == 1 && ::isatty(STDIN_FILENO)) interactive();
        else if (argc == 1 || std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h") {
            std::string help(helpText);
#ifdef _WIN32
            for (size_t i = 0; (i = help.find("./veilstone", i)) != std::string::npos; )
                help.replace(i, 11, ".\\veilstone.exe");
#endif
            std::cout << version << '\n' << help;
        }
        else if (std::string(argv[1]) == "--version") std::cout << version << '\n';
        else if (std::string(argv[1]) == "compare") {
            if (argc != 4) throw Error("请在 compare 后提供原件和还原文件的路径。");
            compareFiles(textPath(argv[2]), textPath(argv[3]));
        }
        else run(parse(argc, argv));
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Veilstone  ·  " << display(e.what()) << '\n';
        return 1;
    }
}
