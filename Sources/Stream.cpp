#include "Veilstone.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>
#ifndef _WIN32
#include <termios.h>
#endif

namespace veil {
namespace {
constexpr Byte context[] = "Veilstone/v2/tar+zstd";
constexpr unsigned char messageTag = crypto_secretstream_xchacha20poly1305_TAG_MESSAGE;
constexpr unsigned char finalTag = crypto_secretstream_xchacha20poly1305_TAG_FINAL;
constexpr char authenticationError[] = "验证失败。请检查密码，或确认输入是完整的 Veilstone v2 压缩包。";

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
        if (!readBlock(STDIN_FILENO, &c, 1)) {
            if (!automated || !password.size) throw Error("未收到密码输入，操作已停止。");
            break;
        }
        if (c == '\n') break;
        if (!c) throw Error("密码不能包含 NUL 字符。");
        ++password.size;
    }
    if (password.size && dst[password.size - 1] == '\r') --password.size;
    checkCancelled();
    if (password.size > 1024) throw Error("密码不能超过 1024 字节。");
}
} // namespace

void Password::read(bool automated, bool creating) {
    readOne(*this, automated, creating ? "设置密码          " : "输入密码          ");
    if (!size) throw Error("密码不能为空。");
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
    if (!pass.size) throw Error("密码不能为空。");
    // Do not use mutable library defaults. Changing these parameters requires a new reader.
    if (crypto_pwhash(bytes.data(), bytes.size(), pass.value.data(), pass.size, salt.data(),
                      3, 128ULL * 1024 * 1024, crypto_pwhash_ALG_ARGON2ID13) != 0) {
        sodium_memzero(bytes.data(), bytes.size());
        throw Error("无法派生密钥，操作需要约 128 MiB 可用内存。");
    }
}

// The counters are encrypted and authenticated along with the compressed archive.
namespace {
constexpr size_t metadataSize = 24;

void store64(Byte* dst, uint64_t n) {
    for (int i = 0; i < 8; ++i) dst[i] = static_cast<Byte>(n >> (8 * i));
}

uint64_t load64(const Byte* src) {
    uint64_t n = 0;
    for (int i = 0; i < 8; ++i) n |= static_cast<uint64_t>(src[i]) << (8 * i);
    return n;
}
} // namespace

Stream::Stream(int file) : fd(file), plain(blockSize), cipher(blockSize + overhead) {}

Stream::~Stream() {
    sodium_memzero(&state, sizeof state);
    sodium_memzero(plain.data(), plain.size());
}

Encoder::Encoder(int file, const Password& password, const Stats& totals) : Stream(file) {
    Salt salt{};
    Header header{};
    randombytes_buf(salt.data(), salt.size());
    Key key(password, salt);
    if (crypto_secretstream_xchacha20poly1305_init_push(&state, header.data(), key.bytes.data()))
        throw Error("无法初始化加密流。");
    writeAll(fd, salt.data(), salt.size());
    writeAll(fd, header.data(), header.size());
    Byte info[metadataSize];
    store64(info, totals.files);
    store64(info + 8, totals.folders);
    store64(info + 16, totals.bytes);
    append(info, sizeof info);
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

void Encoder::finish() {
    push(true);
}

Decoder::Decoder(int file, uint64_t length, const Header& header, const Key& key)
    : Stream(file), remaining(length) {
    if (crypto_secretstream_xchacha20poly1305_init_pull(&state, header.data(), key.bytes.data()))
        throw Error(authenticationError);
}

std::span<const Byte> Decoder::readRecord() {
    // Full records carry MESSAGE. Even an exactly aligned stream needs a short FINAL record.
    const size_t n = readBlock(fd, cipher.data(), cipher.size());
    unsigned long long length = 0;
    unsigned char tag = 0;
    if (n < overhead || n > remaining ||
        crypto_secretstream_xchacha20poly1305_pull(&state, plain.data(), &length, &tag,
            cipher.data(), n, context, sizeof context - 1) != 0 ||
        tag != (n == cipher.size() ? messageTag : finalTag))
        throw Error(authenticationError);
    remaining -= n;
    ended = tag == finalTag;
    if (ended && remaining) throw Error(authenticationError);
    return {plain.data(), static_cast<size_t>(length)};
}

std::span<const Byte> Decoder::next() {
    if (ended) return {};
    auto record = readRecord();
    if (first) {
        first = false;
        if (record.size() <= metadataSize) throw Error("压缩包缺少文件信息或内容。");
        const Byte* p = record.data();
        totals = {load64(p), load64(p + 8), load64(p + 16)};
        if (!totals.items() || totals.items() < totals.files) throw Error("压缩包项目数量无效。");
        record = record.subspan(metadataSize);
    }
    return record;
}

Stats Decoder::verify(Tracker* progress, bool extracting) {
    while (!ended) {
        next();
        if (progress) {
            if (extracting) progress->state.total = totals;
            progress->state.checked = progress->state.archiveSize - remaining;
            progress->update();
        }
    }
    return totals;
}
} // namespace veil
