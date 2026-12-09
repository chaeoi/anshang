#include "font.h"
#include "painter.h"
#include "resource.h"
#include "storage.h"

#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cwctype>
#include <optional>
#include <string_view>

namespace {
constexpr wchar_t title[] = L"案上";
constexpr wchar_t windowClass[] = L"Anshang.Portable";
constexpr int windowWidth = 352, windowHeight = 376;
constexpr int margin = 24, taskLeft = 57, listTop = 104, listBottom = 340;
constexpr int restoreLeft = 301;
constexpr UINT trayMessage = WM_APP + 1;
constexpr UINT_PTR hoverTimer = 1;

enum class Action : UINT {
    Move = 1, Top, Lock, Hover, Todo, Done, Trash, Add, Clear,
    Complete, Discard, Restore, Remove, Dark, Fonts, Reset, Show, Exit
};

struct Button {
    Action action;
    RECT area;
    size_t index = 0;
};

struct Palette {
    COLORREF text, quiet, accent, danger;
};

struct Row {
    size_t index;
    int top;
    int height;
};

struct Editor {
    std::wstring value;
    const Font* font;
    HFONT editFont = nullptr;
};

BOOL CALLBACK setControlFont(HWND control, LPARAM font) {
    SendMessageW(control, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}

INT_PTR CALLBACK addDialog(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        auto* editor = reinterpret_cast<Editor*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        editor->editFont = editor->font->create(MulDiv(17, GetDpiForWindow(dialog), 96));
        EnumChildWindows(dialog, setControlFont, reinterpret_cast<LPARAM>(editor->editFont));
        SetFocus(GetDlgItem(dialog, IDC_TASK));
        SendDlgItemMessageW(dialog, IDC_TASK, EM_SETLIMITTEXT, 500, 0);
        EnableWindow(GetDlgItem(dialog, IDOK), FALSE);
        return FALSE;
    }
    if (message != WM_COMMAND) return FALSE;
    const int command = LOWORD(wParam);
    if (command == IDCANCEL) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (command != IDOK && (command != IDC_TASK || HIWORD(wParam) != EN_CHANGE)) return FALSE;
    auto* editor = reinterpret_cast<Editor*>(GetWindowLongPtrW(dialog, DWLP_USER));
    wchar_t input[501]{};
    GetDlgItemTextW(dialog, IDC_TASK, input, static_cast<int>(std::size(input)));
    std::wstring_view value(input);
    while (!value.empty() && std::iswspace(value.front())) value.remove_prefix(1);
    while (!value.empty() && std::iswspace(value.back())) value.remove_suffix(1);
    EnableWindow(GetDlgItem(dialog, IDOK), !value.empty());
    if (command == IDOK && !value.empty()) {
        editor->value = value;
        std::replace_if(editor->value.begin(), editor->value.end(),
                        [](wchar_t c) { return c == L'\t' || c == L'\r' || c == L'\n'; }, L' ');
        if (editor->value.back() >= 0xd800 && editor->value.back() <= 0xdbff) editor->value.pop_back();
        if (!editor->value.empty()) EndDialog(dialog, IDOK);
    }
    return TRUE;
}

class App {
public:
    App(HINSTANCE instance, Storage& storage, State state)
        : instance_(instance), storage_(storage), state_(std::move(state)), font_(state_.fontFamily) {}

    bool open();
    static LRESULT CALLBACK bridge(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

private:
    HINSTANCE instance_;
    Storage& storage_;
    State state_;
    Font font_;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    UINT trayRestart_ = 0;
    NOTIFYICONDATAW tray_{};
    HICON trayIcon_ = nullptr;
    HFONT heading_ = nullptr, body_ = nullptr, small_ = nullptr;
    Stage view_ = Stage::Todo;
    std::vector<Row> rows_;
    std::array<unsigned, 3> counts_{};
    std::vector<Button> buttons_;
    std::optional<Button> hot_, pressed_, focus_;
    POINT dragOffset_{};
    bool dragging_ = false;
    bool tracking_ = false;
    bool rowsDirty_ = true;
    int contentHeight_ = 0;
    int scroll_ = 0;
    int wheel_ = 0;
    int modal_ = 0;
    ULONGLONG revealUntil_ = 0;

    int dip(int value) const { return MulDiv(value, dpi_, 96); }
    RECT area(int x, int y, int w, int h) const { return {dip(x), dip(y), dip(x + w), dip(y + h)}; }
    bool commit(State next);
    bool confirm(const wchar_t* message);
    void render();
    void rebuildRows(Painter& paint);
    void select(Stage stage);
    void invoke(Button button);
    void menu(POINT at, bool tray);
    void addTray();
    void updateTrayTip();
    void syncLock();
    void showBriefly();
    void syncOptions();
    void pollHover();
    void place(int x, int y);
    void savePosition();
    void setDpi(UINT dpi);
    void scrollBy(int delta);
    void trackMouse(POINT pt);
    std::optional<Button> buttonAt(POINT pt) const;
    LRESULT dispatch(UINT message, WPARAM wParam, LPARAM lParam);
};

bool matches(const std::optional<Button>& a, const std::optional<Button>& b) {
    if (!a || !b) return !a && !b;
    return a->action == b->action && a->index == b->index;
}

bool isDesktop(POINT point) {
    HWND root = GetAncestor(WindowFromPoint(point), GA_ROOT);
    if (!root || root == GetDesktopWindow() || root == GetShellWindow()) return true;
    wchar_t name[64]{};
    GetClassNameW(root, name, static_cast<int>(std::size(name)));
    return wcscmp(name, L"Progman") == 0 || wcscmp(name, L"WorkerW") == 0;
}

bool App::open() {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = bridge;
    wc.hInstance = instance_;
    wc.lpszClassName = windowClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_TODO));
    if (!RegisterClassExW(&wc)) return false;
    trayRestart_ = RegisterWindowMessageW(L"TaskbarCreated");
    if (!CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, windowClass, title, WS_POPUP,
                         0, 0, windowWidth, windowHeight, nullptr, nullptr, instance_, this)) return false;

    setDpi(GetDpiForWindow(hwnd_));
    place(state_.x, state_.y);
    RECT bounds{};
    GetWindowRect(hwnd_, &bounds);
    state_.x = bounds.left;
    state_.y = bounds.top;
    addTray();
    syncLock();
    render();
    syncOptions();
    return true;
}

LRESULT CALLBACK App::bridge(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        app = static_cast<App*>(create->lpCreateParams);
        app->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    return app ? app->dispatch(message, wParam, lParam) : DefWindowProcW(hwnd, message, wParam, lParam);
}

void App::setDpi(UINT dpi) {
    dpi_ = dpi ? dpi : 96;
    for (auto handle : {heading_, body_, small_}) if (handle) DeleteObject(handle);
    heading_ = font_.create(dip(25), FW_SEMIBOLD);
    body_ = font_.create(dip(18));
    small_ = font_.create(dip(16));
    rowsDirty_ = true;
    scroll_ = 0;
}

void App::place(int x, int y) {
    const int originalX = x, originalY = y;
    const bool initial = x == CW_USEDEFAULT || y == CW_USEDEFAULT;
    POINT cursor{};
    GetCursorPos(&cursor);
    POINT target = initial ? cursor : POINT{x, y};
    const HMONITOR monitor = MonitorFromPoint(target, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return;
    const auto& work = info.rcWork;
    const bool outside = !PtInRect(&work, target);
    if (initial || outside) {
        x = work.right - dip(windowWidth + 28);
        y = work.top + dip(44);
    }
    x = std::clamp<int>(x, work.left, std::max<LONG>(work.left, work.right - dip(windowWidth)));
    y = std::clamp<int>(y, work.top, std::max<LONG>(work.top, work.bottom - dip(windowHeight)));
    const UINT priorDpi = dpi_;
    SetWindowPos(hwnd_, nullptr, x, y, dip(windowWidth), dip(windowHeight), SWP_NOACTIVATE | SWP_NOZORDER);
    if (priorDpi != dpi_) place(originalX, originalY);
}

void App::savePosition() {
    RECT bounds{};
    GetWindowRect(hwnd_, &bounds);
    place(bounds.left, bounds.top);
    GetWindowRect(hwnd_, &bounds);
    if (bounds.left == state_.x && bounds.top == state_.y) return;
    State next = state_;
    next.x = bounds.left;
    next.y = bounds.top;
    if (!commit(std::move(next))) place(state_.x, state_.y);
}

bool App::commit(State next) {
    if (storage_.save(next)) {
        state_ = std::move(next);
        return true;
    }
    ++modal_;
    MessageBoxW(hwnd_, L"无法保存 data\\todo.tsv。请检查软件目录的写入权限和磁盘空间后再试。",
                title, MB_ICONERROR | MB_OK);
    --modal_;
    return false;
}

bool App::confirm(const wchar_t* message) {
    ++modal_;
    const int result = MessageBoxW(hwnd_, message, title, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
    --modal_;
    return result == IDYES;
}

void App::addTray() {
    tray_.cbSize = sizeof(tray_);
    tray_.hWnd = hwnd_;
    tray_.uID = 1;
    tray_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    tray_.uCallbackMessage = trayMessage;
    if (!trayIcon_) LoadIconMetric(instance_, MAKEINTRESOURCEW(IDI_TODO), LIM_SMALL, &trayIcon_);
    tray_.hIcon = trayIcon_ ? trayIcon_ : LoadIconW(instance_, MAKEINTRESOURCEW(IDI_TODO));
    wcscpy_s(tray_.szTip, state_.locked ? L"案上 · 已锁定" : L"案上 · 桌面待办");
    Shell_NotifyIconW(NIM_ADD, &tray_);
}

void App::updateTrayTip() {
    wcscpy_s(tray_.szTip, state_.locked ? L"案上 · 已锁定" : L"案上 · 桌面待办");
    auto tip = tray_;
    tip.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &tip);
}

void App::syncLock() {
    constexpr LONG_PTR lockedStyles = WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
    const auto style = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    const auto updated = state_.locked ? (style | lockedStyles) : (style & ~lockedStyles);
    if (style != updated) {
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, updated);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    if (state_.locked) {
        dragging_ = false;
        pressed_.reset();
        wheel_ = 0;
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (GetFocus() == hwnd_) SetFocus(nullptr);
    }
}

void App::showBriefly() {
    revealUntil_ = GetTickCount64() + 7000;
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    if (state_.topmost) {
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void App::syncOptions() {
    SetWindowPos(hwnd_, state_.topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (state_.hover) {
        SetTimer(hwnd_, hoverTimer, 90, nullptr);
        pollHover();
    } else {
        KillTimer(hwnd_, hoverTimer);
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    }
}

void App::pollHover() {
    if (modal_ || dragging_ || pressed_ || GetTickCount64() < revealUntil_) return;
    RECT bounds{};
    POINT point{};
    GetWindowRect(hwnd_, &bounds);
    if (!GetCursorPos(&point)) return;
    const bool visible = IsWindowVisible(hwnd_);
    if (PtInRect(&bounds, point)) {
        if (!visible && (state_.topmost || isDesktop(point))) ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    } else if (visible) {
        focus_.reset();
        hot_.reset();
        ShowWindow(hwnd_, SW_HIDE);
        render();
    }
}

void App::rebuildRows(Painter& paint) {
    rowsDirty_ = false;
    counts_.fill(0);
    rows_.clear();
    contentHeight_ = 0;
    const int textRight = view_ == Stage::Trash ? restoreLeft - 7 : windowWidth - margin;
    const int available = dip(textRight) - dip(taskLeft);
    for (size_t i = state_.tasks.size(); i > 0; --i) {
        const auto& task = state_.tasks[i - 1];
        ++counts_[static_cast<size_t>(task.stage)];
        if (task.stage != view_) continue;
        const int height = std::max(dip(38), paint.measure(body_, task.text, available) + dip(12));
        rows_.push_back({i - 1, contentHeight_, height});
        contentHeight_ += height;
    }
}

void App::render() {
    if (!body_) return;
    Painter paint(dip(windowWidth), dip(windowHeight));
    if (!paint.ready()) return;
    if (rowsDirty_) rebuildRows(paint);
    buttons_.clear();
    const Palette colors = state_.darkText
        ? Palette{RGB(35, 37, 34), RGB(85, 82, 76), RGB(112, 74, 30), RGB(135, 57, 48)}
        : Palette{RGB(245, 241, 233), RGB(206, 203, 195), RGB(241, 216, 173), RGB(246, 192, 178)};

    // A 1/255 alpha hit area keeps the controls clickable within the layered window.
    auto button = [&](Action action, RECT rect, size_t index = 0) {
        if (state_.locked) return false;
        buttons_.push_back({action, rect, index});
        paint.fill(rect, 0, 1);
        if (matches(focus_, buttons_.back())) {
            paint.fill({rect.left + dip(5), rect.bottom - dip(2), rect.right - dip(5), rect.bottom}, colors.accent, 255);
        }
        return matches(hot_, buttons_.back());
    };

    constexpr UINT centeredLine = DT_SINGLELINE | DT_VCENTER;
    const RECT heading = area(margin, 11, 122, 46);
    button(Action::Move, heading);
    paint.text(heading_, title, heading, centeredLine, colors.text);

    if (view_ != Stage::Trash || !rows_.empty()) {
        const bool adding = view_ != Stage::Trash;
        const bool hovered = button(adding ? Action::Add : Action::Clear, area(221, 17, 107, 34));
        const auto color = hovered ? (adding ? colors.accent : colors.danger) : colors.text;
        paint.icon(adding ? Icon::Plus : Icon::Bin, area(226, 17, 23, 34), dip(19), color);
        paint.text(small_, adding ? L"新建待办" : L"全部清除", area(253, 17, 75, 34), centeredLine, color);
    }

    const std::array<const wchar_t*, 3> labels{L"待办", L"已完成", L"回收站"};
    const std::array<int, 3> tabLeft{margin, 101, 188};
    for (size_t i = 0; i < labels.size(); ++i) {
        const RECT rect = area(tabLeft[i], 59, 64, 29);
        const bool active = i == static_cast<size_t>(view_);
        const bool hovered = button(static_cast<Action>(static_cast<UINT>(Action::Todo) + i), rect);
        paint.text(small_, labels[i], rect, centeredLine, active || hovered ? colors.text : colors.quiet);
        if (active) paint.fill(area(tabLeft[i] + 1, 88, 12, 2), colors.accent, 255);
    }

    const auto count = std::to_wstring(counts_[static_cast<size_t>(view_)]) + L" 项";
    paint.text(small_, count, area(263, 59, 65, 29), centeredLine | DT_RIGHT, colors.quiet);

    const RECT viewport = area(margin - 6, listTop, windowWidth - 2 * margin + 13, listBottom - listTop);
    const int visible = viewport.bottom - viewport.top;
    scroll_ = std::clamp(scroll_, 0, std::max(0, contentHeight_ - visible));
    if (rows_.empty()) {
        const std::array<const wchar_t*, 3> empty{L"还没有待办", L"还没有完成的待办", L"回收站为空"};
        paint.text(body_, empty[static_cast<size_t>(view_)], area(margin, listTop + 3, 304, 38),
                   centeredLine, colors.quiet);
    }

    const int textRight = view_ == Stage::Trash ? restoreLeft - 7 : windowWidth - margin;
    for (const auto& row : rows_) {
        const int top = viewport.top + row.top - scroll_;
        if (top + row.height <= viewport.top) continue;
        if (top >= viewport.bottom) break;
        const auto drawAction = [&](Action action, Icon icon, int x, COLORREF normal, COLORREF active) {
            const RECT rect{dip(x), top + dip(2), dip(x + 34), top + dip(36)};
            RECT clipped{};
            if (!IntersectRect(&clipped, &rect, &viewport) || clipped.bottom - clipped.top < dip(30)) return;
            const bool hovered = button(action, clipped, row.index);
            paint.icon(icon, clipped, dip(20), hovered ? active : normal);
        };
        if (view_ == Stage::Todo) {
            drawAction(Action::Complete, Icon::Square, 18, colors.quiet, colors.accent);
        } else if (view_ == Stage::Done) {
            drawAction(Action::Discard, Icon::Bin, 18, colors.quiet, colors.danger);
        } else {
            drawAction(Action::Remove, Icon::Bin, 18, colors.quiet, colors.danger);
            drawAction(Action::Restore, Icon::Restore, restoreLeft, colors.quiet, colors.accent);
        }
        RECT textArea{dip(taskLeft), top + dip(6), dip(textRight), top + row.height - dip(4)};
        paint.text(body_, state_.tasks[row.index].text, textArea, DT_WORDBREAK | DT_EDITCONTROL,
                   colors.text, &viewport);
    }
    if (contentHeight_ > visible) {
        const int height = std::max(dip(15), MulDiv(visible, visible, contentHeight_));
        const int top = viewport.top + MulDiv(scroll_, visible - height, contentHeight_ - visible);
        paint.fill({dip(341), top, dip(343), top + height}, colors.quiet, 200);
    }

    if (hot_) {
        const wchar_t* hint = L"";
        switch (hot_->action) {
        case Action::Move: hint = L"拖动标题移动"; break;
        case Action::Complete: hint = L"标为已完成"; break;
        case Action::Discard: hint = L"移到回收站"; break;
        case Action::Restore: hint = L"恢复到已完成"; break;
        case Action::Remove: hint = L"永久删除"; break;
        default: break;
        }
        if (*hint) paint.text(small_, hint, area(margin, 345, 304, 26), centeredLine, colors.quiet);
    }
    paint.present(hwnd_);
}

void App::select(Stage stage) {
    view_ = stage;
    scroll_ = 0;
    wheel_ = 0;
    rowsDirty_ = true;
    hot_.reset();
    focus_.reset();
    render();
}

void App::invoke(Button button) {
    State next = state_;
    switch (button.action) {
    case Action::Top:
        next.topmost = !next.topmost;
        break;
    case Action::Lock:
        next.locked = !next.locked;
        break;
    case Action::Hover:
        next.hover = !next.hover;
        revealUntil_ = 0;
        break;
    case Action::Dark:
        next.darkText = !next.darkText;
        break;
    case Action::Todo: select(Stage::Todo); return;
    case Action::Done: select(Stage::Done); return;
    case Action::Trash: select(Stage::Trash); return;
    case Action::Add: {
        Editor editor{{}, &font_};
        ++modal_;
        const auto result = DialogBoxParamW(instance_, MAKEINTRESOURCEW(IDD_ADD), hwnd_, addDialog,
                                            reinterpret_cast<LPARAM>(&editor));
        --modal_;
        if (editor.editFont) DeleteObject(editor.editFont);
        if (result != IDOK) return;
        next.tasks.push_back({Stage::Todo, std::move(editor.value)});
        if (commit(std::move(next))) select(Stage::Todo);
        return;
    }
    case Action::Complete: next.tasks.at(button.index).stage = Stage::Done; break;
    case Action::Discard: next.tasks.at(button.index).stage = Stage::Trash; break;
    case Action::Restore: next.tasks.at(button.index).stage = Stage::Done; break;
    case Action::Remove:
        if (!confirm(L"永久删除这条待办？")) return;
        next.tasks.erase(next.tasks.begin() + button.index);
        break;
    case Action::Clear:
        if (!confirm(L"永久删除回收站里的所有待办？")) return;
        next.tasks.erase(std::remove_if(next.tasks.begin(), next.tasks.end(),
                                       [](const Task& item) { return item.stage == Stage::Trash; }), next.tasks.end());
        break;
    case Action::Fonts: {
        ++modal_;
        const auto selected = font_.choose(instance_, hwnd_);
        --modal_;
        if (!selected || *selected == state_.fontFamily) return;
        next.fontFamily = *selected;
        break;
    }
    case Action::Reset:
        place(CW_USEDEFAULT, CW_USEDEFAULT);
        savePosition();
        showBriefly();
        return;
    case Action::Show: showBriefly(); return;
    case Action::Exit: DestroyWindow(hwnd_); return;
    case Action::Move: return;
    }

    if (!commit(std::move(next))) return;
    rowsDirty_ = true;
    hot_.reset();
    focus_.reset();
    if (button.action == Action::Lock) {
        syncLock();
        updateTrayTip();
    }
    if (button.action == Action::Fonts) {
        font_.setFamily(state_.fontFamily);
        setDpi(dpi_);
    }
    render();
    if (button.action == Action::Top || button.action == Action::Hover) syncOptions();
}

void App::menu(POINT at, bool tray) {
    const auto popup = CreatePopupMenu();
    if (!popup) return;
    auto entry = [&](Action action, const wchar_t* label, UINT flags = 0) {
        AppendMenuW(popup, MF_STRING | flags, static_cast<UINT_PTR>(action), label);
    };
    if (tray) {
        entry(Action::Show, L"显示案上");
        entry(Action::Lock, state_.locked ? L"解锁" : L"锁定");
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
    }
    entry(Action::Top, L"置顶", state_.topmost ? MF_CHECKED : 0);
    entry(Action::Hover, L"鼠标悬停时显示", state_.hover ? MF_CHECKED : 0);
    entry(Action::Dark, L"深色文字", state_.darkText ? MF_CHECKED : 0);
    AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
    entry(Action::Fonts, L"选择系统字体…");
    if (tray) entry(Action::Reset, L"重置窗口位置", state_.locked ? MF_GRAYED : 0);
    entry(Action::Exit, L"退出");
    ++modal_;
    SetForegroundWindow(hwnd_);
    const auto choice = TrackPopupMenu(popup, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                       at.x, at.y, 0, hwnd_, nullptr);
    --modal_;
    DestroyMenu(popup);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    if (choice) invoke({static_cast<Action>(choice), {}});
}

void App::scrollBy(int delta) {
    const int before = scroll_;
    scroll_ = std::max(0, scroll_ + delta);
    if (before == scroll_) return;
    hot_.reset();
    focus_.reset();
    render();
}

std::optional<Button> App::buttonAt(POINT at) const {
    for (const auto& button : buttons_) if (PtInRect(&button.area, at)) return button;
    return std::nullopt;
}

void App::trackMouse(POINT point) {
    if (!tracking_) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&track);
    }
    const auto next = buttonAt(point);
    if (matches(next, hot_)) return;
    hot_ = next;
    render();
}

LRESULT App::dispatch(UINT message, WPARAM wParam, LPARAM lParam) {
    if (trayRestart_ && message == trayRestart_) {
        addTray();
        return 0;
    }
    if (state_.locked) {
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if ((message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) ||
            (message >= WM_KEYFIRST && message <= WM_KEYLAST) || message == WM_CONTEXTMENU) return 0;
    }
    switch (message) {
    case WM_DPICHANGED: {
        const auto& rect = *reinterpret_cast<RECT*>(lParam);
        setDpi(HIWORD(wParam));
        SetWindowPos(hwnd_, nullptr, rect.left, rect.top, dip(windowWidth), dip(windowHeight),
                     SWP_NOZORDER | SWP_NOACTIVATE);
        if (dragging_) {
            POINT cursor{};
            GetCursorPos(&cursor);
            dragOffset_ = {cursor.x - rect.left, cursor.y - rect.top};
        }
        render();
        return 0;
    }
    case WM_DISPLAYCHANGE: {
        RECT rect{};
        GetWindowRect(hwnd_, &rect);
        place(rect.left, rect.top);
        render();
        return 0;
    }
    case WM_TIMER:
        if (wParam == hoverTimer && state_.hover) pollHover();
        return 0;
    case trayMessage:
        if (modal_) return 0;
        if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) showBriefly();
        if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            POINT at{};
            GetCursorPos(&at);
            menu(at, true);
        }
        return 0;
    case WM_CONTEXTMENU: {
        POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (at.x == -1 && at.y == -1) {
            at = {dip(margin), dip(64)};
            ClientToScreen(hwnd_, &at);
        }
        menu(at, false);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        const POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        pressed_ = buttonAt(at);
        if (!pressed_) return 0;
        SetForegroundWindow(hwnd_);
        SetFocus(hwnd_);
        focus_.reset();
        SetCapture(hwnd_);
        if (pressed_->action == Action::Move) {
            dragOffset_ = at;
            dragging_ = true;
        }
        render();
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (dragging_) {
            GetCursorPos(&at);
            SetWindowPos(hwnd_, nullptr, at.x - dragOffset_.x, at.y - dragOffset_.y, 0, 0,
                         SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE);
        } else {
            trackMouse(at);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        const bool moved = dragging_;
        const auto clicked = pressed_;
        const auto released = buttonAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        dragging_ = false;
        pressed_.reset();
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (moved) savePosition();
        else if (clicked && matches(clicked, released)) invoke(*clicked);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (dragging_) {
            dragging_ = false;
            savePosition();
        }
        pressed_.reset();
        return 0;
    case WM_MOUSELEAVE:
        tracking_ = false;
        if (hot_) {
            hot_.reset();
            render();
        }
        return 0;
    case WM_MOUSEWHEEL: {
        wheel_ += GET_WHEEL_DELTA_WPARAM(wParam);
        const int steps = wheel_ / WHEEL_DELTA;
        wheel_ %= WHEEL_DELTA;
        if (steps) scrollBy(-steps * dip(82));
        return 0;
    }
    case WM_KEYDOWN:
        if (wParam == 'N' && GetKeyState(VK_CONTROL) < 0) {
            invoke({Action::Add, {}});
            return 0;
        }
        if (wParam == VK_PRIOR || wParam == VK_NEXT) {
            scrollBy(dip(wParam == VK_PRIOR ? -191 : 191));
            return 0;
        }
        if (wParam == VK_TAB && buttons_.size() > 1) {
            const auto begin = std::find_if(buttons_.begin(), buttons_.end(),
                                           [](const Button& button) { return button.action != Action::Move; });
            const auto current = std::find_if(begin, buttons_.end(),
                                             [&](const Button& button) { return matches(focus_, button); });
            const bool backward = GetKeyState(VK_SHIFT) < 0;
            const auto target = backward
                ? (current == begin ? buttons_.end() - 1 : current - 1)
                : (current == buttons_.end() || current + 1 == buttons_.end() ? begin : current + 1);
            focus_ = *target;
            render();
            return 0;
        }
        if ((wParam == VK_SPACE || wParam == VK_RETURN) && focus_) {
            invoke(*focus_);
            return 0;
        }
        break;
    case WM_KILLFOCUS:
        focus_.reset();
        render();
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd_, hoverTimer);
        if (tray_.cbSize) Shell_NotifyIconW(NIM_DELETE, &tray_);
        if (trayIcon_) DestroyIcon(trayIcon_);
        for (auto handle : {heading_, body_, small_}) if (handle) DeleteObject(handle);
        heading_ = body_ = small_ = nullptr;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    std::wstring exe(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (!length || length >= exe.size()) return 1;
    exe.resize(length);
    const auto folder = fs::path(exe).parent_path();
    Storage storage(folder / L"data");
    const DWORD locked = storage.lock();
    if (locked != ERROR_SUCCESS) {
        const auto* message = locked == ERROR_SHARING_VIOLATION || locked == ERROR_DELETE_PENDING
            ? L"这个目录中的案上已在运行。请查看任务栏通知区域。"
            : L"无法在软件目录写入文件。请把整个软件文件夹解压到可写位置后再打开。";
        MessageBoxW(nullptr, message, title, MB_ICONINFORMATION | MB_OK);
        return 1;
    }
    State state;
    if (!storage.load(state)) {
        MessageBoxW(nullptr, L"无法读取 data\\todo.tsv。请检查文件格式和读取权限。",
                    title, MB_ICONERROR | MB_OK);
        return 1;
    }
    Gdiplus::GdiplusStartupInput startup;
    ULONG_PTR graphics = 0;
    if (Gdiplus::GdiplusStartup(&graphics, &startup, nullptr) != Gdiplus::Ok) return 1;

    App app(instance, storage, std::move(state));
    if (!app.open()) {
        Gdiplus::GdiplusShutdown(graphics);
        MessageBoxW(nullptr, L"无法打开案上窗口。", title, MB_ICONERROR | MB_OK);
        return 1;
    }
    MSG msg{};
    BOOL result = 0;
    while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Gdiplus::GdiplusShutdown(graphics);
    return result < 0 ? 1 : static_cast<int>(msg.wParam);
}
