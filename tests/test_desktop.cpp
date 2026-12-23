// Exercise the same session, background operations and form transitions as both native windows.
#include "Interface.hpp"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <clocale>
#include <fstream>
#include <iostream>
using namespace veil;
using namespace veil::ui;
using namespace std::chrono_literals;

namespace {
const std::string pass = " UI test 密码 🔐 ";
struct Work {
    fs::path root = fs::temp_directory_path() / ("veilstone-ui-" + randomName());
    Work() { assert(fs::create_directory(root)); }
    ~Work() { fs::remove_all(root); }
};

bool has(const Session& s, Command id) {
    for (auto& b : buttons(s)) if (b.command == id) return true;
    return false;
}

void finish(Session& s, bool success) {
    assert(s.busy() && has(s, Cancel) && !has(s, Start));
    auto timeout = std::chrono::steady_clock::now() + 60s;
    while (!s.poll()) {
        assert(std::chrono::steady_clock::now() < timeout);
        std::this_thread::sleep_for(5ms);
    }
    assert(!s.busy() && s.success == success && has(s, Again) == success);
}
} // namespace

int main() {
#ifdef _WIN32
    std::setlocale(LC_ALL, ".UTF8");
#else
    std::setlocale(LC_ALL, "en_US.UTF-8");
#endif
    assert(sodium_init() >= 0);
    Work work;
    auto source = work.root / textPath("文件 & 文件夹");
    auto destination = work.root / "other";
    fs::create_directories(source / "empty");
    fs::create_directory(destination);
    std::ofstream(source / "sample") << "original";

    Session s;
    assert(s.compress() && has(s, ChooseFolder) && has(s, ChooseFile));
    assert(s.start(pass, pass) == ChooseFile);
    s.select(source);
    assert(has(s, Remove));
    assert(s.start(pass, "", true) == ConfirmField);
    assert(s.start("", "", true) == PasswordField && !s.busy() && s.input == source);
    assert(s.start("", "") == PasswordField && !s.hint.empty());
    assert(buttons(s).back().title == "压缩并加密");
    assert(s.start(pass, pass, true) == ChangeLocation && !s.busy());
    assert(s.start("", pass) == PasswordField);
    assert(s.start(pass, "") == ConfirmField);
    assert(s.start(std::string(1025, 'a'), "") == PasswordField);
    assert(s.start("first\nsecond", "") == PasswordField);
    assert(s.start(std::string("a\0b", 3), "") == PasswordField);
    assert(s.start(pass, pass.substr(1)) == ConfirmField);
    assert(s.start("é", "e\u0301") == ConfirmField);
    assert(!s.busy());
    s.directory = source;
    assert(s.start(pass, pass) == None);
    finish(s, false);
    assert(!s.failure.empty() && s.input == source);
    s.directory = destination;
    assert(s.start(pass, pass) == None);
    s.cancel();
    finish(s, false);
    assert(fs::is_empty(destination));

    assert(s.start(pass, pass) == None);
    finish(s, true);
    auto archive = s.result.output;
    assert(archive.parent_path() == fs::canonical(destination));
    assert(archive.filename().native().size() == 20);
    assert(s.result.stats.files == 1 && s.result.stats.folders == 2);
    assert(has(s, Reveal) && fs::is_regular_file(archive));

    s.reset(Action::Verify, true);
    assert(s.input == archive && s.directory.empty());
    assert(!has(s, ChangeLocation) && !has(s, ChooseFolder));
    try { s.select(source); assert(false); } catch (const Error&) {}
    assert(s.start("", "") == PasswordField && !s.busy());
    assert(s.start("wrong", "") == None);
    finish(s, false);
    assert(!s.failure.empty() && s.input == archive);
    assert(s.start(pass, "") == None);
    finish(s, true);
    assert(s.result.output.empty() && !has(s, Reveal));
    assert(std::distance(fs::directory_iterator(destination), fs::directory_iterator()) == 1);

    s.reset(Action::Extract, true);
    assert(s.input == archive && !has(s, ChooseFolder) && has(s, ChangeLocation));
    assert(s.start("", "") == PasswordField && !s.busy());
    assert(s.start(pass, "") == None);
    finish(s, true);
    auto restored = s.result.output / source.filename();
    assert(fs::is_directory(restored / "empty"));
    for (const auto& dir : {source, restored}) {
        std::string read;
        std::ifstream(dir / "sample") >> read;
        assert(read == "original");
    }
    s.reset(Action::Compress, false);
    assert(s.input.empty() && s.directory.empty() && s.result.output.empty());
    s.select(source);
    assert(s.start("", "") == PasswordField && !s.busy());
    // The engine rejects an empty secret even if a caller skips the form.
    for (auto action : {Action::Compress, Action::Verify, Action::Extract}) {
        Password empty;
        auto path = action == Action::Compress ? source : archive;
        try {
            process({action, path, {}}, &empty, [](const Progress&) { assert(false); });
            assert(false);
        } catch (const Error& error) {
            assert(std::string_view(error.what()) == "密码不能为空。");
        }
    }

    // Record actual callbacks, including changes inside one file, independently
    // of how often a window can refresh on a fast disk.
    auto big = work.root / "payload";
    {
        std::ofstream data(big, std::ios::binary);
        std::string block(128 * 1024, 'V');
        for (int i = 0; i < 24; ++i) data.write(block.data(), block.size());
    }
    fs::path path = big;
    for (auto action : {Action::Compress, Action::Extract}) {
        Password secret;
        secret.size = pass.size();
        std::copy(pass.begin(), pass.end(), secret.value.begin());
        int last = 0;
        bool sawMiddle = false, sawSave = false, sawVerify = false;
        auto result = process({action, path, {}}, &secret, [&](const Progress& p) {
            const int percent = p.percent();
            assert(percent >= last && percent <= 100);
            assert((percent == 100) == (p.step == Step::Complete));
            if (p.step == Step::Verify) sawVerify = true;
            if (p.step == Step::Save) sawSave = true;
            if ((p.step == Step::Compress || p.step == Step::Extract) && p.done.bytes > 0 &&
                    p.done.bytes < p.total.bytes && percent > 0 && percent < 99) {
                assert(p.current == "payload" && p.total.bytes == 24 * 128 * 1024);
                sawMiddle = true;
            }
            last = percent;
        });
        assert(sawMiddle && sawSave && last == 100 && sawVerify == (action == Action::Extract));
        path = result.output;
    }
    assert(fs::file_size(path / "payload") == fs::file_size(big));
    std::cout << "Desktop " VEILSTONE_VERSION " password checks, cancellation, progress and round trip passed\n";
}
