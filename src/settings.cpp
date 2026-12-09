#include "settings.h"
#include "resource.h"

#include <algorithm>
#include <commctrl.h>
#include <objidl.h>
#include <array>
#include <gdiplus.h>
#include <string_view>

namespace {
constexpr int width = 704, height = 446, rail = 163, left = 190, right = 677;
constexpr int firstRow = 88, rowHeight = 68, rowStep = 78;
constexpr COLORREF canvas = RGB(245, 246, 249), sidebar = RGB(237, 239, 244);
constexpr COLORREF white = RGB(255, 255, 255), border = RGB(220, 224, 232);
constexpr COLORREF ink = RGB(30, 38, 53), muted = RGB(81, 92, 113);
constexpr COLORREF accent = RGB(41, 88, 174), selection = RGB(222, 233, 252);
constexpr COLORREF hover = RGB(233, 239, 251), danger = RGB(160, 42, 48);

enum class Page { Desktop, Appearance, Trash };
enum Control : int {
    Desktop = 2101, Appearance, Trash, Topmost, Hover, Reset, FontFamily, DarkText,
    TrashList, Restore, Delete, EmptyTrash
};
constexpr std::array pages{Desktop, Appearance, Trash};
constexpr std::array<const wchar_t*, 3> titles{L"桌面", L"外观", L"回收站"};
constexpr std::array desktopControls{Topmost, Hover, Reset};
constexpr std::array appearanceControls{FontFamily, DarkText};
constexpr std::array trashControls{TrashList, Restore, Delete, EmptyTrash};

void solid(HDC dc, RECT rect, COLORREF color) {
    auto brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

void round(HDC dc, RECT rect, int radius, COLORREF fill, COLORREF outline) {
    using namespace Gdiplus;
    const auto color = [](COLORREF rgb) { return Color(255, GetRValue(rgb), GetGValue(rgb), GetBValue(rgb)); };
    Graphics graphics(dc);
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    const REAL x = static_cast<REAL>(rect.left) + 0.5f, y = static_cast<REAL>(rect.top) + 0.5f;
    const REAL w = static_cast<REAL>(rect.right - rect.left) - 1, h = static_cast<REAL>(rect.bottom - rect.top) - 1;
    const REAL d = static_cast<REAL>(radius * 2);
    GraphicsPath path;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    SolidBrush brush(color(fill));
    graphics.FillPath(&brush, &path);
    if (outline != fill) {
        Pen pen(color(outline));
        graphics.DrawPath(&pen, &path);
    }
}

void text(HDC dc, HFONT font, std::wstring_view value, RECT rect, COLORREF color,
          UINT format = DT_SINGLELINE | DT_VCENTER) {
    const auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, value.data(), static_cast<int>(value.size()), &rect, format | DT_NOPREFIX);
    SelectObject(dc, old);
}

class Settings {
public:
    Settings(const State& state, const Font& font, UpdateSetting update)
        : state_(state), font_(font), update_(std::move(update)) {}
    static INT_PTR CALLBACK procedure(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam);

private:
    HWND dialog_ = nullptr;
    UINT dpi_ = 96;
    Page page_ = Page::Desktop;
    const State& state_;
    const Font& font_;
    UpdateSetting update_;
    Font ui_{L"Microsoft YaHei UI"};
    HFONT heading_ = nullptr, label_ = nullptr, body_ = nullptr, caption_ = nullptr, preview_ = nullptr;
    HBRUSH listBackground_ = nullptr;
    HWND hovered_ = nullptr;
    std::vector<size_t> deleted_;

    int px(int value) const { return MulDiv(value, dpi_, 96); }
    RECT rect(int x, int y, int w, int h) const { return {px(x), px(y), px(x + w), px(y + h)}; }
    HWND control(int id) const { return GetDlgItem(dialog_, id); }
    void initialize();
    void layout(UINT dpi);
    void show(Page page);
    void refreshTrash();
    void refreshOptions();
    void paint(HDC dc);
    void drawItem(const DRAWITEMSTRUCT& item);
    bool command(int id, int code);
    void refreshPreview();
    static LRESULT CALLBACK hoverProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                           UINT_PTR id, DWORD_PTR data);
};

void Settings::initialize() {
    listBackground_ = CreateSolidBrush(white);
    const auto create = [&](int id, const wchar_t* type, const wchar_t* label, DWORD style) {
        auto window = CreateWindowExW(0, type, label, WS_CHILD | WS_TABSTOP | style, 0, 0, 0, 0,
                                     dialog_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                     GetModuleHandleW(nullptr), nullptr);
        if (style == BS_OWNERDRAW) {
            SetWindowSubclass(window, hoverProcedure, 1, reinterpret_cast<DWORD_PTR>(this));
        }
    };
    for (size_t i = 0; i < pages.size(); ++i) create(pages[i], L"BUTTON", titles[i], BS_OWNERDRAW);
    create(Topmost, L"BUTTON", L"窗口置顶", BS_OWNERDRAW);
    create(Hover, L"BUTTON", L"悬停显示", BS_OWNERDRAW);
    create(Reset, L"BUTTON", L"重置位置", BS_OWNERDRAW);
    create(FontFamily, L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_SORT | WS_VSCROLL);
    create(DarkText, L"BUTTON", L"深色文字", BS_OWNERDRAW);
    create(TrashList, L"LISTBOX", L"", LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT | WS_VSCROLL);
    create(Restore, L"BUTTON", L"恢复", BS_OWNERDRAW);
    create(Delete, L"BUTTON", L"永久删除", BS_OWNERDRAW);
    create(EmptyTrash, L"BUTTON", L"清空回收站", BS_OWNERDRAW);

    for (const auto& family : Font::installedFamilies()) {
        SendDlgItemMessageW(dialog_, FontFamily, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(family.c_str()));
    }
    const auto selected = SendDlgItemMessageW(dialog_, FontFamily, CB_FINDSTRINGEXACT, -1,
                                              reinterpret_cast<LPARAM>(font_.family().c_str()));
    SendDlgItemMessageW(dialog_, FontFamily, CB_SETCURSEL, selected, 0);
    layout(GetDpiForWindow(dialog_));
    for (const auto id : pages) ShowWindow(control(id), SW_SHOW);
    refreshOptions();
    show(Page::Desktop);
    SetFocus(control(Desktop));
}

void Settings::layout(UINT dpi) {
    dpi_ = dpi ? dpi : 96;
    const auto replace = [](HFONT& font, HFONT next) {
        if (font) DeleteObject(font);
        font = next;
    };
    replace(heading_, ui_.create(px(29), FW_SEMIBOLD));
    replace(label_, ui_.create(px(15), FW_SEMIBOLD));
    replace(caption_, ui_.create(px(13)));
    std::array controls{Desktop, Appearance, Trash, Topmost, Hover, Reset, FontFamily, DarkText,
                        TrashList, Restore, Delete, EmptyTrash};
    const auto old = body_;
    body_ = ui_.create(px(14));
    for (const auto id : controls) {
        SendDlgItemMessageW(dialog_, id, WM_SETFONT, reinterpret_cast<WPARAM>(body_), TRUE);
    }
    if (old) DeleteObject(old);
    refreshPreview();

    const auto set = [&](int id, int x, int y, int w, int h) {
        MoveWindow(control(id), px(x), px(y), px(w), px(h), TRUE);
    };
    for (size_t i = 0; i < pages.size(); ++i) set(pages[i], 14, firstRow + 42 * static_cast<int>(i), 135, 37);
    set(Topmost, right - 64, firstRow + 18, 49, 32);
    set(Hover, right - 64, firstRow + rowStep + 18, 49, 32);
    set(Reset, right - 115, firstRow + 2 * rowStep + 18, 99, 32);
    set(FontFamily, right - 219, firstRow + 20, 203, 240);
    set(DarkText, right - 64, firstRow + rowStep + 18, 49, 32);
    SendDlgItemMessageW(dialog_, TrashList, LB_SETITEMHEIGHT, 0, px(42));
    set(TrashList, left + 10, 128, right - left - 20, 191);
    set(EmptyTrash, right - 108, 27, 108, 34);
    set(Restore, right - 214, 384, 95, 34);
    set(Delete, right - 109, 384, 109, 34);

    RECT frame = rect(0, 0, width, height);
    AdjustWindowRectExForDpi(&frame, GetWindowLongW(dialog_, GWL_STYLE), FALSE,
                             GetWindowLongW(dialog_, GWL_EXSTYLE), dpi_);
    SetWindowPos(dialog_, nullptr, 0, 0, frame.right - frame.left, frame.bottom - frame.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(dialog_, nullptr, FALSE);
}

void Settings::refreshPreview() {
    if (preview_) DeleteObject(preview_);
    preview_ = font_.create(px(18));
}

void Settings::show(Page page) {
    page_ = page;
    const auto visible = [&](const auto& controls, bool active) {
        for (const auto id : controls) ShowWindow(control(id), active ? SW_SHOW : SW_HIDE);
    };
    visible(desktopControls, page == Page::Desktop);
    visible(appearanceControls, page == Page::Appearance);
    visible(trashControls, page == Page::Trash);
    if (page == Page::Trash) refreshTrash();
    for (const auto id : pages) InvalidateRect(control(id), nullptr, FALSE);
    InvalidateRect(dialog_, nullptr, FALSE);
}

void Settings::refreshTrash() {
    const auto list = control(TrashList);
    const auto previous = static_cast<int>(SendMessageW(list, LB_GETCURSEL, 0, 0));
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    deleted_.clear();
    for (size_t i = state_.tasks.size(); i > 0; --i) {
        const auto& task = state_.tasks[i - 1];
        if (task.stage != Stage::Trash) continue;
        deleted_.push_back(i - 1);
        SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(task.text.c_str()));
    }
    if (!deleted_.empty()) SendMessageW(list, LB_SETCURSEL, std::clamp(previous, 0, static_cast<int>(deleted_.size()) - 1), 0);
    for (const auto id : {TrashList, Restore, Delete, EmptyTrash}) {
        ShowWindow(control(id), deleted_.empty() ? SW_HIDE : SW_SHOW);
    }
    InvalidateRect(dialog_, nullptr, FALSE);
}

void Settings::refreshOptions() {
    SetWindowTextW(control(Topmost), state_.topmost ? L"窗口置顶，已开启" : L"窗口置顶，已关闭");
    SetWindowTextW(control(Hover), state_.hover ? L"悬停显示，已开启" : L"悬停显示，已关闭");
    SetWindowTextW(control(DarkText), state_.darkText ? L"深色文字，已开启" : L"深色文字，已关闭");
    EnableWindow(control(Reset), !state_.locked);
    for (const auto id : {Topmost, Hover, Reset, DarkText}) InvalidateRect(control(id), nullptr, FALSE);
    InvalidateRect(dialog_, nullptr, FALSE);
}

void Settings::paint(HDC dc) {
    RECT client{};
    GetClientRect(dialog_, &client);
    solid(dc, client, canvas);
    solid(dc, {0, 0, px(rail), client.bottom}, sidebar);
    solid(dc, {px(rail) - 1, 0, px(rail), client.bottom}, border);
    text(dc, label_, L"案上", rect(26, 29, 119, 30), ink);
    text(dc, heading_, titles[static_cast<size_t>(page_)], rect(left, 19, 315, 46), ink);

    const auto card = [&](int y, const wchar_t* label, const wchar_t* description) {
        round(dc, rect(left, y, right - left, rowHeight), px(9), white, border);
        text(dc, label_, label, rect(left + 17, y + 11, 245, 23), ink);
        text(dc, caption_, description, rect(left + 17, y + 35, 348, 21), muted);
    };
    if (page_ == Page::Desktop) {
        card(firstRow, L"窗口置顶", L"让待办清单保持在其他窗口前面。");
        card(firstRow + rowStep, L"悬停显示", L"鼠标移到面板所在区域时显示。");
        card(firstRow + 2 * rowStep, L"窗口位置",
             state_.locked ? L"解锁后可把面板移回屏幕右上角。" : L"把面板移回屏幕右上角。");
    } else if (page_ == Page::Appearance) {
        card(firstRow, L"桌面字体", L"应用到清单和录入框。");
        card(firstRow + rowStep, L"深色文字", L"适合较亮的桌面壁纸。");
        text(dc, label_, L"桌面预览", rect(left, 257, 150, 25), ink);
        const auto background = state_.darkText ? RGB(226, 232, 241) : RGB(41, 61, 58);
        const auto foreground = state_.darkText ? RGB(35, 37, 34) : RGB(245, 241, 233);
        round(dc, rect(left, 292, right - left, 97), px(9), background, background);
        text(dc, preview_, L"案上", rect(left + 22, 303, 210, 28), foreground);
        const RECT square = rect(left + 23, 345, 13, 13);
        auto pen = CreatePen(PS_SOLID, px(1), foreground);
        const auto oldPen = SelectObject(dc, pen);
        const auto oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        Rectangle(dc, square.left, square.top, square.right, square.bottom);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
        text(dc, preview_, L"整理桌面文件", rect(left + 49, 337, 340, 29), foreground);
    } else {
        const auto subtitle = std::to_wstring(deleted_.size()) + L" 项 · 恢复后回到清单中的已完成状态";
        text(dc, caption_, subtitle, rect(left, 66, right - left, 27), muted);
        round(dc, rect(left, 110, right - left, 221), px(9), white, border);
        if (deleted_.empty()) {
            text(dc, label_, L"回收站为空", rect(left, 180, right - left, 60), muted, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        } else {
            const auto selected = SendDlgItemMessageW(dialog_, TrashList, LB_GETCURSEL, 0, 0);
            if (selected >= 0 && static_cast<size_t>(selected) < deleted_.size()) {
                const auto& task = state_.tasks[deleted_[selected]];
                SIZE extents{};
                const auto old = SelectObject(dc, body_);
                GetTextExtentPoint32W(dc, task.text.c_str(), static_cast<int>(task.text.size()), &extents);
                SelectObject(dc, old);
                if (extents.cx > px(right - left - 52)) {
                    text(dc, caption_, task.text, rect(left, 340, right - left, 38), muted, DT_WORDBREAK | DT_END_ELLIPSIS);
                }
            }
        }
    }
}

void Settings::drawItem(const DRAWITEMSTRUCT& item) {
    const auto dc = item.hDC;
    const auto area = item.rcItem;
    const auto id = item.CtlID;
    if (id == TrashList) {
        if (item.itemID == static_cast<UINT>(-1) || item.itemID >= deleted_.size()) return;
        solid(dc, area, white);
        RECT inner{area.left + px(2), area.top + px(3), area.right - px(2), area.bottom - px(3)};
        const auto fill = item.itemState & ODS_SELECTED ? selection : white;
        round(dc, inner, px(5), fill, fill);
        inner.left += px(11);
        inner.right -= px(11);
        text(dc, body_, state_.tasks[deleted_[item.itemID]].text, inner, ink,
             DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        if (item.itemState & ODS_FOCUS) DrawFocusRect(dc, &inner);
        return;
    }

    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool active = hovered_ == item.hwndItem || pressed;
    if (id >= Desktop && id <= Trash) {
        const bool current = static_cast<UINT>(Desktop) + static_cast<UINT>(page_) == id;
        const auto fill = current ? selection : active ? hover : sidebar;
        solid(dc, area, sidebar);
        round(dc, area, px(7), fill, fill);
        if (current) {
            const RECT mark{area.left + px(1), area.top + px(11), area.left + px(4), area.bottom - px(11)};
            solid(dc, mark, accent);
        }
        RECT label = area;
        label.left += px(14);
        text(dc, current ? label_ : body_, titles[id - Desktop], label, current ? accent : ink);
    } else if (id == Topmost || id == Hover || id == DarkText) {
        const bool enabled = id == Topmost ? state_.topmost : id == Hover ? state_.hover : state_.darkText;
        solid(dc, area, white);
        RECT track{area.left + px(2), area.top + px(6), area.right - px(2), area.bottom - px(6)};
        const auto fill = enabled ? accent : active ? RGB(218, 227, 242) : RGB(233, 237, 244);
        round(dc, track, px(10), fill, enabled ? fill : RGB(128, 141, 165));
        const int center = enabled ? track.right - px(11) : track.left + px(11);
        const auto knob = enabled ? white : RGB(104, 119, 145);
        const auto circle = RECT{center - px(6), area.top + px(10), center + px(6), area.bottom - px(10)};
        round(dc, circle, px(5), knob, knob);
    } else {
        wchar_t label[64]{};
        GetWindowTextW(item.hwndItem, label, static_cast<int>(std::size(label)));
        solid(dc, area, id == Reset ? white : canvas);
        const auto fill = disabled ? canvas : active ? hover : white;
        round(dc, area, px(6), fill, border);
        const auto color = disabled ? muted : id == Delete || id == EmptyTrash ? danger : accent;
        text(dc, body_, label, area, color, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
    if (item.itemState & ODS_FOCUS) {
        RECT focus = area;
        InflateRect(&focus, -px(5), -px(3));
        DrawFocusRect(dc, &focus);
    }
}

bool Settings::command(int id, int code) {
    if (id >= Desktop && id <= Trash) {
        show(static_cast<Page>(id - Desktop));
        return true;
    }
    Setting setting;
    size_t index = 0;
    std::wstring family;
    switch (id) {
    case IDCANCEL:
        EndDialog(dialog_, IDCANCEL);
        return true;
    case Topmost: setting = Setting::Topmost; break;
    case Hover: setting = Setting::Hover; break;
    case DarkText: setting = Setting::DarkText; break;
    case Reset: setting = Setting::ResetPosition; break;
    case FontFamily: {
        if (code != CBN_SELCHANGE) return true;
        const auto selection = SendDlgItemMessageW(dialog_, FontFamily, CB_GETCURSEL, 0, 0);
        wchar_t name[LF_FACESIZE]{};
        if (selection == CB_ERR ||
            SendDlgItemMessageW(dialog_, FontFamily, CB_GETLBTEXT, selection, reinterpret_cast<LPARAM>(name)) == CB_ERR) return true;
        family = name;
        setting = Setting::FontFamily;
        break;
    }
    case TrashList:
        InvalidateRect(dialog_, nullptr, FALSE);
        return true;
    case Restore:
    case Delete: {
        const auto selection = SendDlgItemMessageW(dialog_, TrashList, LB_GETCURSEL, 0, 0);
        if (selection < 0 || static_cast<size_t>(selection) >= deleted_.size()) return true;
        index = deleted_[selection];
        if (id == Delete && MessageBoxW(dialog_, L"永久删除选中的事项？", L"案上回收站",
                                      MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return true;
        setting = id == Restore ? Setting::Restore : Setting::Delete;
        break;
    }
    case EmptyTrash:
        if (deleted_.empty() || MessageBoxW(dialog_, L"永久删除回收站里的所有事项？", L"案上回收站",
                                           MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return true;
        setting = Setting::EmptyTrash;
        break;
    default:
        return false;
    }

    if (update_(setting, index, family)) {
        if (page_ == Page::Trash) refreshTrash();
        if (setting == Setting::FontFamily) refreshPreview();
        refreshOptions();
    } else if (setting == Setting::FontFamily) {
        const auto current = SendDlgItemMessageW(dialog_, FontFamily, CB_FINDSTRINGEXACT, -1,
                                                 reinterpret_cast<LPARAM>(font_.family().c_str()));
        SendDlgItemMessageW(dialog_, FontFamily, CB_SETCURSEL, current, 0);
    }
    return true;
}

LRESULT CALLBACK Settings::hoverProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                          UINT_PTR, DWORD_PTR data) {
    auto& settings = *reinterpret_cast<Settings*>(data);
    if (message == WM_MOUSEMOVE && settings.hovered_ != window) {
        settings.hovered_ = window;
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
        TrackMouseEvent(&track);
        InvalidateRect(window, nullptr, FALSE);
    } else if (message == WM_MOUSELEAVE && settings.hovered_ == window) {
        settings.hovered_ = nullptr;
        InvalidateRect(window, nullptr, FALSE);
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

INT_PTR CALLBACK Settings::procedure(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        auto* settings = reinterpret_cast<Settings*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        settings->dialog_ = dialog;
        settings->initialize();
        return FALSE;
    }
    auto* settings = reinterpret_cast<Settings*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!settings) return FALSE;
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        settings->paint(BeginPaint(dialog, &paint));
        EndPaint(dialog, &paint);
        return TRUE;
    }
    case WM_DRAWITEM:
        settings->drawItem(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_CTLCOLORLISTBOX:
        return reinterpret_cast<INT_PTR>(settings->listBackground_);
    case WM_COMMAND:
        return settings->command(LOWORD(wParam), HIWORD(wParam));
    case WM_CLOSE:
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    case WM_DPICHANGED: {
        const auto& suggested = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(dialog, nullptr, suggested.left, suggested.top, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        settings->layout(HIWORD(wParam));
        return TRUE;
    }
    case WM_DESTROY:
        for (const auto font : {settings->heading_, settings->label_, settings->body_, settings->caption_, settings->preview_}) {
            if (font) DeleteObject(font);
        }
        if (settings->listBackground_) DeleteObject(settings->listBackground_);
        return TRUE;
    default:
        return FALSE;
    }
}
}

void showSettings(HINSTANCE instance, HWND owner, const State& state, const Font& font, UpdateSetting update) {
    Settings settings(state, font, std::move(update));
    DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_SETTINGS), owner, Settings::procedure,
                    reinterpret_cast<LPARAM>(&settings));
}
