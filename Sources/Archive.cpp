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

// Scan and pack use identical traversal and link checks. The scan never reads file contents.
template<class Visitor>
void walk(int fd, const std::string& relative, size_t depth, Visitor& visit) {
    checkCancelled();
    if (depth > maxDepth || relative.size() > 32768) throw Error("路径过长或超过 128 层目录。");
    const auto st = fileStatus(fd);
    const bool directory = S_ISDIR(st.st_mode);
    visit(fd, relative, st);
    if (directory) {
#ifdef _WIN32
        for (const auto& item : fs::directory_iterator(handlePath(fd))) {
            checkCancelled();
            const auto name = item.path().filename();
            auto child = openSource(fd, name);
            walk(child.fd, relative + "/" + pathText(name), depth + 1, visit);
        }
#else
        // A separate open file description starts at the first entry on both passes.
        FD copy(::openat(fd, ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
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
            walk(child.fd, relative + "/" + name, depth + 1, visit);
        }
#endif
    }
    requireUnchanged(fd, st);
}

struct Packer {
    archive* a;
    ArchiveIO& io;
    Tracker& progress;
    Buffer buffer{};

    void operator()(int fd, const std::string& relative, const auto& st) {
        const bool directory = S_ISDIR(st.st_mode);
        progress.item(relative);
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
                progress.advance(length);
            }
        }
        io.check(a, archive_write_finish_entry(a));
        progress.finishItem(directory);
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
                 const std::string& leaf, Buffer& buffer, Tracker& progress) {
    const auto expected = archive_entry_size(entry);
    const auto& p = progress.state;
    if (p.done.files >= p.total.files || static_cast<uint64_t>(expected) > p.total.bytes - p.done.bytes)
        throw Error("文件数量或大小与压缩包记录不一致。");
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
        progress.advance(static_cast<uint64_t>(n));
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
    progress.finishItem(false);
}
} // namespace

Stats measure(int fd, const std::string& base, Tracker& progress) {
    progress.begin(Step::Scan);
    auto count = [&](int, const std::string& name, const auto& st) {
        const bool dir = S_ISDIR(st.st_mode);
        if (!dir) {
            auto& bytes = progress.state.done.bytes;
            if (static_cast<uint64_t>(st.st_size) > UINT64_MAX - bytes) throw Error("文件总大小超出范围。");
            bytes += st.st_size;
        }
        progress.state.current = name;
        progress.finishItem(dir);
    };
    walk(fd, base, 1, count);
    return std::exchange(progress.state.done, {});
}

void pack(int fd, const std::string& base, Encoder& sink, Tracker& progress) {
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
    Packer packer{a, io, progress};
    try {
        walk(fd, base, 1, packer);
        if (progress.state.done != progress.state.total) throw Error("扫描后文件数量或大小有变化，请重试。");
        io.check(a, archive_write_close(a));
    } catch (...) {
        archive_write_fail(a);
        throw;
    }
    sink.finish();
}

void unpack(Decoder& source, int targetDir, Tracker& progress) {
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
        progress.item(relative);
        auto dir = parentOf(targetDir, relative, name);
        if (kind == AE_IFDIR) {
            if (progress.state.done.folders >= progress.state.total.folders) throw Error("压缩包中的文件夹数量不一致。");
#ifdef _WIN32
            windowsTarget(dir.fd, name, true);
#else
            if (::mkdirat(dir.fd, name.c_str(), 0700)) ioError("无法创建目录，可能存在重名");
#endif
            progress.finishItem(true);
        } else {
            restoreFile(a, io, entry, dir.fd, name, buffer, progress);
        }
    }
    // The TAR parser can finish before consuming the last record.
    if (source.verify() != progress.state.total || progress.state.done != progress.state.total)
        throw Error("解压结果与压缩包记录的数量或大小不一致。");
    io.check(a, archive_read_close(a));
}
} // namespace veil
