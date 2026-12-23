#include "Veilstone.hpp"
#include <algorithm>
#include <iomanip>
#include <sstream>

namespace veil {
namespace {
fs::path stripLastSlash(fs::path p) {
    while (!p.empty() && p != p.root_path() && p.filename().empty()) p = p.parent_path();
    return p;
}
} // namespace

std::string units(uint64_t bytes) {
    const char* labels[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double amount = static_cast<double>(bytes);
    int i = 0;
    while (amount >= 1024 && i < 4) { amount /= 1024; ++i; }
    std::ostringstream result;
    result << std::fixed << std::setprecision(i == 0 ? 0 : 2) << amount << ' ' << labels[i];
    return result.str();
}

int Progress::percent() const {
    if (step == Step::Complete) return 100;
    if (step == Step::Prepare || step == Step::Scan) return 0;
    // Verification reads the archive once. Extraction then counts original bytes
    // actually written, so large, highly compressible files still advance smoothly.
    double doneWork = static_cast<double>(checked) + done.bytes;
    double allWork = static_cast<double>(archiveSize) + total.bytes;
    if (!total.bytes && total.items()) {
        // All items are empty. Count entries, giving the preflight pass equal weight.
        const double before = archiveSize ? static_cast<double>(checked) / archiveSize : 0;
        doneWork = before + static_cast<double>(done.items()) / total.items();
        allWork = archiveSize ? 2 : 1;
    }
    // Publishing can still fail or be cancelled even after the last byte was written.
    return allWork ? static_cast<int>(std::min(99.0, 100.0 * doneWork / allWork)) : 0;
}

const char* Progress::title() const {
    switch (step) {
    case Step::Prepare: return "正在准备";
    case Step::Scan: return "正在统计文件";
    case Step::Compress: return "正在压缩并加密";
    case Step::Verify: return "正在验证密码和完整性";
    case Step::Extract: return "正在解密并解压";
    case Step::Save: return "正在保存";
    case Step::Complete: return "处理完成";
    }
    return "";
}

fs::path automaticOutput(Action action, const fs::path& directory) {
    if (action == Action::Verify) return {};
    return directory / (action == Action::Compress ? randomName() : "restored-" + randomName().substr(0, 8));
}

Result process(const Options& opts, Password* provided, const Observer& observer) {
    Tracker progress{observer};
    auto& p = progress.state;
    Password terminal;
    Password& password = provided ? *provided : terminal;
    if (provided && !password.size) throw Error("密码不能为空。");
    const bool compress = opts.action == Action::Compress;
    const bool verify = opts.action == Action::Verify;
    auto src = stripLastSlash(fs::absolute(opts.input));
    if (src.filename() == "." || src.filename() == "..") src = fs::canonical(src);
    if (src.filename().empty()) throw Error("请选择单个文件或文件夹。");
    auto input = openSource(sourceRoot, src);
    const auto initial = fileStatus(input.fd);
    const bool folder = S_ISDIR(initial.st_mode);
    if (folder && !compress) throw Error("请选择单个压缩包。");
    const auto base = pathText(src.filename());
    p.current = base;

    if (compress) {
        Destination out(opts.output.empty() ? automaticOutput(opts.action, src.parent_path()) : opts.output);
        if (folder) out.rejectInside(input.fd);
        if (!provided) password.read(opts.automated, true);
        p.total = measure(input.fd, base, progress);
        p.current = base;
        progress.begin(Step::Compress);
        checkCancelled();
        Staging stage(out, false);
        Encoder stream(stage.handle.fd, password, p.total);
        sodium_memzero(password.value.data(), password.value.size());
        pack(input.fd, base, stream, progress);
        requireUnchanged(input.fd, initial);
        const auto size = fileStatus(stage.handle.fd).st_size;
        progress.begin(Step::Save);
        stage.publish();
        progress.begin(Step::Complete);
        return {out.path, p.done, static_cast<uint64_t>(size)};
    }

    Salt salt{};
    Header header{};
    if (readBlock(input.fd, salt.data(), salt.size()) != salt.size() ||
        readBlock(input.fd, header.data(), header.size()) != header.size())
        throw Error("加密压缩包不完整。");
    const size_t offset = salt.size() + header.size();
    p.archiveSize = static_cast<uint64_t>(initial.st_size);
    if (p.archiveSize <= offset) throw Error("压缩包不完整。");
    const uint64_t length = p.archiveSize - offset;
    if (!provided) password.read(opts.automated, false);
    progress.begin(Step::Verify);
    Key secret(password, salt);
    sodium_memzero(password.value.data(), password.value.size());
    // Check the full input before staging any output. Verify it again during extraction.
    auto totals = Decoder(input.fd, length, header, secret).verify(&progress, !verify);
    requireUnchanged(input.fd, initial);
    checkCancelled();
    if (verify) {
        progress.begin(Step::Complete);
        return {{}, totals, p.archiveSize};
    }
    Destination out(opts.output.empty() ? automaticOutput(opts.action, src.parent_path())
                                        : stripLastSlash(opts.output));
#ifdef _WIN32
    if (::_lseeki64(input.fd, static_cast<int64_t>(offset), SEEK_SET) < 0)
#else
    if (::lseek(input.fd, static_cast<off_t>(offset), SEEK_SET) < 0)
#endif
        ioError("无法重新读取压缩包");
    progress.begin(Step::Extract);
    Staging stage(out, true);
    Decoder stream(input.fd, length, header, secret);
    unpack(stream, stage.handle.fd, progress);
    requireUnchanged(input.fd, initial);
    progress.begin(Step::Save);
    stage.publish();
    progress.begin(Step::Complete);
    return {out.path, p.done, p.archiveSize};
}
} // namespace veil
