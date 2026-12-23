#include "Veilstone.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>
#ifndef _WIN32
#include <termios.h>
#endif

namespace veil {
namespace {
constexpr Byte context[] = "Veilstone/v1/tar+zstd";
constexpr unsigned char messageTag = crypto_secretstream_xchacha20poly1305_TAG_MESSAGE;
constexpr unsigned char finalTag = crypto_secretstream_xchacha20poly1305_TAG_FINAL;
constexpr char authenticationError[] = "验证失败。请检查密码，或确认输入是完整的 Veilstone v1 文件。";

#ifndef _WIN32
class HiddenInput {
    termios saved{};
    bool active = false;
public:
    HiddenInput(bool automated, const char* prompt) {
        if (automated) {
            if (isatty(STDIN_FILENO)) throw Error("请省略 --password-stdin，使用隐藏输入。");
            return;
        }
        if (tcgetattr(STDIN_FILENO, &saved))
            throw Error("请在交互终端中运行，或通过 --password-stdin 从管道读取密码。");
        termios hidden = saved;
        hidden.c_lflag &= ~(ECHO | ECHONL);
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &hidden)) ioError("无法关闭终端回显，已停止");
        active = true;
        std::cerr << prompt << std::flush;
    }
    ~HiddenInput() {
        if (!active) return;
        while (tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved) < 0 && errno == EINTR) {}
        std::cerr << '\n';
    }
};

#endif
void readOne(Password& password, bool automated, const char* prompt) {
#ifdef _WIN32
    if (!automated) {
        readWindowsPassword(password, prompt);
        return;
    }
    if (isatty(STDIN_FILENO)) throw Error("请省略 --password-stdin，使用隐藏输入。");
#else
    HiddenInput terminal(automated, prompt);
#endif
    char* dst = password.value.data();
    while (password.size < password.value.size() - 1) {
        char& c = dst[password.size];
        if (!readBlock(STDIN_FILENO, &c, 1) || c == '\n') break;
        if (!c) throw Error("密码不能包含 NUL 字符。");
        ++password.size;
    }
    if (password.size && dst[password.size - 1] == '\r') --password.size;
    checkCancelled();
    if (!password.size) throw Error("密码不能为空。");
    if (password.size > 1024) throw Error("密码不能超过 1024 字节。");
}
} // namespace

void Password::read(bool automated, bool creating) {
    readOne(*this, automated, creating ? "设置密码（输入时隐藏）  " : "输入密码（输入时隐藏）  ");
    if (creating && !automated) {
        Password repeat;
        readOne(repeat, false, "再次输入密码          ");
        if (size != repeat.size || sodium_memcmp(value.data(), repeat.value.data(), size))
            throw Error("两次密码不一致，没有生成文件。");
    }
    if (creating && size < 12)
        std::cerr << "提醒  密码较短，重要文件建议使用随机生成的长密码。\n";
}

Key::Key(const Password& pass, const Salt& salt) {
    // Do not use mutable library defaults. Changing these parameters requires a new reader.
    if (crypto_pwhash(bytes.data(), bytes.size(), pass.value.data(), pass.size, salt.data(),
                      3, 128ULL * 1024 * 1024, crypto_pwhash_ALG_ARGON2ID13) != 0) {
        sodium_memzero(bytes.data(), bytes.size());
        throw Error("无法派生密钥，操作需要约 128 MiB 可用内存。");
    }
}

Stream::~Stream() {
    sodium_memzero(&state, sizeof state);
    sodium_memzero(plain.data(), plain.size());
}

Encoder::Encoder(int file, const Password& password) : Stream(file) {
    Salt salt{};
    Header header{};
    randombytes_buf(salt.data(), salt.size());
    Key key(password, salt);
    if (crypto_secretstream_xchacha20poly1305_init_push(&state, header.data(), key.bytes.data()))
        throw Error("无法初始化加密流。");
    writeAll(fd, salt.data(), salt.size());
    writeAll(fd, header.data(), header.size());
}

void Encoder::push(bool final) {
    unsigned long long n = 0;
    if (crypto_secretstream_xchacha20poly1305_push(&state, cipher.data(), &n,
            plain.data(), used, context, sizeof context - 1, final ? finalTag : messageTag))
        throw Error("加密失败。");
    writeAll(fd, cipher.data(), n);
    used = 0;
}

void Encoder::append(const void* input, size_t size) {
    const auto* src = static_cast<const Byte*>(input);
    while (size) {
        const size_t take = std::min(size, blockSize - used);
        std::memcpy(plain.data() + used, src, take);
        used += take;
        size -= take;
        src += take;
        if (used == blockSize) push(false);
    }
}

Decoder::Decoder(int file, const Header& header, const Key& key) : Stream(file) {
    if (crypto_secretstream_xchacha20poly1305_init_pull(&state, header.data(), key.bytes.data()))
        throw Error(authenticationError);
}

// Every full record must be MESSAGE. Only the short record may be FINAL.
// For exact multiples of blockSize we require an authenticated, empty final record.
std::span<const Byte> Decoder::next() {
    if (ended) return {};
    const size_t n = readBlock(fd, cipher.data(), cipher.size());
    unsigned long long length = 0;
    unsigned char tag = 0;
    if (n < overhead ||
        crypto_secretstream_xchacha20poly1305_pull(&state, plain.data(), &length, &tag,
            cipher.data(), n, context, sizeof context - 1) != 0 ||
        tag != (n == cipher.size() ? messageTag : finalTag))
        throw Error(authenticationError);
    ended = tag == finalTag;
    return {plain.data(), static_cast<size_t>(length)};
}

void Decoder::verify() {
    while (!ended) next();
}
} // namespace veil
