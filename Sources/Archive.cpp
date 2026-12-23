#include "Veilstone.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <cstring>
#include <exception>
#include <fcntl.h>
#include <memory>
#ifndef _WIN32
#include <dirent.h>
#include <sys/statvfs.h>
#endif

namespace veil {
namespace {
constexpr size_t maxDepth = 128;
constexpr size_t ioSize = 128 * 1024;
using Entry = std::unique_ptr<archive_entry, decltype(&archive_entry_free)>;
using Reader = std::unique_ptr<archive, decltype(&archive_read_free)>;
using Writer = std::unique_ptr<archive, decltype(&archive_write_free)>;

// No exceptions may cross the libarchive C callback boundary.
struct ArchiveIO {
    Encoder* encoder = nullptr;
    Decoder* decoder = nullptr;
    std::exception_ptr failure{};
    void check(archive* a, int result) const {
        if (failure) std::rethrow_exception(failure);
        if (result != ARCHIVE_OK) {
            const char* why = archive_error_string(a);
            throw Error(why ? "归档失败  " + display(why) : "压缩包内容不完整或格式不支持。");
        }
    }

    static la_ssize_t output(archive*, void* ctx, const void* data, size_t size) noexcept {
        auto& io = *static_cast<ArchiveIO*>(ctx);
        try {
            io.encoder->append(data, size);
            return static_cast<la_ssize_t>(size);
        } catch (...) { io.failure = std::current_exception(); return -1; }
    }

    static la_ssize_t input(archive*, void* ctx, const void** data) noexcept {
        auto& io = *static_cast<ArchiveIO*>(ctx);
        try {
            auto bytes = io.decoder->next();
            *data = bytes.data();
            return static_cast<la_ssize_t>(bytes.size());
        } catch (...) { io.failure = std::current_exception(); return -1; }
    }
};

struct Buffer {
    std::array<Byte, ioSize> bytes{};
    ~Buffer() { sodium_memzero(bytes.data(), bytes.size()); }
};

struct Packer {
    archive* a;
    ArchiveIO& io;
    Stats stats{};
    Buffer buffer{};

    void add(int fd, const std::string& relative, size_t depth) {
        checkCancelled();
        if (depth > maxDepth || relative.size() > 32768) throw Error("路径过长或超过 128 层目录。");
        const auto st = fileStatus(fd);
        const bool directory = S_ISDIR(st.st_mode);
        Entry entry(archive_entry_new(), archive_entry_free);
        if (!entry) throw std::bad_alloc();
#ifdef _WIN32
        archive_entry_copy_pathname_w(entry.get(), wide(relative).c_str());
#else
        archive_entry_set_pathname(entry.get(), relative.c_str());
#endif
        archive_entry_set_filetype(entry.get(), directory ? AE_IFDIR : AE_IFREG);
        archive_entry_set_perm(entry.get(), directory ? 0700 : 0600);
        archive_entry_set_mtime(entry.get(), st.st_mtimespec.tv_sec, st.st_mtimespec.tv_nsec);
        archive_entry_set_size(entry.get(), directory ? 0 : st.st_size);
        io.check(a, archive_write_header(a, entry.get()));
        if (!directory) {
            int64_t remaining = st.st_size;
            while (remaining > 0) {
                size_t length = static_cast<size_t>(std::min<int64_t>(remaining, ioSize));
                if (readBlock(fd, buffer.bytes.data(), length) != length)
                    throw Error("读取期间源文件变短，已中止。");
                if (archive_write_data(a, buffer.bytes.data(), length) != static_cast<la_ssize_t>(length))
                    io.check(a, ARCHIVE_FATAL);
                remaining -= length;
            }
            stats.files++;
            stats.bytes += st.st_size;
        }
        io.check(a, archive_write_finish_entry(a));
        if (directory) {
            stats.folders++;
#ifdef _WIN32
            for (const auto& item : fs::directory_iterator(handlePath(fd))) {
                checkCancelled();
                const auto name = item.path().filename();
                auto child = openSource(fd, name);
                add(child.fd, relative + "/" + pathText(name), depth + 1);
            }
#else
            FD copy(::dup(fd));
            if (copy.fd < 0) ioError("无法打开子目录");
            std::unique_ptr<DIR, decltype(&closedir)> dir(::fdopendir(copy.fd), closedir);
            if (!dir) ioError("无法遍历目录");
            copy.fd = -1; // fdopendir owns the duplicated descriptor.
            while (true) {
                checkCancelled();
                errno = 0;
                auto* item = ::readdir(dir.get());
                if (!item) {
                    if (errno) ioError("读取目录失败");
                    break;
                }
                const std::string name(item->d_name);
                if (name == "." || name == "..") continue;
                auto child = openSource(fd, name);
                add(child.fd, relative + "/" + name, depth + 1);
            }
#endif
        }
        requireUnchanged(fd, st);
    }
};

// Traverse only previously created directories, relative to the private staging FD.
// Never ask a tar extractor to materialize links, modes, devices or absolute paths.
FD parentOf(int base, const std::string& path, std::string& leaf) {
    if (path.empty() || path.size() > 32768 || path[0] == '/') throw Error("归档包含无效路径。");
    FD dir(::dup(base));
    if (dir.fd < 0) ioError("无法访问还原目录");
    size_t pos = 0;
    for (size_t depth = 1; depth <= maxDepth; ++depth) {
        const auto end = path.find('/', pos);
        leaf = path.substr(pos, end - pos);
        if (leaf.empty() || leaf == "." || leaf == "..") throw Error("拒绝不安全的归档路径。");
#ifdef _WIN32
        checkComponent(wide(leaf));
        if (end == std::string::npos) return dir;
        FD next = openSource(dir.fd, textPath(leaf));
        if (!S_ISDIR(fileStatus(next.fd).st_mode)) throw Error("归档中的上级路径不是目录。");
#else
        if (end == std::string::npos) return dir;
        FD next(::openat(dir.fd, leaf.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        if (next.fd < 0) ioError("归档中的上级目录不存在或不安全");
#endif
        std::swap(next.fd, dir.fd);
        pos = end + 1;
    }
    throw Error("目录超过 128 层。");
}

void restoreFile(archive* a, ArchiveIO& io, archive_entry* entry, int parent,
                 const std::string& leaf, Buffer& buffer, Stats& stats) {
    const auto expected = archive_entry_size(entry);
#ifdef _WIN32
    auto out = windowsTarget(parent, leaf, false);
#else
    struct statvfs disk{};
    if (!::fstatvfs(parent, &disk) && disk.f_frsize &&
        static_cast<uint64_t>(expected) / disk.f_frsize > disk.f_bavail)
        throw Error("还原位置的可用空间不足。");
    FD out(::openat(parent, leaf.c_str(), O_CREAT | O_WRONLY | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (out.fd < 0) ioError("无法创建还原文件，可能存在重名");
#endif
    la_int64_t remaining = expected;
    while (remaining > 0) {
        checkCancelled();
        auto n = archive_read_data(a, buffer.bytes.data(), std::min<la_int64_t>(remaining, ioSize));
        if (n <= 0) io.check(a, ARCHIVE_FATAL);
        writeAll(out.fd, buffer.bytes.data(), static_cast<size_t>(n));
        remaining -= n;
    }
    if (archive_entry_mtime_is_set(entry)) {
#ifdef _WIN32
        setModified(out.fd, archive_entry_mtime(entry), archive_entry_mtime_nsec(entry));
#else
        const timespec times[2] = {{0, UTIME_OMIT}, {archive_entry_mtime(entry), archive_entry_mtime_nsec(entry)}};
        if (::futimens(out.fd, times) != 0) ioError("无法还原文件修改时间");
#endif
    }
    out.finish();
    stats.files++;
    stats.bytes += expected;
}
} // namespace

Stats pack(int fd, const std::string& base, Encoder& sink) {
    ArchiveIO io{&sink, nullptr};
    Writer owner(archive_write_new(), archive_write_free);
    archive* a = owner.get();
    if (!a) throw std::bad_alloc();
    io.check(a, archive_write_set_format_pax_restricted(a));
    io.check(a, archive_write_add_filter_zstd(a));
    io.check(a, archive_write_set_filter_option(a, "zstd", "compression-level", "3"));
    io.check(a, archive_write_set_bytes_per_block(a, 64 * 1024));
    io.check(a, archive_write_set_bytes_in_last_block(a, 1));
    io.check(a, archive_write_open(a, &io, nullptr, ArchiveIO::output, nullptr));
    Packer packer{a, io};
    try {
        packer.add(fd, base, 1);
        io.check(a, archive_write_close(a));
    } catch (...) {
        archive_write_fail(a);
        throw;
    }
    sink.finish();
    return packer.stats;
}

Stats unpack(Decoder& source, int targetDir) {
    ArchiveIO io{nullptr, &source};
    Reader owner(archive_read_new(), archive_read_free);
    archive* a = owner.get();
    if (!a) throw std::bad_alloc();
    io.check(a, archive_read_support_filter_zstd(a));
    io.check(a, archive_read_support_format_tar(a));
    io.check(a, archive_read_set_format_option(a, "tar", "mac-ext", nullptr));
    io.check(a, archive_read_open(a, &io, nullptr, ArchiveIO::input, nullptr));
    if (archive_filter_count(a) != 2 || archive_filter_code(a, 0) != ARCHIVE_FILTER_ZSTD)
        throw Error("压缩格式不受支持。");
    Stats stats;
    Buffer buffer;
    archive_entry* entry = nullptr;
    while (true) {
        checkCancelled();
        int status = archive_read_next_header(a, &entry);
        if (status == ARCHIVE_EOF) break;
        io.check(a, status);
        const auto kind = archive_entry_filetype(entry);
        if ((kind != AE_IFREG && kind != AE_IFDIR) ||
            archive_entry_symlink_w(entry) || archive_entry_hardlink_w(entry) ||
            archive_entry_sparse_count(entry) || archive_entry_size(entry) < 0)
            throw Error("归档含有不支持的条目，已安全停止。");
#ifdef _WIN32
        const wchar_t* raw = archive_entry_pathname_w(entry);
        if (!raw) throw Error("无法读取归档中的文件名。");
        std::string relative = utf8(raw), name;
#else
        const char* raw = archive_entry_pathname(entry);
        if (!raw) throw Error("无法读取归档中的文件名。");
        std::string relative(raw), name;
#endif
        if (kind == AE_IFDIR && !relative.empty() && relative.back() == '/') relative.pop_back();
        auto dir = parentOf(targetDir, relative, name);
        if (kind == AE_IFDIR) {
#ifdef _WIN32
            windowsTarget(dir.fd, name, true);
#else
            if (::mkdirat(dir.fd, name.c_str(), 0700)) ioError("无法创建目录，可能存在重名");
#endif
            stats.folders++;
        } else {
            restoreFile(a, io, entry, dir.fd, name, buffer, stats);
        }
    }
    if (!stats.files && !stats.folders) throw Error("归档中没有文件或目录。");
    // The tar parser can finish before consuming the last encrypted record.
    source.verify();
    io.check(a, archive_read_close(a));
    return stats;
}
} // namespace veil
