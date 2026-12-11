#include "font.h"
#include "painter.h"
#include "resource.h"
#include "settings.h"
#include "storage.h"

#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <memory>
#include <objidl.h>
#include <gdiplus.h>
#include <optional>

namespace {
constexpr wchar_t title[] = L"案上";
constexpr wchar_t windowClass[] = L"Anshang.Portable";
constexpr int margin = 24, taskLeft = 56;
constexpr int baseWidth = 352, baseFont = 18;
constexpr UINT trayMessage = WM_APP + 1;
constexpr UINT_PTR hoverTimer = 1;

enum class Action : UINT {
    Move = 1, Top, Lock, Add, ToggleTask, Settings, Exit, Open
};

struct Button {
    Action action;
    RECT area;
    size_t index = 0;
};

struct Palette {
    COLORREF text, quiet, accent;
};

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
    HFONT heading_ = nullptr, body_ = nullptr, completed_ = nullptr, small_ = nullptr, entry_ = nullptr;
    std::unique_ptr<Painter> surface_;
    std::vector<size_t> visibleRows_;
    std::vector<Button> buttons_;
    std::optional<Button> pressed_;
    std::optional<Button> hover_;
    POINT dragOffset_{};
    bool dragging_ = false;
    bool overflow_ = false;
    bool repaintPending_ = false;
    int rowPitch_ = 0;
    int panelWidth_ = 0;
    int fontPixels() const { return std::clamp(MulDiv(baseFont, state_.fontPercent, 100), 9, 40); }
    int titlePixels() const { return std::clamp(MulDiv(baseFont + 6, state_.titlePercent, 100), 9, 48); }
    int entryPixels() const { return std::clamp(MulDiv(baseFont - 3, state_.entryPercent, 100), 9, 40); }
    int headerHeight() const { return std::max(56, titlePixels() + 32); }
    int listTop() const { return dip(std::max(headerHeight(), entryPixels() + 30)); }
    int panelHeight_ = 0;
    int modal_ = 0;
    ULONGLONG revealUntil_ = 0;

    int dip(int value) const { return MulDiv(value, dpi_, 96); }
    RECT area(int x, int y, int w, int h) const { return {dip(x), dip(y), dip(x + w), dip(y + h)}; }
    bool savePanel(PanelSettings next);
    bool saveError(HWND owner = nullptr);
    bool insertTask(Task& task, HWND editor);
    void render();
    void requestRepaint();
    void collectVisibleRows(int limit);
    void sizePanel(HMONITOR monitor = nullptr);
    void invoke(Button button);
    bool updateSetting(Setting setting, size_t index, const std::wstring& family);
    void refreshPanel();
    void trayMenu(POINT at);
    void addTray();
    void updateTrayTip();
    void syncLock();
    void showBriefly();
    void syncOptions();
    void pollHover();
    void place(int x, int y);
    bool savePosition();
    void setDpi(UINT dpi, HMONITOR monitor = nullptr);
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
                         0, 0, dip(baseWidth), dip(120), nullptr, nullptr, instance_, this)) return false;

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

void App::setDpi(UINT dpi, HMONITOR monitor) {
    dpi_ = dpi ? dpi : 96;
    for (auto handle : {heading_, body_, completed_, small_, entry_}) if (handle) DeleteObject(handle);
    const int text = fontPixels();
    heading_ = font_.create(dip(titlePixels()), FW_MEDIUM);
    body_ = font_.create(dip(text));
    completed_ = font_.create(dip(text), FW_NORMAL, true);
    small_ = font_.create(dip(std::clamp(text - 3, 9, 22)));
    entry_ = font_.create(dip(entryPixels()));
    sizePanel(monitor);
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
    sizePanel(monitor);
    const auto& work = info.rcWork;
    if (initial) {
        x = work.right - (panelWidth_ + dip(28));
        y = work.top + dip(44);
    }
    x = std::clamp<int>(x, work.left, std::max<LONG>(work.left, work.right - panelWidth_));
    y = std::clamp<int>(y, work.top, std::max<LONG>(work.top, work.bottom - panelHeight_));
    const UINT priorDpi = dpi_;
    SetWindowPos(hwnd_, nullptr, x, y, panelWidth_, panelHeight_, SWP_NOACTIVATE | SWP_NOZORDER);
    if (priorDpi != dpi_) place(originalX, originalY);
}

bool App::savePosition() {
    RECT bounds{};
    GetWindowRect(hwnd_, &bounds);
    place(bounds.left, bounds.top);
    GetWindowRect(hwnd_, &bounds);
    if (bounds.left == state_.x && bounds.top == state_.y) return true;
    PanelSettings next = state_;
    next.x = bounds.left;
    next.y = bounds.top;
    if (savePanel(std::move(next))) return true;
    place(state_.x, state_.y);
    return false;
}

bool App::savePanel(PanelSettings next) {
    if (!storage_.savePanel(next)) return saveError();
    static_cast<PanelSettings&>(state_) = std::move(next);
    return true;
}

bool App::saveError(HWND owner) {
    ++modal_;
    MessageBoxW(owner ? owner : hwnd_,
                L"无法保存 data\\anshang.db。请稍后重试，或检查软件目录的写入权限和磁盘空间。",
                title, MB_ICONERROR | MB_OK);
    --modal_;
    return false;
}

bool App::insertTask(Task& task, HWND editor) {
    if (!storage_.add(task)) return saveError(editor);
    state_.tasks.push_back(std::move(task));
    refreshPanel();
    return true;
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
        hover_.reset();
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
        if (!visible && (state_.topmost || isDesktop(point))) {
            render();
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        }
    } else if (visible) {
        hover_.reset();
        ShowWindow(hwnd_, SW_HIDE);
    }
}

void App::collectVisibleRows(int limit) {
    visibleRows_.clear();
    overflow_ = false;
    const auto append = [&](size_t index) {
        if (static_cast<int>(visibleRows_.size()) == limit) {
            overflow_ = true;
            return false;
        }
        visibleRows_.push_back(index);
        return true;
    };
    for (size_t i = state_.tasks.size(); i > 0; --i) {
        if (state_.tasks[i - 1].stage == Stage::Todo && !append(i - 1)) return;
    }
    for (size_t i = 0; i < state_.tasks.size(); ++i) {
        if (state_.tasks[i].stage == Stage::Done && !append(i)) return;
    }
}

void App::sizePanel(HMONITOR monitor) {
    if (!monitor) monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO limits{sizeof(limits)};
    int maxHeight = dip(1120);
    panelWidth_ = dip(std::clamp(MulDiv(baseWidth, state_.widthPercent, 100), 160, 1200));
    if (GetMonitorInfoW(monitor, &limits)) {
        maxHeight = limits.rcWork.bottom - limits.rcWork.top;
        panelWidth_ = std::min<int>(panelWidth_, limits.rcWork.right - limits.rcWork.left);
    }
    const int padding = std::min(listTop() + dip(8), std::max(0, maxHeight - 1));
    const int pitch = dip(std::clamp(fontPixels() + 8, 18, 48));
    const int available = std::max(1, maxHeight - padding);
    rowPitch_ = std::clamp(pitch, 1, available);
    const int capacity = available / rowPitch_;
    collectVisibleRows(std::min(state_.rows, capacity));
    if (overflow_ && static_cast<int>(visibleRows_.size()) == capacity) {
        if (capacity > 1) visibleRows_.pop_back();
        else overflow_ = false;
    }
    const int shown = std::max(1, static_cast<int>(visibleRows_.size()) + (overflow_ ? 1 : 0));
    panelHeight_ = padding + shown * rowPitch_;
}

void App::requestRepaint() {
    if (repaintPending_) return;
    repaintPending_ = InvalidateRect(hwnd_, nullptr, FALSE) != FALSE;
}

void App::render() {
    repaintPending_ = false;
    if (!body_) return;
    if (!surface_ || !surface_->fits(panelWidth_, panelHeight_)) {
        surface_ = std::make_unique<Painter>(panelWidth_, panelHeight_);
    }
    if (!surface_->ready()) return;
    auto& paint = *surface_;
    paint.clear();
    buttons_.clear();
    const Palette colors = state_.darkText
        ? Palette{RGB(35, 37, 34), RGB(85, 82, 76), RGB(112, 74, 30)}
        : Palette{RGB(245, 241, 233), RGB(206, 203, 195), RGB(241, 216, 173)};
    // The panel stays fully transparent; only interactive spaces get a soft, rounded tint.
    const COLORREF tint = state_.darkText ? RGB(18, 20, 18) : RGB(255, 255, 255);
    const int hoverAlpha = state_.darkText ? 20 : 26;
    const int pressAlpha = state_.darkText ? 38 : 54;
    const auto lit = [&](Action action, size_t index) -> int {
        if (matches(pressed_, Button{action, {}, index})) return pressAlpha;
        if (matches(hover_, Button{action, {}, index})) return hoverAlpha;
        return 0;
    };
    const auto button = [&](Action action, RECT hit, size_t index = 0) {
        if (state_.locked) return;
        buttons_.push_back({action, hit, index});
        paint.hitArea(hit);
    };

    constexpr UINT centeredLine = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS;
    const RECT heading = area(margin, 13, std::max(69, titlePixels() * 2 + 12), headerHeight() - 13);
    button(Action::Move, heading);
    if (const int alpha = lit(Action::Move, 0)) {
        RECT plate = heading;
        InflateRect(&plate, dip(8), dip(5));
        paint.plate(plate, dip(11), tint, alpha);
    }
    paint.text(heading_, title, heading, centeredLine, colors.text);

    const int right = panelWidth_ - dip(margin);
    const int smallSize = std::clamp(fontPixels() - 3, 9, 22);
    const int entrySize = entryPixels();
    const int labelWidth = panelWidth_ >= dip(150 + entrySize * 4 + 8) ? dip(entrySize * 4 + 8) : 0;
    const RECT add{right - labelWidth - dip(24), dip(17), right, listTop() - dip(7)};
    if (!state_.locked) {
        button(Action::Add, add);
        if (const int alpha = lit(Action::Add, 0)) {
            RECT plate = add;
            InflateRect(&plate, dip(9), dip(4));
            paint.plate(plate, dip(13), tint, alpha);
        }
        paint.icon(Icon::Plus, {add.left, add.top, add.left + dip(22), add.bottom}, dip(19), colors.text);
        if (labelWidth)
            paint.text(entry_, L"新建待办", {add.left + dip(24), add.top, right, add.bottom}, centeredLine, colors.text);
    }

    int top = listTop();
    if (visibleRows_.empty() && !overflow_) {
        paint.text(body_, L"还没有待办", {dip(margin), top, right, top + rowPitch_},
                   centeredLine, colors.quiet);
    }
    for (const auto index : visibleRows_) {
        const auto& task = state_.tasks[index];
        const bool done = task.stage == Stage::Done;
        // The whole row toggles, so the rounded hover surface matches the clickable space.
        const RECT rowArea{dip(16), top, right, top + rowPitch_};
        button(Action::ToggleTask, rowArea, index);
        if (const int alpha = lit(Action::ToggleTask, index)) {
            RECT plate = rowArea;
            InflateRect(&plate, -dip(2), -dip(1));
            paint.plate(plate, dip(10), tint, alpha);
        }
        const RECT square{dip(22), top, dip(48), top + rowPitch_};
        paint.icon(done ? Icon::Checked : Icon::Square, square, std::min(dip(19), rowPitch_), done ? colors.accent : colors.quiet);
        int textEnd = right;
        if (state_.showDue && task.dueDate) {
            const int dateWidth = dip(smallSize * 6);
            if (right - dateWidth >= dip(taskLeft) + dip(56)) {
                const auto date = formatDueDate(task.dueDate);
                paint.text(small_, date, {right - dateWidth, top, right, top + rowPitch_},
                           centeredLine | DT_RIGHT, colors.quiet);
                textEnd = right - dateWidth - dip(8);
            }
        }
        paint.text(done ? completed_ : body_, task.text,
                   {dip(taskLeft), top, textEnd, top + rowPitch_}, centeredLine,
                   done ? colors.quiet : colors.text);
        top += rowPitch_;
    }
    if (overflow_) {
        paint.text(body_, L"…", {dip(taskLeft), top, right, top + rowPitch_}, centeredLine, colors.quiet);
    }
    paint.present(hwnd_);
}

void App::refreshPanel() {
    RECT bounds{};
    GetWindowRect(hwnd_, &bounds);
    sizePanel();
    if (bounds.right - bounds.left != panelWidth_ || bounds.bottom - bounds.top != panelHeight_) {
        place(bounds.left, bounds.top);
    }
    render();
}

void moveTask(State& state, size_t index, Stage stage) {
    const auto task = state.tasks.begin() + index;
    if (stage == Stage::Trash) task->restoreTo = task->stage;
    task->stage = stage;
    std::rotate(task, task + 1, state.tasks.end());
}

bool App::updateSetting(Setting setting, size_t index, const std::wstring& family) {
    PanelSettings next = state_;
    switch (setting) {
    case Setting::Topmost: next.topmost = !next.topmost; break;
    case Setting::Hover: next.hover = !next.hover; break;
    case Setting::ShowDue: next.showDue = !next.showDue; break;
    case Setting::Width: next.widthPercent = static_cast<int>(index); break;
    case Setting::Rows: next.rows = static_cast<int>(index); break;
    case Setting::FontSize: next.fontPercent = static_cast<int>(index); break;
    case Setting::TitleFontSize: next.titlePercent = static_cast<int>(index); break;
    case Setting::EntryFontSize: next.entryPercent = static_cast<int>(index); break;
    case Setting::DarkText: next.darkText = !next.darkText; break;
    case Setting::FontFamily: next.fontFamily = family; break;
    case Setting::ResetPosition: {
        if (state_.locked) return false;
        place(CW_USEDEFAULT, CW_USEDEFAULT);
        const bool saved = savePosition();
        render();
        if (saved) showBriefly();
        return saved;
    }
    case Setting::ToggleTask:
    case Setting::Trash:
    case Setting::Restore: {
        const auto& task = state_.tasks[index];
        const Stage target = setting == Setting::Trash ? Stage::Trash :
                             setting == Setting::Restore ? task.restoreTo :
                             setting == Setting::ToggleTask && task.stage == Stage::Done ? Stage::Todo : Stage::Done;
        if (!storage_.setStage(task.id, target)) return saveError();
        moveTask(state_, index, target);
        refreshPanel();
        return true;
    }
    case Setting::Delete:
        if (!storage_.erase(state_.tasks[index].id)) return saveError();
        state_.tasks.erase(state_.tasks.begin() + index);
        refreshPanel();
        return true;
    case Setting::EmptyTrash:
        if (!storage_.emptyTrash()) return saveError();
        state_.tasks.erase(std::remove_if(state_.tasks.begin(), state_.tasks.end(),
                                         [](const Task& task) { return task.stage == Stage::Trash; }), state_.tasks.end());
        refreshPanel();
        return true;
    }
    if (!savePanel(std::move(next))) return false;
    if (setting == Setting::FontFamily) font_.setFamily(state_.fontFamily);
    if (setting == Setting::FontFamily || setting == Setting::FontSize ||
        setting == Setting::TitleFontSize || setting == Setting::EntryFontSize) setDpi(dpi_);
    if (setting == Setting::Hover) revealUntil_ = 0;
    if (setting == Setting::Topmost || setting == Setting::Hover) syncOptions();
    else refreshPanel();
    return true;
}

void App::invoke(Button button) {
    switch (button.action) {
    case Action::Top: updateSetting(Setting::Topmost, 0, {}); return;
    case Action::Exit: DestroyWindow(hwnd_); return;
    case Action::Move: return;
    case Action::Settings:
    case Action::Open: {
        ++modal_;
        showSettings(instance_, hwnd_, state_, font_,
                     [this](Setting setting, size_t index, const std::wstring& family) {
                         return updateSetting(setting, index, family);
                     },
                     [this](Task& task, HWND editor) { return insertTask(task, editor); },
                     button.action == Action::Settings);
        --modal_;
        return;
    }
    default:
        break;
    }

    switch (button.action) {
    case Action::Lock: {
        PanelSettings next = state_;
        next.locked = !next.locked;
        if (!savePanel(std::move(next))) return;
        syncLock();
        updateTrayTip();
        render();
        return;
    }
    case Action::Add: {
        SetForegroundWindow(hwnd_);
        ++modal_;
        showTaskEditor(instance_, hwnd_, font_,
                       [this](Task& task, HWND editor) { return insertTask(task, editor); });
        --modal_;
        return;
    }
    case Action::ToggleTask:
        updateSetting(Setting::ToggleTask, button.index, {});
        return;
    default:
        return;
    }
}

void App::trayMenu(POINT at) {
    const auto popup = CreatePopupMenu();
    if (!popup) return;
    auto entry = [&](Action action, const wchar_t* label, UINT flags = 0) {
        AppendMenuW(popup, MF_STRING | flags, static_cast<UINT_PTR>(action), label);
    };
    entry(Action::Settings, L"设置");
    AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
    entry(Action::Lock, state_.locked ? L"解锁" : L"锁定");
    entry(Action::Top, L"置顶", state_.topmost ? MF_CHECKED : 0);
    AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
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

std::optional<Button> App::buttonAt(POINT at) const {
    for (const auto& button : buttons_) if (PtInRect(&button.area, at)) return button;
    return std::nullopt;
}

LRESULT App::dispatch(UINT message, WPARAM wParam, LPARAM lParam) {
    if (trayRestart_ && message == trayRestart_) {
        addTray();
        return 0;
    }
    if (message == WM_NCHITTEST) {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &point);
        return !state_.locked && buttonAt(point) ? HTCLIENT : HTTRANSPARENT;
    }
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (state_.locked) {
        if ((message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) ||
            (message >= WM_KEYFIRST && message <= WM_KEYLAST) || message == WM_CONTEXTMENU) return 0;
    }
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(hwnd_, &paint);
        EndPaint(hwnd_, &paint);
        if (repaintPending_) render();
        return 0;
    }
    case WM_DPICHANGED: {
        const auto& rect = *reinterpret_cast<RECT*>(lParam);
        setDpi(HIWORD(wParam), MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST));
        SetWindowPos(hwnd_, nullptr, rect.left, rect.top, panelWidth_, panelHeight_,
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
        if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
            invoke({Action::Open, {}});
        } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            POINT at{};
            GetCursorPos(&at);
            trayMenu(at);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        const POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        pressed_ = buttonAt(at);
        if (!pressed_) return 0;
        SetCapture(hwnd_);
        if (pressed_->action == Action::Move) {
            dragOffset_ = at;
            dragging_ = true;
        }
        render();
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (dragging_) {
            POINT at{};
            GetCursorPos(&at);
            SetWindowPos(hwnd_, nullptr, at.x - dragOffset_.x, at.y - dragOffset_.y, 0, 0,
                         SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE);
            return 0;
        }
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&track);
        const auto target = buttonAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        if (!matches(hover_, target)) {
            hover_ = target;
            requestRepaint();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (hover_) {
            hover_.reset();
            requestRepaint();
        }
        return 0;
    case WM_LBUTTONUP: {
        const bool moved = dragging_;
        const auto clicked = pressed_;
        const auto released = buttonAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        dragging_ = false;
        pressed_.reset();
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (moved) {
            savePosition();
            render();
        } else if (clicked) {
            requestRepaint();
            if (matches(clicked, released)) invoke(*clicked);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (dragging_) {
            dragging_ = false;
            savePosition();
        }
        if (pressed_) {
            pressed_.reset();
            render();
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd_, &point);
            const auto target = buttonAt(point);
            if (target) {
                SetCursor(LoadCursorW(nullptr, target->action == Action::Move ? IDC_SIZEALL : IDC_HAND));
                return TRUE;
            }
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd_, hoverTimer);
        if (tray_.cbSize) Shell_NotifyIconW(NIM_DELETE, &tray_);
        if (trayIcon_) DestroyIcon(trayIcon_);
        for (auto handle : {heading_, body_, completed_, small_, entry_}) if (handle) DeleteObject(handle);
        heading_ = body_ = completed_ = small_ = entry_ = nullptr;
        surface_.reset();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_DATE_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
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
        MessageBoxW(nullptr, L"无法读取 data\\anshang.db。请检查文件格式和读取权限。",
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
