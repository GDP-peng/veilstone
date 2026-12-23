#include "Interface.hpp"
#include <algorithm>

namespace veil::ui {
namespace {
constexpr Color white = 0xffffff, ink = 0x172f39, slate = 0x50626f, grey = 0x637580;
constexpr Color teal = 0x007d6e, border = 0xd6dfe3, bar = 0xf0f4f5, mint = 0xf1fbf8;
constexpr std::array<Command, 3> tabs{Compress, Extract, Verify};
constexpr std::array<const char*, 3> titles{"压缩文件", "解压文件", "校验文件"};
constexpr std::array<const char*, 3> icons{"pack", "extract", "shield"};
constexpr std::array<const char*, 3> actions{"压缩并加密", "开始解压", "开始校验"};
constexpr std::array<const char*, 3> results{"压缩完成", "解压完成", "校验通过"};

std::string label(const fs::path& path) {
    return display(pathText(path));
}
} // namespace

Rect fieldBox(bool compress, bool repeat) {
    return {repeat ? 294 : 28, 382, compress ? 250 : 516, 42};
}

std::vector<Button> buttons(const Session& s) {
    const int mode = static_cast<int>(s.action);
    std::vector<Button> b;
    for (int i = 0; i < 3; ++i) {
        bool selected = i == mode;
        b.push_back({tabs[i], {32 + i * 170, 68, 168, 38}, titles[i],
                     selected ? Style::Selected : Style::Tab, std::string(icons[i]) + (selected ? "-active" : "")});
    }
    b.push_back({Help, {448, 13, 98, 34}, "使用帮助", Style::Plain, "help"});
    if (s.busy()) {
        b.push_back({Cancel, {220, 444, 132, 40}, "取消处理", Style::Secondary});
    } else if (s.success) {
        if (s.verify()) {
            b.push_back({Again, {185, 448, 202, 44}, "继续校验", Style::Primary});
        } else {
            b.push_back({Again, {103, 448, 158, 44}, s.compress() ? "继续压缩" : "继续解压", Style::Secondary});
            b.push_back({Reveal, {275, 448, 194, 44}, "在文件夹中显示", Style::Primary, "directory-primary"});
        }
    } else {
        if (!s.input.empty()) {
            b.push_back({Remove, {232, 278, 108, 34}, "移除选择", Style::Secondary});
        } else if (s.compress()) {
            b.push_back({ChooseFile, {160, 272, 114, 36}, "选择文件", Style::Secondary, "file"});
            b.push_back({ChooseFolder, {286, 272, 126, 36}, "选择文件夹", Style::Secondary, "directory"});
        } else {
            b.push_back({ChooseFile, {212, 272, 148, 36}, "选择压缩包", Style::Secondary, "file"});
        }
        if (!s.verify()) b.push_back({ChangeLocation, {484, 435, 67, 34}, "更改", Style::Link});
        b.push_back({Start, {28, 512, 516, 46}, actions[mode], Style::Primary,
                     s.compress() ? "lock-primary" : std::string(icons[mode]) + "-primary"});
    }
    return b;
}

void paintButton(Canvas& c, const Button& b, bool hot, bool pressed) {
    const int w = b.rect.w, h = b.rect.h;
    const Rect r{1, 1, w - 2, h - 2};
    Color color = slate;
    int size = 14;
    switch (b.style) {
    case Style::Selected:
        c.box({1, 2, w - 2, h - 2}, 9, 0xdce5e6);
        c.box(r, 9, white);
        color = teal;
        break;
    case Style::Tab:
        if (hot) c.box(r, 9, 0xe5ecee);
        break;
    case Style::Secondary:
        c.box(r, 9, pressed ? 0xe0f3ed : white, hot ? 0x62b7a9 : 0xd3dfdf);
        color = hot ? teal : ink;
        size = 13;
        break;
    case Style::Primary:
        c.box({0, 0, w, h}, 11, pressed ? 0x006a5e : hot ? 0x008575 : 0x008f7c);
        color = white;
        size = 15;
        break;
    case Style::Plain:
    case Style::Link:
        if (hot) c.box(r, 8, 0xe9f7f3);
        if (b.style == Style::Link || hot) color = teal;
        size = 13;
        break;
    }
    const int icon = b.style == Style::Primary ? 18 : 16;
    const int offset = b.icon.empty() ? 0 : icon + 7;
    if (offset) {
        const int textWidth = size * static_cast<int>(b.title.size() / 3); // Chinese button titles
        c.image({(w - textWidth - offset) / 2, (h - icon) / 2, icon, icon}, b.icon);
    }
    c.text({offset, 0, w - offset, h}, b.title, size, color, b.style != Style::Tab && b.style != Style::Plain,
           Align::Center);
}

void paint(Canvas& c, const Session& s, Command focused, bool dragging) {
    c.box({0, 0, width, height}, 0, white);
    c.image({26, 9, 42, 42}, "logo");
    c.text({77, 8, 250, 44}, "Veilstone", 23, ink, true);
    c.box({28, 64, 516, 46}, 12, bar);
    c.box({28, 577, 516, 1}, 0, 0xebeff0);
    c.image({28, 588, 16, 16}, "shield-active");
    c.text({50, 582, 205, 28}, "本地处理  ·  保留原件", 12, grey);
    c.text({259, 582, 285, 28}, VEILSTONE_COPYRIGHT "    ·    v" VEILSTONE_VERSION, 12, grey, false, Align::Right);

    auto center = [&](int y, int h, const std::string& str, int size, Color color, bool bold = false) {
        c.text({48, y, 476, h}, str, size, color, bold, Align::Center);
    };
    auto meter = [&](int y, int percent) {
        c.box({70, y, 432, 9}, 4, 0xe0f2ef);
        int fill = 432 * percent / 100;
        if (fill) c.box({70, y, fill, 9}, std::min(4, fill / 2), 0x00927e);
    };
    if (s.busy()) {
        const auto p = s.progress();
        c.image({202, 150, 168, 100}, "folder");
        c.text({70, 268, 340, 32}, s.cancelling ? "正在取消…" : p.title(), 19, ink, true);
        const bool measuring = p.step == Step::Scan || p.step == Step::Prepare;
        if (!measuring) {
            c.text({334, 270, 101, 30}, "总进度", 13, slate, false, Align::Right);
            c.text({436, 268, 68, 32}, std::to_string(p.percent()) + "%", 22, teal, true, Align::Right);
        }
        meter(318, p.percent());
        std::string detail, count;
        if (p.step == Step::Prepare) {
            detail = s.verify() ? "正在打开压缩包" : "正在检查文件和保存位置";
        } else if (measuring) {
            detail = "已统计 " + std::to_string(p.done.items()) + " 项";
            count = units(p.done.bytes);
        } else if (p.step == Step::Verify || s.verify()) {
            detail = "已校验 " + units(p.checked) + " / " + units(p.archiveSize);
            count = s.verify() ? "校验中" : "解压前校验";
        } else {
            detail = (s.compress() ? "已处理 " : "已写入 ") + units(p.done.bytes) + " / " + units(p.total.bytes);
            count = std::to_string(p.done.items()) + " / " + std::to_string(p.total.items()) + " 项";
        }
        c.text({70, 337, 264, 22}, detail, 13, slate);
        c.text({334, 337, 170, 22}, count, 13, slate, false, Align::Right);
        c.box({70, 374, 432, 42}, 9, 0xf5f8f8);
        c.image({83, 387, 16, 16}, "file");
        c.text({107, 374, 379, 42}, p.current.empty() ? label(s.input.filename()) : display(p.current), 13, slate);
        return;
    }
    if (s.success) {
        c.image({251, 138, 70, 70}, "success");
        center(215, 32, results[static_cast<int>(s.action)], 22, ink, true);
        const fs::path& path = s.verify() ? s.input : s.result.output;
        const auto& stats = s.result.stats;
        const char* detail = s.compress() ? "文件名和内容已加密，解压时需要原密码。" :
                             s.verify() ? "密码正确，压缩包完整。" : "已解压到新文件夹，原件已保留。";
        center(251, 25, detail, 14, slate);
        std::string sizes = s.verify() ? "已校验 " + units(s.result.size) :
            s.compress() ? units(stats.bytes) + "  →  " + units(s.result.size) : "已解压 " + units(stats.bytes);
        if (!s.verify()) sizes += "   ·   " + std::to_string(stats.items()) + " 项";
        c.text({70, 289, 352, 24}, sizes, 13, slate);
        c.text({424, 289, 80, 24}, "100%", 15, teal, true, Align::Right);
        meter(318, 100);
        c.box({52, 350, 468, 74}, 12, mint);
        c.text({66, 360, 440, 25}, label(path.filename()), 16, ink, true, Align::Center);
        c.text({66, 385, 440, 25}, label(path.parent_path()), 13, slate, false, Align::Center);
        return;
    }

    c.box(dropArea, 16, dragging ? 0xe1f8f1 : mint, dragging ? teal : 0x99d6c8, true);
    if (s.input.empty() || dragging) {
        c.image({207, 141, 158, 94}, "folder");
        center(234, 26, dragging ? "松开以选择" :
               s.compress() ? "将文件或文件夹拖到这里" : "将压缩包拖到这里", 17, ink, true);
    } else {
        c.image({219, 141, 134, 80}, "folder");
        center(220, 26, label(s.input.filename()), 17, ink, true);
        center(245, 22, label(s.input.parent_path()), 13, slate);
    }
    c.text({28, 349, 250, 25}, s.compress() ? "设置密码（必填）" : "输入压缩包密码", 14, ink, true);
    c.box(fieldBox(s.compress(), false), 9, white, focused == PasswordField ? teal : border);
    if (s.compress()) {
        c.text({294, 349, 250, 25}, "确认密码", 14, ink, true);
        c.box(fieldBox(true, true), 9, white, focused == ConfirmField ? teal : border);
    }
    if (s.verify()) {
        c.image({28, 444, 16, 16}, "shield-active");
        c.text({51, 435, 487, 34}, "只检查压缩包的完整性，不会解压到磁盘。", 13, slate);
    } else {
        c.image({28, 444, 16, 16}, "directory");
        c.text({51, 435, 60, 34}, "保存到", 13, slate);
        c.text({108, 435, 374, 34}, s.directory.empty() ? "原文件所在目录" : label(s.directory), 13, ink);
    }
    if (!s.hint.empty()) {
        c.text({28, 470, 516, 28}, s.hint, 13, 0xb43827, true);
    } else if (!s.verify()) {
        c.image({28, 476, 15, 15}, "info");
        c.text({51, 470, 490, 28}, s.compress() ?
               "文件名、后缀和内容都会加密。请妥善保管密码，遗忘后无法找回。" :
               "校验通过后，将解压到新文件夹，不覆盖已有内容。", 12, grey);
    }
}
} // namespace veil::ui
