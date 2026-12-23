#pragma once
#include <sodium.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#endif

namespace veil {
namespace fs = std::filesystem;
using Byte = unsigned char;
using Error = std::runtime_error;

struct FD {
    int fd;
    explicit FD(int f) : fd(f) {}
    FD(const FD&) = delete;
    FD& operator=(const FD&) = delete;
    FD(FD&& other) noexcept : fd(std::exchange(other.fd, -1)) {}
    ~FD() { if (fd != -1) ::close(fd); }
    void finish();
};

void checkCancelled();
void installSignals();
[[noreturn]] void ioError(const std::string& context);
std::string display(const std::string& raw);
std::string randomName();
#ifdef _WIN32
// Windows paths stay wide until encoding archive entries and CLI text as UTF-8.
struct FileInfo {
    int64_t st_size;
    unsigned st_mode;
    timespec st_mtimespec;
    uint64_t volume, index, modified;
};
FileInfo fileStatus(int fd);
void requireUnchanged(int fd, const FileInfo& before);
std::string utf8(std::wstring_view value);
std::wstring wide(std::string_view value);
inline std::string pathText(const fs::path& path) { return utf8(path.native()); }
inline fs::path textPath(std::string_view value) { return fs::path(wide(value)); }
fs::path handlePath(int fd);
void checkComponent(const std::wstring& leaf);
FD windowsTarget(int parent, const std::string& name, bool dir);
void setModified(int fd, int64_t seconds, long nsec);
bool readLine(std::string& text);
constexpr int sourceRoot = -100;
#else
struct stat fileStatus(int fd);
void requireUnchanged(int fd, const struct stat& before);
inline std::string pathText(const fs::path& path) { return path.string(); }
inline fs::path textPath(const std::string& value) { return fs::path(value); }
#endif
void writeAll(int fd, const void* bytes, size_t length);
size_t readBlock(int fd, void* bytes, size_t capacity);
FD openSource(int parent, const fs::path& name);

struct Destination {
    fs::path path;
    FD parent;
    explicit Destination(fs::path target);
    void rejectInside(int inputDir) const;
};

// Stage in the destination directory, then publish with a single no-replace rename.
struct Staging {
    const Destination& dest;
    const std::string name;
    const bool directory;
    FD handle;
    bool pending = false;
    Staging(const Destination& out, bool dir);
    Staging(const Staging&) = delete;
    ~Staging();
    void publish();
};

struct Password {
    std::array<char, 1026> value{};
    size_t size = 0;
    Password() = default;
    Password(const Password&) = delete;
    ~Password() { sodium_memzero(value.data(), value.size()); }
    void read(bool automated, bool creating);
};
#ifdef _WIN32
void readWindowsPassword(Password& password, const char* prompt);
#endif

// Version 1 uses one fixed KDF profile; each stream gets fresh random parameters.
using Header = std::array<Byte, crypto_secretstream_xchacha20poly1305_HEADERBYTES>;
using Salt = std::array<Byte, crypto_pwhash_SALTBYTES>;
struct Key {
    std::array<Byte, crypto_secretstream_xchacha20poly1305_KEYBYTES> bytes{};
    explicit Key(const Password& pass, const Salt& salt);
    Key(const Key&) = delete;
    ~Key() { sodium_memzero(bytes.data(), bytes.size()); }
};

constexpr size_t blockSize = 256 * 1024;
constexpr size_t overhead = crypto_secretstream_xchacha20poly1305_ABYTES;
class Stream {
protected:
    int fd;
    crypto_secretstream_xchacha20poly1305_state state{};
    std::vector<Byte> plain, cipher;
    explicit Stream(int fd) : fd(fd), plain(blockSize), cipher(blockSize + overhead) {}
    Stream(const Stream&) = delete;
    ~Stream();
};

class Encoder : private Stream {
    size_t used = 0;
    void push(bool final);
public:
    Encoder(int file, const Password& password);
    void append(const void* input, size_t size);
    void finish() { push(true); }
};

class Decoder : private Stream {
    bool ended = false;
public:
    Decoder(int file, const Header& header, const Key& key);
    std::span<const Byte> next();
    void verify();
};

struct Stats {
    uint64_t files = 0, folders = 0, bytes = 0;
};
Stats pack(int fd, const std::string& base, Encoder& sink);
Stats unpack(Decoder& source, int targetDir);

enum class Action { Encrypt, Decrypt, Verify };
struct Options {
    Action action;
    fs::path input;
    fs::path output;
    bool automated = false;
};
fs::path run(Options options);
} // namespace veil
