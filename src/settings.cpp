#include "settings.h"
#include "resource.h"

#include <commctrl.h>
#include <algorithm>
#include <array>
#include <cwctype>
#include <string_view>

namespace {
constexpr int width = 776, height = 490, sidebarWidth = 162;
constexpr int content = 190, end = 748;
constexpr COLORREF canvas = RGB(248, 249, 246), sidebar = RGB(240, 243, 238);
constexpr COLORREF paper = RGB(255, 255, 253), border = RGB(218, 226, 218);
constexpr COLORREF ink = RGB(30, 43, 36), muted = RGB(77, 95, 83);
constexpr COLORREF accent = RGB(29, 98, 71), selected = RGB(221, 237, 227);
constexpr COLORREF hover = RGB(232, 241, 234), danger = RGB(156, 47, 49);

enum Control : int {
    NavDetails = 2101, NavPreferences, NavTrash, Topmost, Hover, Reset, FontFamily, DarkText,
    TaskList, TaskText, TrashTask, Restore, Delete, EmptyTrash
};
constexpr std::array pages{NavDetails, NavPreferences, NavTrash};
constexpr std::array<const wchar_t*, 3> titles{L"待办详情", L"设置", L"回收站"};
constexpr std::array preferences{Topmost, Hover, Reset, FontFamily, DarkText};

void solid(HDC dc, RECT rect, COLORREF color) {
    auto brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

void round(HDC dc, RECT rect, int radius, COLORREF fill, COLORREF outline) {
    const auto brush = CreateSolidBrush(fill);
    const auto pen = CreatePen(PS_SOLID, 1, outline);
    const auto oldBrush = SelectObject(dc, brush);
    const auto oldPen = SelectObject(dc, pen);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius * 2, radius * 2);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

void text(HDC dc, HFONT font, std::wstring_view value, RECT rect, COLORREF color,
          UINT format = DT_SINGLELINE | DT_VCENTER) {
    const auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, value.data(), static_cast<int>(value.size()), &rect, format | DT_NOPREFIX);
    SelectObject(dc, old);
}

class Dialog {
public:
    explicit Dialog(const Font& font) : font_(font) {}
    virtual ~Dialog() {
        for (auto handle : {heading_, label_, body_, caption_}) if (handle) DeleteObject(handle);
        DeleteObject(paperBrush_);
    }
    static INT_PTR CALLBACK procedure(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam);

protected:
    const Font& font_;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    HFONT heading_ = nullptr, label_ = nullptr, body_ = nullptr, caption_ = nullptr;
    HBRUSH paperBrush_ = CreateSolidBrush(paper);

    int px(int value) const { return MulDiv(value, dpi_, 96); }
    RECT rect(int x, int y, int w, int h) const { return {px(x), px(y), px(x + w), px(y + h)}; }
    HWND control(int id) const { return GetDlgItem(hwnd_, id); }
    void addControl(int id, const wchar_t* type, const wchar_t* label, DWORD style, DWORD extended = 0);
    void move(int id, int x, int y, int w, int h);
    void setFonts();
    void fit(int w, int h);
    void button(const DRAWITEMSTRUCT& item, COLORREF color, bool primary = false);
    virtual void initialize() = 0;
    virtual void layout() = 0;
    virtual void paint(HDC dc) = 0;
    virtual bool command(int id, int code) = 0;
    virtual void draw(const DRAWITEMSTRUCT& item) = 0;
    virtual int initialFocus() const = 0;
};

void Dialog::addControl(int id, const wchar_t* type, const wchar_t* label, DWORD style, DWORD extended) {
    CreateWindowExW(extended, type, label, WS_CHILD | WS_TABSTOP | style, 0, 0, 0, 0, hwnd_,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
}

void Dialog::move(int id, int x, int y, int w, int h) {
    MoveWindow(control(id), px(x), px(y), px(w), px(h), TRUE);
}

void Dialog::setFonts() {
    const auto previous = body_;
    for (auto handle : {heading_, label_, caption_}) if (handle) DeleteObject(handle);
    heading_ = font_.create(px(28), FW_SEMIBOLD);
    label_ = font_.create(px(15), FW_SEMIBOLD);
    body_ = font_.create(px(15));
    caption_ = font_.create(px(13));
    EnumChildWindows(hwnd_, [](HWND child, LPARAM handle) -> BOOL {
        SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(handle), FALSE);
        return TRUE;
    }, reinterpret_cast<LPARAM>(body_));
    SendMessageW(hwnd_, WM_SETFONT, reinterpret_cast<WPARAM>(body_), FALSE);
    if (previous) DeleteObject(previous);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void Dialog::fit(int w, int h) {
    RECT frame = rect(0, 0, w, h);
    AdjustWindowRectExForDpi(&frame, GetWindowLongW(hwnd_, GWL_STYLE), FALSE,
                            GetWindowLongW(hwnd_, GWL_EXSTYLE), dpi_);
    SetWindowPos(hwnd_, nullptr, 0, 0, frame.right - frame.left, frame.bottom - frame.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void Dialog::button(const DRAWITEMSTRUCT& item, COLORREF color, bool primary) {
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    solid(item.hDC, item.rcItem, canvas);
    const auto fill = disabled ? sidebar : primary ? (pressed ? RGB(22, 77, 55) : accent) : pressed ? hover : paper;
    round(item.hDC, item.rcItem, px(7), fill, primary && !disabled ? fill : border);
    wchar_t label[64]{};
    GetWindowTextW(item.hwndItem, label, static_cast<int>(std::size(label)));
    text(item.hDC, label_, label, item.rcItem, disabled ? muted : primary ? paper : color,
         DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
        auto focus = item.rcItem;
        InflateRect(&focus, -px(5), -px(4));
        DrawFocusRect(item.hDC, &focus);
    }
}

INT_PTR CALLBACK Dialog::procedure(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        auto* self = reinterpret_cast<Dialog*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        self->hwnd_ = dialog;
        const auto dpi = GetDpiForWindow(dialog);
        self->dpi_ = dpi ? dpi : 96;
        self->initialize();
        self->setFonts();
        self->layout();
        SetFocus(self->control(self->initialFocus()));
        return FALSE;
    }
    auto* self = reinterpret_cast<Dialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!self) return FALSE;
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        self->paint(BeginPaint(dialog, &paint));
        EndPaint(dialog, &paint);
        return TRUE;
    }
    case WM_DRAWITEM:
        self->draw(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX:
        SetTextColor(reinterpret_cast<HDC>(wParam), ink);
        SetBkColor(reinterpret_cast<HDC>(wParam), paper);
        return reinterpret_cast<INT_PTR>(self->paperBrush_);
    case WM_COMMAND:
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
        return self->command(LOWORD(wParam), HIWORD(wParam));
    case WM_CLOSE:
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    case WM_DPICHANGED: {
        self->dpi_ = HIWORD(wParam);
        const auto& suggested = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(dialog, nullptr, suggested.left, suggested.top, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        self->setFonts();
        self->layout();
        return TRUE;
    }
    default:
        return FALSE;
    }
}

class Settings final : public Dialog {
public:
    Settings(const State& state, const Font& font, SettingsPage page, UpdateSetting update)
        : Dialog(font), page_(page), state_(state), update_(std::move(update)) {}

private:
    SettingsPage page_;
    const State& state_;
    UpdateSetting update_;
    std::vector<size_t> rows_;
    size_t pending_ = 0;
    size_t done_ = 0;

    int initialFocus() const override { return pages[static_cast<size_t>(page_)]; }
    void initialize() override;
    void layout() override;
    void paint(HDC dc) override;
    void draw(const DRAWITEMSTRUCT& item) override;
    bool command(int id, int code) override;
    void show(SettingsPage page);
    void refreshList();
    void refreshSelection();
    void refreshOptions();
    const Task* selectedTask() const;
};

void Settings::initialize() {
    const auto addButton = [&](int id, const wchar_t* name) { addControl(id, L"BUTTON", name, BS_OWNERDRAW); };
    for (size_t i = 0; i < pages.size(); ++i) {
        addControl(pages[i], L"BUTTON", titles[i], BS_OWNERDRAW | WS_VISIBLE);
    }
    addButton(Topmost, L"窗口置顶");
    addButton(Hover, L"悬停显示");
    addButton(Reset, L"重置位置");
    addControl(FontFamily, L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_SORT | WS_VSCROLL);
    addButton(DarkText, L"深色文字");
    addControl(TaskList, L"LISTBOX", L"", LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_NODATA |
                                          LBS_NOINTEGRALHEIGHT | WS_VSCROLL);
    addControl(TaskText, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL);
    addButton(TrashTask, L"移入回收站");
    addButton(Restore, L"恢复");
    addButton(Delete, L"永久删除");
    addButton(EmptyTrash, L"清空回收站");

    for (const auto& family : Font::installedFamilies()) {
        SendDlgItemMessageW(hwnd_, FontFamily, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(family.c_str()));
    }
    const auto selected = SendDlgItemMessageW(hwnd_, FontFamily, CB_FINDSTRINGEXACT, -1,
                                              reinterpret_cast<LPARAM>(font_.family().c_str()));
    SendDlgItemMessageW(hwnd_, FontFamily, CB_SETCURSEL, selected, 0);
    SetWindowTextW(control(TaskText), L"");
    show(page_);
}

void Settings::layout() {
    fit(width, height);
    for (size_t i = 0; i < pages.size(); ++i) move(pages[i], 17, 91 + 45 * static_cast<int>(i), 128, 38);
    move(FontFamily, content + 16, 151, 235, 238);
    move(DarkText, 412, 200, 46, 28);
    move(Topmost, 684, 299, 47, 28);
    move(Hover, 684, 352, 47, 28);
    move(Reset, 630, 405, 102, 30);
    SendDlgItemMessageW(hwnd_, TaskList, LB_SETITEMHEIGHT, 0, px(43));
    move(TaskList, content + 8, 118, 291, 328);
    move(TaskText, 526, 158, 201, 188);
    move(TrashTask, 524, 413, 208, 35);
    move(Restore, 524, 369, 208, 35);
    move(Delete, 524, 413, 208, 35);
    move(EmptyTrash, end - 112, 33, 112, 34);
}

void Settings::refreshList() {
    const auto list = control(TaskList);
    const auto oldIndex = static_cast<int>(SendMessageW(list, LB_GETCURSEL, 0, 0));
    const auto oldTop = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    rows_.clear();
    pending_ = done_ = 0;
    const auto collect = [&](Stage stage, bool reverse) {
        for (size_t i = 0; i < state_.tasks.size(); ++i) {
            const size_t index = reverse ? state_.tasks.size() - i - 1 : i;
            if (state_.tasks[index].stage != stage) continue;
            rows_.push_back(index);
        }
    };
    if (page_ == SettingsPage::Trash) {
        collect(Stage::Trash, true);
    } else {
        collect(Stage::Todo, true);
        pending_ = rows_.size();
        collect(Stage::Done, false);
        done_ = rows_.size() - pending_;
    }

    SendMessageW(list, LB_SETCOUNT, rows_.size(), 0);
    if (!rows_.empty()) {
        SendMessageW(list, LB_SETTOPINDEX, oldTop, 0);
        SendMessageW(list, LB_SETCURSEL, std::clamp(oldIndex, 0, static_cast<int>(rows_.size()) - 1), 0);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    ShowWindow(list, rows_.empty() ? SW_HIDE : SW_SHOWNA);
    InvalidateRect(list, nullptr, TRUE);
    refreshSelection();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

const Task* Settings::selectedTask() const {
    const auto index = SendDlgItemMessageW(hwnd_, TaskList, LB_GETCURSEL, 0, 0);
    return index >= 0 && static_cast<size_t>(index) < rows_.size() ? &state_.tasks[rows_[index]] : nullptr;
}

void Settings::refreshSelection() {
    const bool details = page_ == SettingsPage::Details;
    const bool trash = page_ == SettingsPage::Trash;
    const auto* task = details || trash ? selectedTask() : nullptr;
    if (task) {
        SetWindowTextW(control(TaskText), task->text.c_str());
        SendDlgItemMessageW(hwnd_, TaskText, EM_SETSEL, 0, 0);
    }
    for (const auto id : {TaskText, TrashTask, Restore, Delete, EmptyTrash}) {
        const bool display = task && (id == TaskText ||
            (details && id == TrashTask) ||
            (trash && (id == Restore || id == Delete || id == EmptyTrash)));
        ShowWindow(control(id), display ? SW_SHOWNA : SW_HIDE);
    }
    EnableWindow(control(TrashTask), task && task->stage == Stage::Done);
}

void Settings::refreshOptions() {
    SetWindowTextW(control(Topmost), state_.topmost ? L"始终置顶，已开启" : L"始终置顶，已关闭");
    SetWindowTextW(control(Hover), state_.hover ? L"悬停显示，已开启" : L"悬停显示，已关闭");
    SetWindowTextW(control(DarkText), state_.darkText ? L"深色文字，已开启" : L"深色文字，已关闭");
    EnableWindow(control(Reset), !state_.locked);
    for (const auto id : {Topmost, Hover, Reset, DarkText}) InvalidateRect(control(id), nullptr, FALSE);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Settings::show(SettingsPage page) {
    page_ = page;
    const bool settings = page == SettingsPage::Preferences;
    for (const auto id : preferences) ShowWindow(control(id), settings ? SW_SHOWNA : SW_HIDE);
    ShowWindow(control(TaskList), settings ? SW_HIDE : SW_SHOWNA);
    if (settings) {
        refreshOptions();
        refreshSelection();
    } else refreshList();
    for (const auto id : pages) InvalidateRect(control(id), nullptr, FALSE);
}

void Settings::paint(HDC dc) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    solid(dc, client, canvas);
    solid(dc, {0, 0, px(sidebarWidth), client.bottom}, sidebar);
    solid(dc, {px(sidebarWidth) - 1, 0, px(sidebarWidth), client.bottom}, border);
    text(dc, label_, L"案上", rect(27, 24, 100, 40), accent);
    text(dc, heading_, titles[static_cast<size_t>(page_)], rect(content, 22, 362, 42), ink);

    if (page_ == SettingsPage::Preferences) {
        text(dc, caption_, L"更改立即应用到桌面和案上的窗口。", rect(content, 69, 420, 22), muted);
        round(dc, rect(content, 107, 286, 129), px(11), paper, border);
        text(dc, label_, L"界面字体", rect(content + 16, 118, 210, 24), ink);
        text(dc, label_, L"深色桌面文字", rect(content + 16, 201, 180, 26), ink);
        const bool dark = state_.darkText;
        const COLORREF background = dark ? RGB(226, 234, 224) : RGB(43, 64, 54);
        const COLORREF foreground = dark ? ink : RGB(245, 241, 233);
        round(dc, rect(489, 107, 259, 129), px(11), background, background);
        text(dc, caption_, L"桌面预览", rect(504, 118, 190, 25), foreground);
        text(dc, heading_, L"案上", rect(504, 152, 200, 34), foreground);
        text(dc, body_, L"□  整理桌面文件", rect(505, 191, 224, 26), foreground);

        text(dc, label_, L"桌面行为", rect(content + 1, 253, 210, 24), ink);
        round(dc, rect(content, 286, end - content, 160), px(11), paper, border);
        const auto line = [&](int y, const wchar_t* name, const wchar_t* hint) {
            text(dc, label_, name, rect(content + 16, y + 3, 104, 35), ink);
            text(dc, caption_, hint, rect(content + 127, y + 3, 286, 35), muted);
        };
        solid(dc, rect(content + 15, 339, end - content - 30, 1), border);
        solid(dc, rect(content + 15, 392, end - content - 30, 1), border);
        line(292, L"始终置顶", L"让待办面板显示在其他窗口前面。");
        line(345, L"悬停显示", L"鼠标移到面板所在区域时显示。");
        line(398, L"窗口位置", state_.locked ? L"从托盘解锁后可重置位置。" : L"把面板移回屏幕右上角。");
        return;
    }

    const bool trash = page_ == SettingsPage::Trash;
    const auto subtitle = trash ? std::to_wstring(rows_.size()) + L" 项 · 恢复后回到已完成"
             : std::to_wstring(pending_) + L" 条待办  ·  " + std::to_wstring(done_) + L" 条已完成";
    text(dc, caption_, subtitle, rect(content, 70, 430, 24), muted);
    round(dc, rect(content, 108, 307, 351), px(11), paper, border);
    round(dc, rect(510, 108, 238, 351), px(11), paper, border);
    text(dc, label_, L"事项内容", rect(525, 122, 200, 26), ink);
    if (rows_.empty()) {
        text(dc, body_, trash ? L"回收站为空" : L"还没有待办", rect(content, 200, 307, 56), muted,
             DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
}

void Settings::draw(const DRAWITEMSTRUCT& item) {
    const auto dc = item.hDC;
    const auto area = item.rcItem;
    const auto id = item.CtlID;
    if (id == TaskList) {
        solid(dc, area, paper);
        if (item.itemID >= rows_.size()) return;
        const auto& task = state_.tasks[rows_[item.itemID]];
        const bool active = (item.itemState & ODS_SELECTED) != 0;
        auto inner = area;
        InflateRect(&inner, -px(3), -px(2));
        if (active) round(dc, inner, px(6), selected, selected);
        const auto status = task.stage == Stage::Todo ? L"待办" : task.stage == Stage::Done ? L"已完成" : L"回收站";
        text(dc, caption_, status, {inner.left + px(9), inner.top, inner.left + px(63), inner.bottom},
             task.stage == Stage::Todo ? accent : muted);
        inner.left += px(67);
        inner.right -= px(8);
        text(dc, body_, task.text, inner, ink, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        return;
    }
    if (id >= NavDetails && id <= NavTrash) {
        const auto index = id - NavDetails;
        const bool current = static_cast<size_t>(page_) == index;
        solid(dc, area, sidebar);
        if (current) {
            round(dc, area, px(7), selected, selected);
            solid(dc, {area.left + px(3), area.top + px(11), area.left + px(6), area.bottom - px(11)}, accent);
        }
        auto label = area;
        label.left += px(14);
        text(dc, current ? label_ : body_, titles[index], label, current ? accent : ink);
        if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
            auto focus = area;
            InflateRect(&focus, -px(7), -px(3));
            DrawFocusRect(dc, &focus);
        }
        return;
    }
    if (id == Topmost || id == Hover || id == DarkText) {
        const bool on = id == Topmost ? state_.topmost : id == Hover ? state_.hover : state_.darkText;
        solid(dc, area, paper);
        RECT track{area.left + px(2), area.top + px(4), area.right - px(2), area.bottom - px(4)};
        round(dc, track, px(10), on ? accent : sidebar, on ? accent : muted);
        const int center = on ? track.right - px(10) : track.left + px(10);
        RECT knob{center - px(6), area.top + px(8), center + px(6), area.bottom - px(8)};
        round(dc, knob, px(6), on ? paper : muted, on ? paper : muted);
        if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) DrawFocusRect(dc, &area);
        return;
    }
    button(item, id == Delete || id == TrashTask || id == EmptyTrash ? danger : accent, id == Restore);
}

bool Settings::command(int id, int code) {
    if (id >= NavDetails && id <= NavTrash) {
        show(static_cast<SettingsPage>(id - NavDetails));
        return true;
    }
    if (id == TaskList) {
        if (code == LBN_SELCHANGE) refreshSelection();
        return true;
    }

    Setting setting;
    size_t index = 0;
    std::wstring family;
    switch (id) {
    case Topmost: setting = Setting::Topmost; break;
    case Hover: setting = Setting::Hover; break;
    case DarkText: setting = Setting::DarkText; break;
    case Reset: setting = Setting::ResetPosition; break;
    case FontFamily: {
        if (code != CBN_SELENDOK) return true;
        const auto current = SendDlgItemMessageW(hwnd_, FontFamily, CB_GETCURSEL, 0, 0);
        wchar_t name[LF_FACESIZE]{};
        if (current == CB_ERR ||
            SendDlgItemMessageW(hwnd_, FontFamily, CB_GETLBTEXT, current, reinterpret_cast<LPARAM>(name)) == CB_ERR) return true;
        if (name == font_.family()) return true;
        family = name;
        setting = Setting::FontFamily;
        break;
    }
    case TrashTask:
    case Restore:
    case Delete: {
        const auto chosen = SendDlgItemMessageW(hwnd_, TaskList, LB_GETCURSEL, 0, 0);
        if (chosen < 0 || static_cast<size_t>(chosen) >= rows_.size()) return true;
        index = rows_[chosen];
        if (id == TrashTask && state_.tasks[index].stage != Stage::Done) return true;
        if (id == Delete && MessageBoxW(hwnd_, L"永久删除选中的事项？", L"案上回收站",
                                      MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return true;
        setting = id == TrashTask ? Setting::Trash : id == Restore ? Setting::Restore : Setting::Delete;
        break;
    }
    case EmptyTrash:
        if (rows_.empty() || MessageBoxW(hwnd_, L"永久删除回收站里的所有事项？", L"案上回收站",
                                         MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return true;
        setting = Setting::EmptyTrash;
        break;
    default:
        return false;
    }

    if (update_(setting, index, family)) {
        if (setting == Setting::FontFamily) setFonts();
        if (page_ == SettingsPage::Preferences) refreshOptions();
        else refreshList();
    } else if (setting == Setting::FontFamily) {
        const auto current = SendDlgItemMessageW(hwnd_, FontFamily, CB_FINDSTRINGEXACT, -1,
                                                 reinterpret_cast<LPARAM>(font_.family().c_str()));
        SendDlgItemMessageW(hwnd_, FontFamily, CB_SETCURSEL, current, 0);
    }
    return true;
}

class TaskEditor final : public Dialog {
public:
    explicit TaskEditor(const Font& font) : Dialog(font) {}
    std::wstring result;

private:
    static constexpr int addTask = 2201;
    std::wstring value() const;
    int initialFocus() const override { return IDC_TASK; }
    void initialize() override;
    void layout() override;
    void paint(HDC dc) override;
    void draw(const DRAWITEMSTRUCT& item) override { button(item, ink, item.CtlID == addTask); }
    bool command(int id, int code) override;
};

void TaskEditor::initialize() {
    addControl(IDC_TASK, L"EDIT", L"", WS_VISIBLE | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL);
    addControl(addTask, L"BUTTON", L"添加待办", WS_VISIBLE | BS_OWNERDRAW);
    addControl(IDCANCEL, L"BUTTON", L"取消", WS_VISIBLE | BS_OWNERDRAW);
    SendDlgItemMessageW(hwnd_, IDC_TASK, EM_SETLIMITTEXT, 500, 0);
    EnableWindow(control(addTask), FALSE);
}

void TaskEditor::layout() {
    fit(488, 273);
    move(IDC_TASK, 39, 93, 410, 92);
    move(IDCANCEL, 273, 217, 76, 35);
    move(addTask, 359, 217, 102, 35);
}

void TaskEditor::paint(HDC dc) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    solid(dc, client, canvas);
    text(dc, heading_, L"新建待办", rect(27, 20, 430, 42), ink);
    round(dc, rect(27, 78, 434, 120), px(10), paper, GetFocus() == control(IDC_TASK) ? accent : border);
    const auto length = GetWindowTextLengthW(control(IDC_TASK));
    const auto counter = std::to_wstring(length) + L" / 500";
    text(dc, caption_, counter, rect(29, 224, 125, 22), muted);
}

std::wstring TaskEditor::value() const {
    wchar_t input[501]{};
    GetDlgItemTextW(hwnd_, IDC_TASK, input, static_cast<int>(std::size(input)));
    std::wstring_view written(input);
    while (!written.empty() && std::iswspace(written.front())) written.remove_prefix(1);
    while (!written.empty() && std::iswspace(written.back())) written.remove_suffix(1);
    if (!written.empty() && written.back() >= 0xd800 && written.back() <= 0xdbff) written.remove_suffix(1);
    auto result = std::wstring(written);
    std::replace_if(result.begin(), result.end(), [](wchar_t c) { return c == L'\r' || c == L'\n' || c == L'\t'; }, L' ');
    return result;
}

bool TaskEditor::command(int id, int code) {
    if (id == IDC_TASK) {
        if (code == EN_CHANGE) {
            EnableWindow(control(addTask), !value().empty());
            const auto counter = rect(29, 224, 125, 22);
            InvalidateRect(hwnd_, &counter, FALSE);
        } else if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
            const auto frame = rect(27, 78, 434, 120);
            InvalidateRect(hwnd_, &frame, FALSE);
        }
        return true;
    }
    if (id != addTask || code != BN_CLICKED) return false;
    result = value();
    if (!result.empty()) EndDialog(hwnd_, IDOK);
    return true;
}

}

void showSettings(HINSTANCE instance, HWND owner, const State& state, const Font& font,
                  SettingsPage page, UpdateSetting update) {
    Settings settings(state, font, page, std::move(update));
    DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_SETTINGS), owner, Dialog::procedure,
                    reinterpret_cast<LPARAM>(static_cast<Dialog*>(&settings)));
}

std::optional<std::wstring> showTaskEditor(HINSTANCE instance, HWND owner, const Font& font) {
    TaskEditor editor(font);
    const auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_ADD), owner, Dialog::procedure,
                                        reinterpret_cast<LPARAM>(static_cast<Dialog*>(&editor)));
    if (result != IDOK) return std::nullopt;
    return std::move(editor.result);
}
