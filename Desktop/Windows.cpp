#include "Interface.hpp"
#include <windows.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <clocale>
#include <cmath>
#include <map>
#include <memory>

using namespace veil;
using namespace veil::ui;
namespace {
namespace gd = Gdiplus;
constexpr DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
constexpr DWORD extendedStyle = WS_EX_ACCEPTFILES;
HINSTANCE instance;
HWND window;
Session session;
HWND controls[Count]{};
Button specs[Count]{};
HFONT editFont;
float scale = 1;

int px(int n) { return static_cast<int>(std::lround(scale * n)); }
COLORREF rgb(Color n) { return RGB(n >> 16, (n >> 8) & 255, n & 255); }
const wchar_t* chineseFont() {
    // Some installations map unavailable font names to Latin-only substitutes.
    HDC dc = CreateCompatibleDC(nullptr);
    const wchar_t* family = L"Segoe UI";
    for (auto face : {L"Microsoft YaHei UI", L"Microsoft YaHei", L"PingFang SC",
                      L"Heiti SC", L"Noto Sans CJK SC", L"SimSun"}) {
        auto font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, face);
        auto old = SelectObject(dc, font);
        WORD glyph = 0;
        auto n = GetGlyphIndicesW(dc, L"密", 1, &glyph, GGI_MARK_NONEXISTING_GLYPHS);
        SelectObject(dc, old);
        DeleteObject(font);
        if (n == 1 && glyph != 0xffff && glyph != 0) {
            family = face;
            break;
        }
    }
    DeleteDC(dc);
    return family;
}

HFONT makeFont(int size, bool bold) {
    static const wchar_t* family = chineseFont();
    return CreateFontW(-px(size), 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
}

struct Artwork {
    IStream* stream = nullptr;
    gd::Bitmap* bitmap = nullptr;
    explicit Artwork(const std::string& name) {
        auto id = L"ART_" + wide(name);
        std::replace(id.begin(), id.end(), L'-', L'_');
        HRSRC res = FindResourceW(instance, id.c_str(), RT_RCDATA);
        if (!res) return;
        auto data = static_cast<const BYTE*>(LockResource(LoadResource(instance, res)));
        stream = SHCreateMemStream(data, SizeofResource(instance, res));
        if (stream) bitmap = gd::Bitmap::FromStream(stream);
    }
    ~Artwork() {
        delete bitmap;
        if (stream) stream->Release();
    }
};
std::map<std::string, Artwork> artwork;

// Render into a memory DC, including during progress updates, to avoid flicker.
struct WinCanvas : Canvas {
    HDC target, dc;
    HBITMAP buffer;
    HGDIOBJ previous;
    int w, h;

    WinCanvas(HDC target, const RECT& rect, Color background) : target(target), dc(CreateCompatibleDC(target)),
        w(rect.right), h(rect.bottom) {
        buffer = CreateCompatibleBitmap(target, w, h);
        previous = SelectObject(dc, buffer);
        HBRUSH brush = CreateSolidBrush(rgb(background));
        FillRect(dc, &rect, brush);
        DeleteObject(brush);
        SetBkMode(dc, TRANSPARENT);
    }
    ~WinCanvas() override {
        BitBlt(target, 0, 0, w, h, dc, 0, 0, SRCCOPY);
        SelectObject(dc, previous);
        DeleteObject(buffer);
        DeleteDC(dc);
    }
    void box(Rect r, int radius, Color fill, Color stroke, bool dashed) override {
        gd::Graphics g(dc);
        g.SetSmoothingMode(gd::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(gd::PixelOffsetModeHalf);
        g.ScaleTransform(scale, scale);
        gd::SolidBrush brush(gd::Color(0xff000000 | fill));
        if (!radius) {
            g.FillRectangle(&brush, r.x, r.y, r.w, r.h);
            return;
        }
        const float inset = stroke ? .6f : 0.f;
        const float a = r.x + inset, b = r.y + inset, d = 2.f * radius;
        const float x = r.x + r.w - inset - d, y = r.y + r.h - inset - d;
        gd::GraphicsPath path;
        path.AddArc(a, b, d, d, 180.f, 90.f);
        path.AddArc(x, b, d, d, 270.f, 90.f);
        path.AddArc(x, y, d, d, 0.f, 90.f);
        path.AddArc(a, y, d, d, 90.f, 90.f);
        path.CloseFigure();
        g.FillPath(&brush, &path);
        if (stroke) {
            gd::Pen pen(gd::Color(0xff000000 | stroke), dashed ? 1.3f : 1.f);
            if (dashed) {
                const float pattern[] = {4.5f, 4.f};
                pen.SetDashPattern(pattern, 2);
            }
            g.DrawPath(&pen, &path);
        }
    }
    void image(Rect r, const std::string& name) override {
        auto* bitmap = artwork.try_emplace(name, name).first->second.bitmap;
        if (!bitmap) return;
        gd::Graphics g(dc);
        g.SetInterpolationMode(gd::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(gd::PixelOffsetModeHalf);
        g.DrawImage(bitmap, px(r.x), px(r.y), px(r.w), px(r.h));
    }
    void text(Rect r, const std::string& value, int size, Color color, bool bold, Align align) override {
        auto text = wide(value);
        auto font = makeFont(size, bold);
        auto old = SelectObject(dc, font);
        SetTextColor(dc, rgb(color));
        RECT area{px(r.x), px(r.y), px(r.x + r.w), px(r.y + r.h)};
        UINT alignment = align == Align::Center ? DT_CENTER : align == Align::Right ? DT_RIGHT : DT_LEFT;
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area,
                  DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_PATH_ELLIPSIS | alignment);
        SelectObject(dc, old);
        DeleteObject(font);
    }
};

void show(const std::string& text, bool error = true) {
    MessageBoxW(window, wide(text).c_str(), wide(aboutTitle).c_str(), MB_OK | (error ? MB_ICONWARNING : MB_ICONINFORMATION));
}

void place(HWND control, Rect r) {
    MoveWindow(control, px(r.x), px(r.y), px(r.w), px(r.h), FALSE);
}

void syncView() {
    bool visible[Count]{};
    for (const auto& b : buttons(session)) {
        HWND control = controls[b.command];
        specs[b.command] = b;
        visible[b.command] = true;
        SetWindowTextW(control, wide(b.title).c_str());
        EnableWindow(control, !session.busy() || (b.command == Cancel && !session.cancelling));
        place(control, b.rect);
    }
    for (auto id : {PasswordField, ConfirmField}) {
        visible[id] = session.editing() && (id == PasswordField || session.compress());
        auto r = fieldBox(session.compress(), id == ConfirmField);
        place(controls[id], {r.x + 12, r.y + 11, r.w - 24, r.h - 22});
    }
    SendMessageW(controls[PasswordField], EM_SETCUEBANNER, TRUE,
                 reinterpret_cast<LPARAM>(session.compress() ? L"建议使用随机长密码" : L"请输入原密码"));
    for (int i = 1; i < Count; ++i) ShowWindow(controls[i], visible[i] ? SW_SHOWNA : SW_HIDE);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void clearFields() {
    for (auto id : {PasswordField, ConfirmField}) {
        SetWindowTextW(controls[id], L"");
        SendMessageW(controls[id], EM_EMPTYUNDOBUFFER, 0, 0);
    }
}

void acceptPath(const fs::path& path) {
    const bool keep = session.editing() && session.compress();
    session.select(path);
    if (!keep) clearFields();
    syncView();
    SetFocus(controls[PasswordField]);
}

void choose(Command what) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        throw Error("无法打开系统文件选择器，请将文件拖入窗口。");
    DWORD flags = FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT |
                  FOS_NODEREFERENCELINKS | FOS_PATHMUSTEXIST;
    flags |= what == ChooseFile ? FOS_FILEMUSTEXIST : FOS_PICKFOLDERS;
    dialog->SetTitle(what == ChooseFile ? L"选择文件" : what == ChooseFolder ? L"选择文件夹" : L"选择保存位置");
    HRESULT hr = dialog->SetOptions(flags);
    if (SUCCEEDED(hr)) hr = dialog->Show(window);
    IShellItem* item = nullptr;
    if (SUCCEEDED(hr)) hr = dialog->GetResult(&item);
    dialog->Release();
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
    PWSTR text = nullptr;
    if (item) {
        hr = item->GetDisplayName(SIGDN_FILESYSPATH, &text);
        item->Release();
    }
    if (FAILED(hr) || !text) throw Error("无法读取所选位置。");
    fs::path path(text);
    CoTaskMemFree(text);
    if (what == ChangeLocation) {
        session.directory = path;
        syncView();
    } else {
        acceptPath(path);
    }
}

struct SecretText {
    Password bytes;
    std::array<wchar_t, 1026> buffer{};
    ~SecretText() { sodium_memzero(buffer.data(), sizeof(buffer)); }
    std::string_view read(HWND field) {
        int n = GetWindowTextW(field, buffer.data(), static_cast<int>(buffer.size()));
        if (!n) return {};
        int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, buffer.data(), n,
                                       bytes.value.data(), 1024, nullptr, nullptr);
        if (!size) throw Error("密码应为有效的 Unicode 文本，最多 1024 个 UTF-8 字节。");
        return {bytes.value.data(), static_cast<size_t>(size)};
    }
};

void start() {
    SecretText first, repeat;
    auto invalid = session.start(first.read(controls[PasswordField]), repeat.read(controls[ConfirmField]));
    if (invalid != None) {
        SetFocus(controls[invalid]);
        if (invalid == PasswordField || invalid == ConfirmField) SendMessageW(controls[invalid], EM_SETSEL, 0, -1);
        InvalidateRect(window, nullptr, FALSE);
        return;
    }
    clearFields();
    syncView();
    SetFocus(controls[Cancel]);
    SetTimer(window, 1, 33, nullptr);
}

void perform(Command command) {
    if (session.busy() && command != Cancel) return;
    switch (command) {
    case Compress: case Extract: case Verify: {
        auto action = static_cast<Action>(command - Compress);
        if (session.action == action && !session.success) return;
        session.reset(action, true);
        clearFields();
        syncView();
        if (!session.input.empty()) SetFocus(controls[PasswordField]);
        break;
    }
    case Help: show(helpText, false); break;
    case ChooseFile: case ChooseFolder: case ChangeLocation: choose(command); break;
    case Again: case Remove:
        session.reset(session.action, false);
        clearFields();
        syncView();
        SetFocus(controls[ChooseFile]);
        break;
    case Start: if (session.editing()) start(); break;
    case Cancel: session.cancel(); syncView(); break;
    case Reveal: {
        PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(session.result.output.c_str());
        HRESULT hr = pidl ? SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0) : E_FAIL;
        CoTaskMemFree(pidl);
        if (FAILED(hr)) show("无法在资源管理器中显示，请检查文件是否已移动。");
        break;
    }
    default: break;
    }
}

void sizeWindow(UINT dpi, RECT work, int x, int y) {
    RECT frame{};
    AdjustWindowRectExForDpi(&frame, style, FALSE, extendedStyle, dpi);
    int horizontal = frame.right - frame.left, vertical = frame.bottom - frame.top;
    scale = std::min({dpi / 96.f, (work.right - work.left - horizontal - 8) / float(width),
                      (work.bottom - work.top - vertical - 8) / float(height)});
    int w = px(width) + horizontal, h = px(height) + vertical;
    if (x == CW_USEDEFAULT) {
        x = (work.right + work.left - w) / 2;
        y = (work.bottom + work.top - h) / 2;
    }
    SetWindowPos(window, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    auto old = editFont;
    editFont = makeFont(14, false);
    for (auto id : {PasswordField, ConfirmField})
        SendMessageW(controls[id], WM_SETFONT, reinterpret_cast<WPARAM>(editFont), FALSE);
    if (old) DeleteObject(old);
    syncView();
}

LRESULT CALLBACK buttonEvents(HWND button, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (msg == WM_SETCURSOR && IsWindowEnabled(button)) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
    }
    if (msg == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, button, 0};
        TrackMouseEvent(&track);
        InvalidateRect(button, nullptr, FALSE);
    }
    if (msg == WM_MOUSELEAVE) InvalidateRect(button, nullptr, FALSE);
    return DefSubclassProc(button, msg, w, l);
}

void createControls() {
    for (int i = 1; i < Count; ++i) {
        bool edit = i == PasswordField || i == ConfirmField;
        DWORD flags = WS_CHILD | WS_TABSTOP | (edit ? ES_AUTOHSCROLL | ES_PASSWORD : BS_OWNERDRAW);
        HWND child = CreateWindowExW(0, edit ? L"EDIT" : L"BUTTON", L"", flags, 0, 0, 0, 0,
                                     window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(i)), instance, nullptr);
        if (!child) throw Error("无法创建窗口控件。");
        controls[i] = child;
        if (edit) {
            SendMessageW(child, EM_SETCUEBANNER, TRUE,
                         reinterpret_cast<LPARAM>(i == PasswordField ? L"输入密码" : L"再次输入密码"));
        } else {
            SetWindowSubclass(child, buttonEvents, 1, 0);
        }
    }
}

LRESULT CALLBACK handle(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    try {
        switch (msg) {
        case WM_CREATE: {
            window = hwnd;
            createControls();
            MONITORINFO info{sizeof(MONITORINFO), {}, {}, 0};
            GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &info);
            sizeWindow(GetDpiForWindow(hwnd), info.rcWork, CW_USEDEFAULT, 0);
            return 0;
        }
        case WM_DPICHANGED: {
            RECT r = *reinterpret_cast<RECT*>(l);
            MONITORINFO info{sizeof(MONITORINFO), {}, {}, 0};
            GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &info);
            sizeWindow(HIWORD(w), info.rcWork, r.left, r.top);
            return 0;
        }
        case WM_DROPFILES: {
            auto drop = reinterpret_cast<HDROP>(w);
            UINT count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
            UINT n = DragQueryFileW(drop, 0, nullptr, 0);
            std::vector<wchar_t> path(n + 1);
            DragQueryFileW(drop, 0, path.data(), n + 1);
            DragFinish(drop);
            if (!session.busy()) {
                if (count != 1) throw Error("一次只能选择一项。多个文件请先放入同一个文件夹。");
                acceptPath(path.data());
            }
            return 0;
        }
        case WM_COMMAND: {
            auto id = static_cast<Command>(LOWORD(w));
            if (id == PasswordField || id == ConfirmField) {
                if (HIWORD(w) == EN_CHANGE && session.editing()) session.hint.clear();
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (l && HIWORD(w) == BN_CLICKED) perform(id);
            return 0;
        }
        case WM_TIMER:
            if (session.poll()) {
                KillTimer(hwnd, 1);
                syncView();
                if (!session.failure.empty()) show(session.failure);
                if (!session.success) SetFocus(controls[PasswordField]);
            } else InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT area;
            GetClientRect(hwnd, &area);
            {
                WinCanvas c(dc, area, 0xffffff);
                Command focus = GetFocus() == controls[PasswordField] ? PasswordField :
                                GetFocus() == controls[ConfirmField] ? ConfirmField : None;
                paint(c, session, focus, false);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(l);
            if (item->CtlID >= Count) break;
            const Button& b = specs[item->CtlID];
            Color bg = 0xffffff;
            if (b.style == Style::Tab || b.style == Style::Selected) bg = 0xf0f4f5;
            if (b.command == ChooseFile || b.command == ChooseFolder || b.command == Remove) bg = 0xf1fbf8;
            POINT pt;
            GetCursorPos(&pt);
            {
                WinCanvas c(item->hDC, item->rcItem, bg);
                bool hot = WindowFromPoint(pt) == item->hwndItem && IsWindowEnabled(item->hwndItem);
                paintButton(c, b, hot, item->itemState & ODS_SELECTED);
            }
            if ((item->itemState & ODS_FOCUS) && !(item->itemState & ODS_NOFOCUSRECT)) {
                RECT r = item->rcItem;
                InflateRect(&r, -3, -3);
                DrawFocusRect(item->hDC, &r);
            }
            return TRUE;
        }
        case WM_CLOSE:
            if (session.busy()) {
                show("请等待处理完成，或先取消处理再退出。", false);
                return 0;
            }
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
    } catch (const std::exception& e) {
        show(e.what());
        return msg == WM_CREATE ? -1 : 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

bool keyDown(WPARAM key) {
    if ((GetKeyState(VK_CONTROL) & 0x8000) && (key == 'O' || (key >= '1' && key <= '3'))) {
        perform(key == 'O' ? ChooseFile : static_cast<Command>(Compress + key - '1'));
        return true;
    }
    if (key == VK_RETURN) {
        HWND focus = GetFocus();
        if (focus == controls[PasswordField] && session.compress() && GetWindowTextLengthW(focus) && !GetWindowTextLengthW(controls[ConfirmField]))
            SetFocus(controls[ConfirmField]);
        else if (focus == controls[PasswordField] || focus == controls[ConfirmField]) perform(Start);
        else if (focus && GetParent(focus) == window) SendMessageW(focus, BM_CLICK, 0, 0);
        return true;
    }
    return false;
}
} // namespace

int WINAPI wWinMain(HINSTANCE app, HINSTANCE, PWSTR, int showMode) {
    instance = app;
    std::setlocale(LC_ALL, ".UTF8");
    if (sodium_init() < 0 || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&common);
    ULONG_PTR token;
    gd::GdiplusStartupInput startup;
    if (gd::GdiplusStartup(&token, &startup, nullptr) != gd::Ok) return 1;

    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = handle;
    wc.hIcon = LoadIconW(app, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"VeilstoneDesktop";
    if (!RegisterClassW(&wc)) return 1;
    if (!CreateWindowExW(extendedStyle, wc.lpszClassName, L"Veilstone", style, CW_USEDEFAULT, CW_USEDEFAULT,
                         width, height, nullptr, nullptr, instance, nullptr)) return 1;
    ShowWindow(window, showMode);
    UpdateWindow(window);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        try {
            if (msg.message == WM_KEYDOWN && keyDown(msg.wParam)) continue;
            if (!IsDialogMessageW(window, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        } catch (const std::exception& e) {
            show(e.what());
        }
    }
    DeleteObject(editFont);
    artwork.clear();
    gd::GdiplusShutdown(token);
    CoUninitialize();
    return 0;
}
