#pragma once
#include "Veilstone.hpp"
#include "BuildInfo.h"
#include <atomic>
#include <mutex>
#include <thread>

namespace veil::ui {
constexpr int width = 572, height = 614;
enum Command {
    None, Compress, Extract, Verify, Help, ChooseFile, ChooseFolder, Remove,
    PasswordField, ConfirmField, ChangeLocation, Start, Cancel, Again, Reveal, Count
};
constexpr const char* aboutTitle = "Veilstone  v" VEILSTONE_VERSION;
constexpr const char* helpText =
    "压缩文件\n选择文件或文件夹，输入两次相同的密码，点击“压缩并加密”。文件名、后缀和内容会一起加密。\n\n"
    "解压文件\n选择压缩包，输入原密码。校验后解压到新建的 restored- 文件夹。\n\n"
    "校验文件\n输入原密码检查压缩包完整性，不写出内容。请只打开可信来源的文件。\n\n"
    "请保管好密码并备份重要资料。\n\n"
    VEILSTONE_COPYRIGHT "   ·   MIT License\n加密文件格式 v2";

struct Session {
    Action action = Action::Compress;
    fs::path input, directory;
    std::string hint;
    bool success = false, cancelling = false;
    Result result;
    std::string failure;
    Progress progress() const;

    bool compress() const { return action == Action::Compress; }
    bool verify() const { return action == Action::Verify; }
    bool busy() const { return worker.joinable(); }
    bool editing() const { return !busy() && !success; }
    void reset(Action next, bool retainFile);
    void select(const fs::path& path);
    Command start(std::string_view first, std::string_view repeat, bool confirmLocation = false);
    void cancel();
    bool poll();
    ~Session();

private:
    mutable std::mutex progressMutex;
    Progress latest;
    std::thread worker;
    std::atomic<bool> finished{false};
    Result pending;
    std::string error;
};

struct Rect { int x, y, w, h; };
using Color = unsigned;
enum class Align { Left, Center, Right };
enum class Style { Tab, Selected, Plain, Link, Secondary, Primary };
struct Button {
    Command command;
    Rect rect;
    std::string title;
    Style style;
    std::string icon = {};
};

// Layout in logical points. Native buttons and secure edit controls own input and focus.
struct Canvas {
    virtual void box(Rect r, int radius, Color fill, Color stroke = 0, bool dashed = false) = 0;
    virtual void image(Rect r, const std::string& name) = 0;
    virtual void text(Rect r, const std::string& value, int size, Color color,
                      bool bold = false, Align align = Align::Left) = 0;
    virtual ~Canvas() = default;
};
constexpr Rect dropArea{28, 130, 516, 202};
Rect fieldBox(bool compress, bool repeat);
std::vector<Button> buttons(const Session& s);
void paint(Canvas& c, const Session& s, Command focused, bool dragging);
void paintButton(Canvas& c, const Button& button, bool hot, bool pressed);
} // namespace veil::ui
