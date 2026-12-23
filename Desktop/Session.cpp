#include "Interface.hpp"
#include <cstring>
#include <memory>

namespace veil::ui {
void Session::reset(Action next, bool retainFile) {
    if (busy()) return;
    // A new archive is immediately available for verification or restoration.
    if (!retainFile || next == Action::Compress) input.clear();
    else if (compress()) input = success ? result.output : fs::path{};
    action = next;
    success = false;
    result = {};
    directory.clear();
    hint.clear();
    failure.clear();
}

void Session::select(const fs::path& path) {
    if (busy()) return;
    if (path.empty() || path == path.root_path()) throw Error("请选择一个文件或文件夹。");
    // Use the same file/link checks as the worker. Opening here also requests
    // access from the system before the worker snapshots modification times.
    auto file = openSource(sourceRoot, fs::absolute(path));
    if (!compress() && S_ISDIR(fileStatus(file.fd).st_mode)) throw Error("请选择单个压缩包。");
    if (success) reset(action, false);
    input = path;
    hint.clear();
}

Command Session::start(std::string_view first, std::string_view repeat, bool confirmLocation) {
    if (!editing()) return None;
    hint.clear();
    if (input.empty()) {
        hint = compress() ? "请先选择一个文件或文件夹。" : "请先选择一个压缩包。";
        return ChooseFile;
    }
    if (first.empty()) {
        hint = compress() ? "请设置密码，压缩时必须加密。" : "请输入压缩包密码。";
        return PasswordField;
    }
    if (first.size() > 1024 || first.find_first_of("\r\n\0", 0, 3) != std::string_view::npos) {
        hint = "密码最多 1024 个 UTF-8 字节，不能包含换行或空字符。";
        return PasswordField;
    }
    if (compress() &&
        (first.size() != repeat.size() || sodium_memcmp(first.data(), repeat.data(), first.size()))) {
        hint = repeat.empty() ? "请再次输入密码。" : "两次输入的密码不一致，请重新确认。";
        return ConfirmField;
    }
    if (confirmLocation && !verify() && directory.empty()) return ChangeLocation;

    auto password = std::make_unique<Password>();
    std::memcpy(password->value.data(), first.data(), first.size());
    password->size = first.size();
    Options options{action, input, directory.empty() ? fs::path{} : automaticOutput(action, directory)};
    latest = {};
    failure.clear();
    finished = false;
    setCancelled(false);
    worker = std::thread([this, options, secret = std::move(password)] {
        try {
            pending = process(options, secret.get(), [this](const Progress& p) {
                std::lock_guard lock(progressMutex);
                latest = p;
            });
        } catch (const std::exception& e) {
            error = display(e.what());
        }
        finished = true;
    });
    return None;
}

Progress Session::progress() const {
    std::lock_guard lock(progressMutex);
    return latest;
}

void Session::cancel() {
    if (!busy()) return;
    cancelling = true;
    setCancelled(true);
}

bool Session::poll() {
    if (!busy() || !finished) return false;
    worker.join();
    setCancelled(false);
    result = std::exchange(pending, {});
    failure = std::exchange(error, {});
    success = failure.empty();
    if (cancelling && failure == "操作已取消。") hint = std::exchange(failure, {});
    cancelling = false;
    return true;
}

Session::~Session() {
    if (busy()) {
        cancel();
        worker.join();
    }
}
} // namespace veil::ui
