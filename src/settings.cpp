#include "settings.h"
#include "resource.h"

#include <commctrl.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cwctype>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>

namespace {
constexpr int width = 680, height = 612, inset = 24;
constexpr COLORREF canvas = RGB(246, 248, 250), canvasBottom = RGB(238, 241, 245);
constexpr COLORREF paper = RGB(255, 255, 255);
constexpr COLORREF border = RGB(222, 227, 231), ink = RGB(28, 37, 44), muted = RGB(87, 100, 110);
constexpr COLORREF accent = RGB(28, 89, 118), selected = RGB(222, 236, 244);
constexpr COLORREF hover = RGB(233, 239, 244), danger = RGB(169, 41, 52), redTint = RGB(251, 233, 235);

enum class Page { Tasks, Trash, Settings };
enum Control : int {
    Close = 2100, NavTasks, NavTrash, NavSettings, Topmost, Hover, DarkText, ShowDue, Reset, FontFamily,
    Width, Rows, FontSize, TitleFontSize, EntryFontSize, TaskList, EmptyTrash, NewTask, DueDate, AddTask
};
constexpr std::array pages{NavTasks, NavTrash, NavSettings};
constexpr std::array<const wchar_t*, 3> titles{L"待办", L"回收站", L"设置"};
constexpr std::array options{Topmost, Hover, DarkText, ShowDue, Reset, FontFamily, Width, Rows, FontSize,
                             TitleFontSize, EntryFontSize};

void solid(HDC dc, RECT rect, COLORREF color) {
    auto brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

class PaintBuffer {
public:
    PaintBuffer() = default;
    PaintBuffer(const PaintBuffer&) = delete;
    PaintBuffer& operator=(const PaintBuffer&) = delete;
    ~PaintBuffer() {
        if (bitmap_) {
            SelectObject(dc_, original_);
            DeleteObject(bitmap_);
        }
        if (dc_) DeleteDC(dc_);
    }

    template<class Draw>
    void paint(HDC target, const RECT& dirty, Draw draw) {
        if (!target || IsRectEmpty(&dirty)) return;
        if (!ensureSize(target, dirty.right, dirty.bottom)) {
            draw(target);
            return;
        }
        const int saved = SaveDC(dc_);
        if (!saved) {
            draw(target);
            return;
        }
        IntersectClipRect(dc_, dirty.left, dirty.top, dirty.right, dirty.bottom);
        draw(dc_);
        RestoreDC(dc_, saved);
        if (!BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top,
                    dc_, dirty.left, dirty.top, SRCCOPY))
            draw(target);
    }

private:
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ original_ = nullptr;
    int width_ = 0, height_ = 0;

    bool ensureSize(HDC target, int width, int height) {
        if (width <= width_ && height <= height_) return true;
        if (!dc_) dc_ = CreateCompatibleDC(target);
        if (!dc_) return false;
        width = std::max(width, width_);
        height = std::max(height, height_);
        const auto bitmap = CreateCompatibleBitmap(target, width, height);
        if (!bitmap) return false;
        const auto previous = SelectObject(dc_, bitmap);
        if (!previous) {
            DeleteObject(bitmap);
            return false;
        }
        if (bitmap_) DeleteObject(bitmap_);
        else original_ = previous;
        bitmap_ = bitmap;
        width_ = width;
        height_ = height;
        return true;
    }
};

namespace aa {
Gdiplus::Color color(COLORREF value) {
    return Gdiplus::Color(255, GetRValue(value), GetGValue(value), GetBValue(value));
}

// GDI batches its output; flush it so GDI+ blends against the pixels already painted.
void prepare(Gdiplus::Graphics& graphics, HDC dc) {
    GdiFlush();
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
    RECT clip{};
    if (GetClipBox(dc, &clip) != ERROR && clip.right > clip.left && clip.bottom > clip.top)
        graphics.SetClip(Gdiplus::RectF(static_cast<float>(clip.left), static_cast<float>(clip.top),
                                        static_cast<float>(clip.right - clip.left),
                                        static_cast<float>(clip.bottom - clip.top)),
                         Gdiplus::CombineModeReplace);
}

void roundedPath(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& box, float radius) {
    const float r = std::min({radius, box.Width / 2.0f, box.Height / 2.0f});
    if (r <= 0.0f) {
        path.AddRectangle(box);
        return;
    }
    const float diameter = r * 2.0f;
    path.AddArc(box.X, box.Y, diameter, diameter, 180.0f, 90.0f);
    path.AddArc(box.GetRight() - diameter, box.Y, diameter, diameter, 270.0f, 90.0f);
    path.AddArc(box.GetRight() - diameter, box.GetBottom() - diameter, diameter, diameter, 0.0f, 90.0f);
    path.AddArc(box.X, box.GetBottom() - diameter, diameter, diameter, 90.0f, 90.0f);
    path.CloseFigure();
}

Gdiplus::RectF pixelBox(const RECT& rect) {
    return {static_cast<float>(rect.left), static_cast<float>(rect.top),
            static_cast<float>(rect.right - rect.left), static_cast<float>(rect.bottom - rect.top)};
}

// Keep hairlines one design pixel wide on high-DPI screens.
float thickness(HDC dc) {
    UINT dpi = 0;
    if (const HWND window = WindowFromDC(dc)) dpi = GetDpiForWindow(window);
    if (!dpi) {
        const int caps = GetDeviceCaps(dc, LOGPIXELSY);
        dpi = caps > 0 ? static_cast<UINT>(caps) : 96;
    }
    return static_cast<float>(std::max(1, MulDiv(1, static_cast<int>(dpi), 96)));
}
}

void round(HDC dc, RECT rect, int radius, COLORREF fill, COLORREF outline) {
    if (rect.right <= rect.left || rect.bottom <= rect.top) return;
    Gdiplus::Graphics graphics(dc);
    aa::prepare(graphics, dc);
    const auto box = aa::pixelBox(rect);
    Gdiplus::GraphicsPath path;
    aa::roundedPath(path, box, static_cast<float>(radius));
    Gdiplus::SolidBrush brush(aa::color(fill));
    if (outline == fill) {
        graphics.FillPath(&brush, &path);
        return;
    }
    // Border first, then the fill inset by one design pixel, so the outline stays crisp and inside the shape.
    Gdiplus::SolidBrush edge(aa::color(outline));
    graphics.FillPath(&edge, &path);
    const float stroke = aa::thickness(dc);
    Gdiplus::RectF inner(box.X + stroke, box.Y + stroke, box.Width - 2.0f * stroke, box.Height - 2.0f * stroke);
    if (inner.Width <= 0.0f || inner.Height <= 0.0f) return;
    Gdiplus::GraphicsPath inside;
    aa::roundedPath(inside, inner, std::max(0.0f, static_cast<float>(radius) - stroke));
    graphics.FillPath(&brush, &inside);
}

void outline(HDC dc, RECT rect, int radius, COLORREF color) {
    if (rect.right <= rect.left || rect.bottom <= rect.top) return;
    Gdiplus::Graphics graphics(dc);
    aa::prepare(graphics, dc);
    Gdiplus::GraphicsPath path;
    aa::roundedPath(path, aa::pixelBox(rect), static_cast<float>(radius));
    Gdiplus::Pen pen(aa::color(color), 2.0f * aa::thickness(dc));
    pen.SetAlignment(Gdiplus::PenAlignmentInset);
    graphics.DrawPath(&pen, &path);
}

void gradient(HDC dc, RECT rect, COLORREF top, COLORREF bottom) {
    if (rect.right <= rect.left || rect.bottom <= rect.top) return;
    Gdiplus::Graphics graphics(dc);
    aa::prepare(graphics, dc);
    const auto box = aa::pixelBox(rect);
    Gdiplus::LinearGradientBrush brush(box, aa::color(top), aa::color(bottom),
                                       Gdiplus::LinearGradientModeVertical);
    graphics.FillRectangle(&brush, box);
}

// A soft, translucent drop shadow. GDI+ composites it over the canvas, which is enough to
// suggest depth without turning the dialogs into layered windows.
void shade(HDC dc, RECT rect, int radius, int alpha) {
    if (rect.right <= rect.left || rect.bottom <= rect.top || alpha <= 0) return;
    Gdiplus::Graphics graphics(dc);
    aa::prepare(graphics, dc);
    Gdiplus::GraphicsPath path;
    aa::roundedPath(path, aa::pixelBox(rect), static_cast<float>(radius));
    Gdiplus::SolidBrush brush(Gdiplus::Color(static_cast<BYTE>(std::min(255, alpha)), 24, 32, 42));
    graphics.FillPath(&brush, &path);
}

void card(HDC dc, RECT box, int radius) {
    RECT shadow = box;
    OffsetRect(&shadow, 0, 2);
    shade(dc, shadow, radius, 16);
    round(dc, box, radius, paper, border);
}

// Windows 11 rounds borderless popups through DWM; older systems fall back to a clipped region.
void clipRound(HWND window, int radius) {
    RECT bounds{};
    GetWindowRect(window, &bounds);
    SetWindowRgn(window, CreateRoundRectRgn(0, 0, bounds.right - bounds.left + 1,
                                            bounds.bottom - bounds.top + 1, radius * 2, radius * 2),
                 TRUE);
}

void roundWindow(HWND window, int radius) {
    using Setter = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static const auto setter = []() -> Setter {
        const auto module = LoadLibraryW(L"dwmapi.dll");
        return module ? reinterpret_cast<Setter>(GetProcAddress(module, "DwmSetWindowAttribute")) : nullptr;
    }();
    const DWORD preference = 2;  // DWMWCP_ROUND
    if (setter && SUCCEEDED(setter(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */,
                                   &preference, sizeof(preference)))) return;
    clipRound(window, radius);
}

void text(HDC dc, HFONT font, std::wstring_view value, RECT rect, COLORREF color,
          UINT format = DT_SINGLELINE | DT_VCENTER) {
    const auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, value.data(), static_cast<int>(value.size()), &rect, format | DT_NOPREFIX);
    SelectObject(dc, old);
}

// Font enumeration walks the whole installed-font database and can take seconds on a cold system
// (or when a font provider is slow). It therefore runs on a worker thread once per process; the
// picker shows a loading state and polls for the result instead of freezing the UI.
struct FontCatalog {
    std::atomic<bool> ready{false};
    std::vector<std::wstring> families;
};

FontCatalog& fontCatalog() {
    static const auto catalog = [] {
        auto result = std::make_shared<FontCatalog>();
        try {
            std::thread([result] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                result->families = Font::enumerateFamilies();
                result->ready.store(true, std::memory_order_release);
            }).detach();
        } catch (const std::system_error&) {
            result->ready.store(true, std::memory_order_release);
        }
        return result;
    }();
    return *catalog;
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
    static constexpr int bodySize = 14;
    const Font& font_;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    HFONT heading_ = nullptr, label_ = nullptr, body_ = nullptr, caption_ = nullptr;
    HBRUSH paperBrush_ = CreateSolidBrush(paper);
    PaintBuffer canvasBuffer_, controlBuffer_;

    int px(int value) const { return MulDiv(value, dpi_, 96); }
    RECT rect(int x, int y, int w, int h) const { return {px(x), px(y), px(x + w), px(y + h)}; }
    HWND control(int id) const { return GetDlgItem(hwnd_, id); }
    void addControl(int id, const wchar_t* type, const wchar_t* label, DWORD style, DWORD extended = 0);
    void move(int id, int x, int y, int w, int h);
    void setFonts();
    void fit(int w, int h);
    bool updateScale(UINT dpi, HMONITOR monitor);
    void button(const DRAWITEMSTRUCT& item, COLORREF color, bool primary = false,
                COLORREF backdrop = canvas);
    void closeButton(const DRAWITEMSTRUCT& item);
    // Owner-drawn controls sit on the gradient canvas; sample it so their backgrounds stay seamless.
    COLORREF surface(const DRAWITEMSTRUCT& item, RECT area) const;
    virtual void initialize() = 0;
    virtual void layout() = 0;
    virtual void paint(HDC dc) = 0;
    virtual bool command(int id, int code) = 0;
    virtual void draw(const DRAWITEMSTRUCT& item) = 0;
    virtual int initialFocus() const = 0;
    virtual bool wheel(WPARAM, LPARAM) { return false; }
    virtual bool key(WPARAM) { return false; }
    virtual bool timer(WPARAM) { return false; }
    virtual bool mouse(UINT, WPARAM, LPARAM) { return false; }
    virtual bool draggable() const { return true; }
    virtual SIZE designSize() const { return {}; }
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
    heading_ = font_.create(px(24), FW_MEDIUM, false, CLEARTYPE_QUALITY);
    label_ = font_.create(px(13), FW_MEDIUM, false, CLEARTYPE_QUALITY);
    body_ = font_.create(px(bodySize), FW_NORMAL, false, CLEARTYPE_QUALITY);
    caption_ = font_.create(px(12), FW_NORMAL, false, CLEARTYPE_QUALITY);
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
    RECT current{};
    GetWindowRect(hwnd_, &current);
    const int wpx = frame.right - frame.left, hpx = frame.bottom - frame.top;
    int x = (current.left + current.right - wpx) / 2;
    int y = (current.top + current.bottom - hpx) / 2;
    MONITORINFO area{sizeof(area)};
    if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &area)) {
        const auto& work = area.rcWork;
        x = std::clamp(x, static_cast<int>(work.left), static_cast<int>(std::max(work.left, work.right - wpx)));
        y = std::clamp(y, static_cast<int>(work.top), static_cast<int>(std::max(work.top, work.bottom - hpx)));
    }
    SetWindowPos(hwnd_, nullptr, x, y, wpx, hpx, SWP_NOZORDER | SWP_NOACTIVATE);
}

bool Dialog::updateScale(UINT dpi, HMONITOR monitor) {
    const UINT previous = dpi_;
    dpi_ = dpi ? dpi : 96;
    const SIZE size = designSize();
    MONITORINFO info{sizeof(info)};
    if (size.cx > 0 && size.cy > 0 && GetMonitorInfoW(monitor, &info)) {
        const auto& work = info.rcWork;
        const LONG scale = std::min((work.right - work.left) * 96 / size.cx,
                                    (work.bottom - work.top) * 96 / size.cy);
        dpi_ = std::min(dpi_, static_cast<UINT>(std::max(1L, scale)));
    }
    return previous != dpi_;
}

COLORREF Dialog::surface(const DRAWITEMSTRUCT& item, RECT area) const {
    POINT origin{0, 0};
    ClientToScreen(item.hwndItem, &origin);
    ScreenToClient(hwnd_, &origin);
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int span = std::max(1, static_cast<int>(client.bottom));
    const float t = std::clamp((origin.y + (area.top + area.bottom) / 2.0f) / span, 0.0f, 1.0f);
    const auto blend = [t](int from, int to) {
        return static_cast<int>(std::lround(from + (to - from) * t));
    };
    return RGB(blend(GetRValue(canvas), GetRValue(canvasBottom)),
               blend(GetGValue(canvas), GetGValue(canvasBottom)),
               blend(GetBValue(canvas), GetBValue(canvasBottom)));
}

void Dialog::button(const DRAWITEMSTRUCT& item, COLORREF color, bool primary, COLORREF backdrop) {
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const auto base = backdrop == canvas ? surface(item, item.rcItem) : backdrop;
    solid(item.hDC, item.rcItem, base);
    const auto fill = disabled ? base : primary ? (pressed ? RGB(20, 72, 96) : accent) : pressed ? hover : paper;
    round(item.hDC, item.rcItem, px(9), fill, primary && !disabled ? fill : border);
    wchar_t label[64]{};
    GetWindowTextW(item.hwndItem, label, static_cast<int>(std::size(label)));
    text(item.hDC, body_, label, item.rcItem, disabled ? muted : primary ? paper : color,
         DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
        auto focus = item.rcItem;
        InflateRect(&focus, -px(3), -px(3));
        outline(item.hDC, focus, px(8), primary ? paper : accent);
    }
}

INT_PTR CALLBACK Dialog::procedure(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        auto* self = reinterpret_cast<Dialog*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        self->hwnd_ = dialog;
        self->updateScale(GetDpiForWindow(dialog), MonitorFromWindow(dialog, MONITOR_DEFAULTTONEAREST));
        self->initialize();
        self->setFonts();
        self->layout();
        roundWindow(dialog, self->px(16));
        if (const auto focus = self->control(self->initialFocus())) SetFocus(focus);
        else SetFocus(dialog);
        SendMessageW(dialog, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        return FALSE;
    }
    auto* self = reinterpret_cast<Dialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!self) return FALSE;
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(dialog, &paint);
        self->canvasBuffer_.paint(dc, paint.rcPaint, [self](HDC buffer) { self->paint(buffer); });
        EndPaint(dialog, &paint);
        return TRUE;
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        self->controlBuffer_.paint(item.hDC, item.rcItem, [self, &item](HDC buffer) {
            auto buffered = item;
            buffered.hDC = buffer;
            self->draw(buffered);
        });
        SetWindowLongPtrW(dialog, DWLP_MSGRESULT, TRUE);
        return TRUE;
    }
    case WM_MOUSEWHEEL:
        return self->wheel(wParam, lParam);
    case WM_KEYDOWN:
        return self->key(wParam);
    case WM_TIMER:
        return self->timer(wParam);
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (self->mouse(message, wParam, lParam)) return TRUE;
        return FALSE;
    case WM_ACTIVATE:
        self->mouse(message, wParam, lParam);
        return FALSE;
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(dialog, &point);
        const auto hit = self->draggable() && point.y >= 0 && point.y < self->px(64) ?
                         HTCAPTION : HTCLIENT;
        SetWindowLongPtrW(dialog, DWLP_MSGRESULT, hit);
        return TRUE;
    }
    case WM_NCLBUTTONDBLCLK:
        return TRUE;
    case WM_ERASEBKGND:
        SetWindowLongPtrW(dialog, DWLP_MSGRESULT, TRUE);
        return TRUE;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX:
        SetTextColor(reinterpret_cast<HDC>(wParam), ink);
        SetBkColor(reinterpret_cast<HDC>(wParam), paper);
        return reinterpret_cast<INT_PTR>(self->paperBrush_);
    case WM_COMMAND:
        if (LOWORD(wParam) == IDCANCEL || LOWORD(wParam) == Close) {
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
        return self->command(LOWORD(wParam), HIWORD(wParam));
    case WM_CLOSE:
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    case WM_DPICHANGED: {
        const auto& suggested = *reinterpret_cast<const RECT*>(lParam);
        self->updateScale(HIWORD(wParam), MonitorFromRect(&suggested, MONITOR_DEFAULTTONEAREST));
        SetWindowPos(dialog, nullptr, suggested.left, suggested.top, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        self->setFonts();
        self->layout();
        roundWindow(dialog, self->px(16));
        return TRUE;
    }
    case WM_EXITSIZEMOVE:
    case WM_DISPLAYCHANGE:
        if (self->updateScale(GetDpiForWindow(dialog), MonitorFromWindow(dialog, MONITOR_DEFAULTTONEAREST))) {
            self->setFonts();
            self->layout();
            roundWindow(dialog, self->px(16));
        }
        return FALSE;
    default:
        return FALSE;
    }
}

struct NumberOption {
    int control;
    Setting setting;
    int minimum, maximum;
    bool percent;
};
constexpr std::array numbers{
    NumberOption{Width, Setting::Width, 50, 240, true},
    NumberOption{TitleFontSize, Setting::TitleFontSize, 50, 200, true},
    NumberOption{EntryFontSize, Setting::EntryFontSize, 50, 200, true},
    NumberOption{FontSize, Setting::FontSize, 50, 200, true},
    NumberOption{Rows, Setting::Rows, 1, 40, false}
};

std::wstring numberLabel(const NumberOption& option, int value) {
    return option.percent ? std::to_wstring(value) + L"%" : std::to_wstring(value) + L" 条";
}

constexpr UINT wrap = DT_WORDBREAK | DT_EDITCONTROL;

enum class Glyph { Trash, Restore, Done, Pending, Chevron, ChevronLeft, ChevronRight, Close, Calendar };

void glyph(HDC dc, RECT bounds, Glyph icon, COLORREF color) {
    const int size = std::min(bounds.right - bounds.left, bounds.bottom - bounds.top);
    if (size <= 2) return;
    Gdiplus::Graphics graphics(dc);
    aa::prepare(graphics, dc);
    graphics.TranslateTransform((bounds.left + bounds.right - size) / 2.0f,
                                (bounds.top + bounds.bottom - size) / 2.0f);
    graphics.ScaleTransform(static_cast<float>(size) / 20.0f, static_cast<float>(size) / 20.0f);
    Gdiplus::Pen pen(aa::color(color), 1.9f);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const auto line = [&](float x1, float y1, float x2, float y2) {
        graphics.DrawLine(&pen, x1, y1, x2, y2);
    };
    if (icon == Glyph::Trash) {
        line(3, 5, 17, 5); line(8, 3, 12, 3);
        line(5, 7, 6, 17); line(6, 17, 14, 17); line(14, 17, 15, 7);
        line(8, 8, 9, 15); line(12, 8, 11, 15);
    } else if (icon == Glyph::Restore) {
        line(9, 4, 4, 9); line(4, 9, 9, 9); line(4, 9, 4, 5);
        line(7, 9, 14, 9); line(14, 9, 16, 11); line(16, 11, 16, 14);
        line(16, 14, 14, 16); line(14, 16, 8, 16);
    } else if (icon == Glyph::Chevron) {
        line(5, 8, 10, 13); line(10, 13, 15, 8);
    } else if (icon == Glyph::ChevronLeft) {
        line(12, 6, 7, 10); line(7, 10, 12, 14);
    } else if (icon == Glyph::ChevronRight) {
        line(8, 6, 13, 10); line(13, 10, 8, 14);
    } else if (icon == Glyph::Calendar) {
        line(4, 7, 4, 16); line(16, 7, 16, 16); line(4, 16, 16, 16);
        line(4, 10, 16, 10); line(7, 3, 7, 6); line(13, 3, 13, 6);
    } else if (icon == Glyph::Close) {
        line(6, 6, 14, 14); line(14, 6, 6, 14);
    } else {
        Gdiplus::GraphicsPath box;
        aa::roundedPath(box, Gdiplus::RectF(4.0f, 4.0f, 12.0f, 12.0f), 3.5f);
        graphics.DrawPath(&pen, &box);
        if (icon == Glyph::Done) { line(6.5f, 10, 9, 12.5f); line(9, 12.5f, 14, 7); }
    }
}

void Dialog::closeButton(const DRAWITEMSTRUCT& item) {
    solid(item.hDC, item.rcItem, surface(item, item.rcItem));
    const bool hot = (item.itemState & (ODS_SELECTED | ODS_HOTLIGHT)) != 0;
    if (hot) round(item.hDC, item.rcItem, px(8), hover, hover);
    auto mark = item.rcItem;
    InflateRect(&mark, -px(9), -px(9));
    glyph(item.hDC, mark, Glyph::Close, hot ? ink : muted);
}

// The font list is painted entirely by us. A native combo box slides its dropdown open and
// clips it to a region mid-animation, which is what made the picker look wrong; a plain
// dialog has no animation and lets the selection pill match the rest of the interface.
class FontPicker final : public Dialog {
public:
    FontPicker(const Font& font, const std::wstring& current, RECT anchor)
        : Dialog(font), anchor_(anchor), catalog_(fontCatalog()), current_(current) {}

    const std::wstring& picked() const { return picked_; }

private:
    static constexpr int designWidth = 264, rowHeight = 30, padding = 8, maxRows = 10;

    RECT anchor_;
    const FontCatalog& catalog_;
    std::vector<std::wstring> families_;
    std::wstring current_, picked_;
    int cursor_ = 0, currentIndex_ = -1, hover_ = -1, scroll_ = 0, tick_ = 0, wheel_ = 0;
    int dragOffset_ = 0;
    bool dragging_ = false;
    bool loading_ = false, closing_ = false;

    bool draggable() const override { return false; }
    int initialFocus() const override { return 0; }
    SIZE designSize() const override { return {designWidth, padding * 2 + maxRows * rowHeight}; }

    // Take the worker's result if it is ready. Never touches the UI from the worker thread.
    bool adopt() {
        if (!catalog_.ready.load(std::memory_order_acquire)) return false;
        families_ = catalog_.families;
        const auto found = std::find_if(families_.begin(), families_.end(), [&](const auto& family) {
            return _wcsicmp(family.c_str(), current_.c_str()) == 0;
        });
        if (found != families_.end()) {
            cursor_ = static_cast<int>(found - families_.begin());
            currentIndex_ = cursor_;
        }
        loading_ = false;
        return true;
    }

    void initialize() override {
        loading_ = !adopt() && SetTimer(hwnd_, 1, 50, nullptr) != 0;
    }

    bool timer(WPARAM id) override {
        if (id != 1 || !loading_) return true;
        if (adopt()) {
            KillTimer(hwnd_, 1);
            layout();  // The list height depends on the family count.
        } else {
            ++tick_;
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }

    bool command(int id, int) override {
        // Enter can be translated into IDOK by the dialog manager before WM_KEYDOWN arrives.
        if (id == IDOK && count() > 0) {
            picked_ = families_[cursor_];
            dismiss(IDOK);
        }
        return true;
    }
    void draw(const DRAWITEMSTRUCT&) override {}

    int count() const { return static_cast<int>(families_.size()); }
    int rows() const { return count() > 0 ? std::min(count(), maxRows) : (loading_ ? 4 : 1); }
    int designHeight() const { return padding * 2 + rows() * rowHeight; }
    int maxScroll() const { return std::max(0, count() - maxRows); }
    bool scrollable() const { return count() > maxRows; }

    RECT trackRect() const {
        const int x = px(designWidth) - px(8);
        const int top = px(padding) + px(4);
        const int bottom = px(padding) + px(rowHeight) * rows() - px(4);
        return {x, top, x + px(3), bottom};
    }

    RECT thumbRect(const RECT& track) const {
        const int height = track.bottom - track.top;
        const int thumb = std::max(px(24), MulDiv(height, rows(), count()));
        const int top = track.top + MulDiv(height - thumb, scroll_, maxScroll());
        return {track.left - px(1), top, track.right + px(1), top + thumb};
    }

    void scrollTo(int position) {
        const int next = std::clamp(position, 0, maxScroll());
        if (next == scroll_) return;
        scroll_ = next;
        hover_ = -1;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    RECT rowRect(int index) const {
        const int top = px(padding) + (index - scroll_) * px(rowHeight);
        const int right = px(designWidth) - px(scrollable() ? 14 : padding);
        return {px(padding), top, right, top + px(rowHeight)};
    }

    void setHover(int index) {
        if (index == hover_) return;
        for (const int row : {hover_, index}) {
            if (row < 0) continue;
            const auto dirty = rowRect(row);
            InvalidateRect(hwnd_, &dirty, FALSE);
        }
        hover_ = index;
    }

    int indexAt(POINT point) const {
        const RECT first = rowRect(scroll_);
        if (point.x < first.left || point.x >= first.right || point.y < first.top) return -1;
        const int row = (point.y - px(padding)) / std::max(1, px(rowHeight));
        if (row >= rows()) return -1;
        const int index = scroll_ + row;
        return index < count() ? index : -1;
    }

    void ensureVisible() {
        if (cursor_ < scroll_) scroll_ = cursor_;
        if (cursor_ >= scroll_ + maxRows) scroll_ = cursor_ - maxRows + 1;
        scroll_ = std::clamp(scroll_, 0, maxScroll());
    }

    void moveCursor(int index) {
        if (count() <= 0) return;
        cursor_ = std::clamp(index, 0, count() - 1);
        ensureVisible();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void dismiss(int result) {
        closing_ = true;
        EndDialog(hwnd_, result);
    }

    void layout() override {
        const int w = px(designWidth), h = px(designHeight());
        int x = anchor_.left, y = anchor_.bottom + px(4);
        MONITORINFO info{sizeof(info)};
        if (GetMonitorInfoW(MonitorFromRect(&anchor_, MONITOR_DEFAULTTONEAREST), &info)) {
            const auto& work = info.rcWork;
            if (y + h > work.bottom) y = anchor_.top - h - px(4);
            x = std::clamp<int>(x, work.left, static_cast<int>(std::max(work.left, work.right - w)));
            y = std::clamp<int>(y, work.top, static_cast<int>(std::max(work.top, work.bottom - h)));
        }
        if (maxScroll() > 0) scroll_ = std::clamp(cursor_ - maxRows / 2, 0, maxScroll());
        SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
        roundWindow(hwnd_, px(12));
    }

    void paint(HDC dc) override {
        RECT client{};
        GetClientRect(hwnd_, &client);
        solid(dc, client, paper);
        const int last = std::min(count(), scroll_ + rows());
        for (int i = scroll_; i < last; ++i) {
            RECT row = rowRect(i);
            if (!RectVisible(dc, &row)) continue;
            RECT pill = row;
            InflateRect(&pill, -px(2), -px(2));
            if (i == cursor_) round(dc, pill, px(7), selected, selected);
            else if (i == hover_) round(dc, pill, px(7), RGB(242, 246, 249), RGB(242, 246, 249));
            RECT label = row;
            label.left += px(10);
            label.right -= px(8);
            text(dc, body_, families_[i], label, i == currentIndex_ ? accent : ink,
                 DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        }
        if (count() <= 0) {
            if (loading_) {
                // Animated ellipsis so a slow font provider never looks like a freeze.
                const std::wstring dots(static_cast<size_t>(tick_ % 4), L'.');
                text(dc, body_, L"正在读取字体" + dots, client, muted,
                     DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            } else {
                text(dc, body_, L"没有可用字体", client, muted,
                     DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            }
        }

        if (scrollable()) {
            const RECT track = trackRect();
            round(dc, track, px(2), RGB(233, 237, 240), RGB(233, 237, 240));
            const auto shade = dragging_ ? RGB(150, 163, 172) : RGB(193, 203, 211);
            round(dc, thumbRect(track), px(3), shade, shade);
        }
    }

    bool wheel(WPARAM wParam, LPARAM) override {
        wheel_ += GET_WHEEL_DELTA_WPARAM(wParam);
        scrollTo(scroll_ - 3 * (wheel_ / WHEEL_DELTA));
        wheel_ %= WHEEL_DELTA;
        return true;
    }

    bool key(WPARAM wParam) override {
        switch (wParam) {
        case VK_UP: moveCursor(cursor_ - 1); return true;
        case VK_DOWN: moveCursor(cursor_ + 1); return true;
        case VK_PRIOR: moveCursor(cursor_ - maxRows); return true;
        case VK_NEXT: moveCursor(cursor_ + maxRows); return true;
        case VK_HOME: moveCursor(0); return true;
        case VK_END: moveCursor(count() - 1); return true;
        case VK_RETURN:
            if (count() > 0) {
                picked_ = families_[cursor_];
                dismiss(IDOK);
            }
            return true;
        case VK_ESCAPE:
            dismiss(IDCANCEL);
            return true;
        default:
            return false;
        }
    }

    bool mouse(UINT message, WPARAM wParam, LPARAM lParam) override {
        if (message == WM_ACTIVATE) {
            if (LOWORD(wParam) == WA_INACTIVE && !closing_) dismiss(IDCANCEL);
            return true;
        }
        if (message == WM_CAPTURECHANGED) {
            dragging_ = false;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        }
        if (message == WM_LBUTTONUP && dragging_) {
            ReleaseCapture();
            return true;
        }
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (message == WM_MOUSEMOVE) {
            if (dragging_) {
                const RECT track = trackRect(), thumb = thumbRect(track);
                const int travel = (track.bottom - track.top) - (thumb.bottom - thumb.top);
                if (travel > 0) scrollTo(MulDiv(point.y - dragOffset_ - track.top, maxScroll(), travel));
                return true;
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&track);
            setHover(indexAt(point));
            return true;
        }
        if (message == WM_MOUSELEAVE) {
            setHover(-1);
            return true;
        }
        if (message != WM_LBUTTONDOWN) return true;
        if (scrollable() && point.x >= px(designWidth) - px(14)) {
            const RECT track = trackRect(), thumb = thumbRect(track);
            if (point.y >= thumb.top && point.y < thumb.bottom) {
                dragging_ = true;
                dragOffset_ = point.y - thumb.top;
                SetCapture(hwnd_);
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else {
                scrollTo(scroll_ + (point.y < thumb.top ? -rows() : rows()));
            }
            return true;
        }
        const int index = indexAt(point);
        if (index >= 0) {
            cursor_ = index;
            picked_ = families_[index];
            dismiss(IDOK);
        }
        return true;
    }
};

class Settings final : public Dialog {
public:
    Settings(const State& state, const Font& font, UpdateSetting update, InsertTask insert, bool openSettingsPage)
        : Dialog(font), state_(state), update_(std::move(update)), insert_(std::move(insert)),
          page_(openSettingsPage ? Page::Settings : Page::Tasks) {}
    ~Settings() override { if (finished_) DeleteObject(finished_); }

private:
    struct Row { size_t index; int top; int height; };
    struct Hit {
        size_t row;
        Setting action;
        bool operator==(const Hit& other) const { return row == other.row && action == other.action; }
    };
    const State& state_;
    UpdateSetting update_;
    InsertTask insert_;
    Page page_ = Page::Tasks;
    std::vector<Row> rows_;
    std::array<std::unordered_map<std::int64_t, int>, 2> heights_;
    HFONT finished_ = nullptr;
    int scroll_ = 0, total_ = 0, listWidth_ = 0, wheel_ = 0;
    size_t pending_ = 0;
    std::optional<Hit> hoverRow_, pressedRow_;
    bool thumbHot_ = false, thumbDrag_ = false;
    int dragOffset_ = 0;
    HWND tip_ = nullptr;
    PaintBuffer listBuffer_;

    int initialFocus() const override { return page_ == Page::Settings ? NavSettings : NavTasks; }
    SIZE designSize() const override { return {width, height}; }
    void initialize() override;
    void layout() override;
    void paint(HDC dc) override;
    void draw(const DRAWITEMSTRUCT& item) override;
    bool command(int id, int code) override;
    bool wheel(WPARAM wParam, LPARAM lParam) override;
    void show(Page page);
    void refreshOptions();
    void refreshList(bool reset = false);
    void scrollTo(int position);
    void scrollWheel(int delta);
    void paintList(HDC dc, const RECT& clip);
    void rowAction(Hit hit);
    int contentRight(bool trash) const;
    int maxScroll(const RECT& client) const;
    RECT trackRect(const RECT& client) const;
    RECT thumbRect(const RECT& client) const;
    RECT hitRect(const Row& row, Setting action) const;
    RECT iconArea(const Row& row, Setting action) const;
    std::optional<Hit> hitAt(POINT at) const;
    void changeHover(std::optional<Hit> hit);
    void dragScroll(int y);
    int numberValue(Setting setting) const;
    const NumberOption* numberFor(int control) const;
    void drawSlider(const DRAWITEMSTRUCT& item);
    void slideTo(HWND window, int x);
    void stepSlider(HWND window, int direction);
    static LRESULT CALLBACK listProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data);
    static LRESULT CALLBACK sliderProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data);
};

void Settings::initialize() {
    for (size_t i = 0; i < pages.size(); ++i)
        addControl(pages[i], L"BUTTON", titles[i], BS_OWNERDRAW | WS_VISIBLE);
    addControl(Close, L"BUTTON", L"", BS_OWNERDRAW | WS_VISIBLE);
    addControl(EmptyTrash, L"BUTTON", L"清空回收站", BS_OWNERDRAW);
    addControl(NewTask, L"BUTTON", L"新建待办", BS_OWNERDRAW);
    addControl(TaskList, L"STATIC", L"", WS_VISIBLE | SS_NOTIFY);
    SetWindowSubclass(control(TaskList), listProc, 1, reinterpret_cast<DWORD_PTR>(this));
    for (const auto id : {Topmost, Hover, DarkText, ShowDue, Reset})
        addControl(id, L"BUTTON", L"", BS_OWNERDRAW);
    SetWindowTextW(control(Reset), L"重置位置");
    addControl(FontFamily, L"BUTTON", L"", BS_OWNERDRAW);
    for (const auto& number : numbers) {
        addControl(number.control, L"BUTTON", L"", BS_OWNERDRAW);
        SetWindowSubclass(control(number.control), sliderProc, 1, reinterpret_cast<DWORD_PTR>(this));
    }

    const HWND list = control(TaskList);
    tip_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP,
                          CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                          hwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
    TOOLINFOW tip{sizeof(tip)};
    tip.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tip.hwnd = hwnd_;
    tip.uId = reinterpret_cast<UINT_PTR>(list);
    tip.lpszText = const_cast<LPWSTR>(L"");
    SendMessageW(tip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tip));
    fontCatalog();  // Warm the font list in the background so the picker usually opens instantly.
}

int Settings::numberValue(Setting setting) const {
    switch (setting) {
    case Setting::Width: return state_.widthPercent;
    case Setting::Rows: return state_.rows;
    case Setting::TitleFontSize: return state_.titlePercent;
    case Setting::EntryFontSize: return state_.entryPercent;
    case Setting::FontSize: return state_.fontPercent;
    default: return 0;
    }
}

const NumberOption* Settings::numberFor(int control) const {
    const auto found = std::find_if(numbers.begin(), numbers.end(), [control](const NumberOption& entry) {
        return entry.control == control;
    });
    return found == numbers.end() ? nullptr : &*found;
}

void Settings::drawSlider(const DRAWITEMSTRUCT& item) {
    const auto* number = numberFor(item.CtlID);
    if (!number) return;
    auto box = item.rcItem;
    solid(item.hDC, box, paper);
    const int value = numberValue(number->setting);
    const int knob = px(9), trackHeight = px(6);
    const int valueWidth = px(56);
    const int left = box.left + knob, right = box.right - valueWidth - knob;
    if (right <= left) return;
    const int middle = (box.top + box.bottom) / 2;
    const int half = trackHeight / 2;
    const auto carried = static_cast<float>(value - number->minimum) /
                        static_cast<float>(number->maximum - number->minimum);
    const int reached = left + static_cast<int>(std::lround(carried * (right - left)));
    const RECT rail{left, middle - half, right, middle + (trackHeight - half)};
    round(item.hDC, rail, half, RGB(231, 235, 238), RGB(231, 235, 238));
    if (reached > left) {
        RECT fill{left, rail.top, reached, rail.bottom};
        round(item.hDC, fill, half, accent, accent);
    }
    RECT dot{reached - knob, middle - knob, reached + knob, middle + knob};
    round(item.hDC, dot, knob, paper, RGB(196, 206, 213));
    if (GetFocus() == item.hwndItem) {
        auto ring = dot;
        InflateRect(&ring, px(2), px(2));
        outline(item.hDC, ring, knob + px(2), accent);
    }
    text(item.hDC, body_, numberLabel(*number, value),
         {box.right - valueWidth, box.top, box.right, box.bottom}, ink,
         DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
}

void Settings::slideTo(HWND window, int x) {
    const auto* number = numberFor(GetDlgCtrlID(window));
    if (!number) return;
    RECT client{};
    GetClientRect(window, &client);
    const int knob = px(9), valueWidth = px(56);
    const int travel = client.right - valueWidth - 2 * knob;
    if (travel <= 0) return;
    const int position = std::clamp(x - knob, 0, travel);
    const int value = number->minimum + static_cast<int>(std::lround(
        static_cast<double>(position) * (number->maximum - number->minimum) / travel));
    if (value == numberValue(number->setting)) return;
    update_(number->setting, static_cast<size_t>(value), {});
    InvalidateRect(window, nullptr, FALSE);
}

void Settings::stepSlider(HWND window, int direction) {
    const auto* number = numberFor(GetDlgCtrlID(window));
    if (!number) return;
    const int value = std::clamp(numberValue(number->setting) + direction, number->minimum, number->maximum);
    if (value == numberValue(number->setting)) return;
    update_(number->setting, static_cast<size_t>(value), {});
    InvalidateRect(window, nullptr, FALSE);
}

void Settings::layout() {
    fit(width, height);
    constexpr int tabWidth = 72, tabGap = 8;
    const int closeLeft = width - inset - 34;
    const int tabsLeft = closeLeft - 16 - (3 * tabWidth + 2 * tabGap);
    for (size_t i = 0; i < pages.size(); ++i)
        move(pages[i], tabsLeft + static_cast<int>(i) * (tabWidth + tabGap), 14, tabWidth, 38);
    move(Close, closeLeft, 15, 34, 34);
    move(EmptyTrash, width - 44 - 114, 93, 114, 30);
    move(NewTask, width - 44 - 114, 93, 114, 30);
    move(TaskList, 44, 130, width - 88, 434);
    listWidth_ = px(width - 88);
    for (auto& heights : heights_) heights.clear();
    constexpr int row = 122, pitch = 36;
    move(FontFamily, 372, row + 4, 264, 28);
    move(Width, 356, row + pitch + 1, 280, 34);
    move(TitleFontSize, 356, row + 2 * pitch + 1, 280, 34);
    move(EntryFontSize, 356, row + 3 * pitch + 1, 280, 34);
    move(FontSize, 356, row + 4 * pitch + 1, 280, 34);
    move(Rows, 356, row + 5 * pitch + 1, 280, 34);
    move(ShowDue, 592, row + 6 * pitch + 5, 44, 26);
    move(DarkText, 592, row + 7 * pitch + 5, 44, 26);
    move(Topmost, 592, 468 + 5, 44, 26);
    move(Hover, 592, 468 + pitch + 5, 44, 26);
    move(Reset, 536, 468 + 2 * pitch + 3, 100, 30);
    if (finished_) DeleteObject(finished_);
    finished_ = font_.create(px(bodySize), FW_NORMAL, true, CLEARTYPE_QUALITY);
    show(page_);
}

void Settings::refreshOptions() {
    for (const auto& number : numbers) InvalidateRect(control(number.control), nullptr, FALSE);
    InvalidateRect(control(FontFamily), nullptr, FALSE);
    SetWindowTextW(control(Topmost), state_.topmost ? L"关闭始终置顶" : L"开启始终置顶");
    SetWindowTextW(control(Hover), state_.hover ? L"关闭悬停显示" : L"开启悬停显示");
    SetWindowTextW(control(DarkText), state_.darkText ? L"切换为浅色桌面文字" : L"切换为深色桌面文字");
    SetWindowTextW(control(ShowDue), state_.showDue ? L"隐藏桌面截止日期" : L"显示桌面截止日期");
    EnableWindow(control(Reset), !state_.locked);
    for (const auto id : {Topmost, Hover, DarkText, ShowDue, Reset})
        InvalidateRect(control(id), nullptr, FALSE);
}

void Settings::show(Page page) {
    const bool reset = page != page_;
    page_ = page;
    const bool settings = page == Page::Settings;
    for (const auto id : options) ShowWindow(control(id), settings ? SW_SHOWNA : SW_HIDE);
    ShowWindow(control(TaskList), settings ? SW_HIDE : SW_SHOWNA);
    if (settings) refreshOptions();
    else refreshList(reset);
    ShowWindow(control(EmptyTrash), page == Page::Trash && !rows_.empty() ? SW_SHOWNA : SW_HIDE);
    ShowWindow(control(NewTask), page == Page::Tasks ? SW_SHOWNA : SW_HIDE);
    for (const auto id : pages) InvalidateRect(control(id), nullptr, FALSE);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Settings::refreshList(bool reset) {
    rows_.clear();
    pending_ = 0;
    total_ = 0;
    const HWND list = control(TaskList);
    const HDC dc = GetDC(list);
    const auto previous = SelectObject(dc, body_);
    const bool trash = page_ == Page::Trash;
    auto& heights = heights_[trash];
    const int right = contentRight(trash);
    const auto append = [&](size_t index) {
        const auto& task = state_.tasks[index];
        auto [height, inserted] = heights.try_emplace(task.id, 0);
        if (inserted) {
            RECT measured{0, 0, std::max(1, right - px(36)), 0};
            DrawTextW(dc, task.text.c_str(), static_cast<int>(task.text.size()), &measured,
                      wrap | DT_CALCRECT | DT_NOPREFIX);
            height->second = std::max<int>(px(49), measured.bottom + px(task.dueDate ? 43 : 26));
        }
        const int rowHeight = height->second;
        rows_.push_back({index, total_, rowHeight});
        total_ += rowHeight;
    };
    if (trash) {
        for (size_t i = state_.tasks.size(); i > 0; --i)
            if (state_.tasks[i - 1].stage == Stage::Trash) append(i - 1);
    } else {
        for (size_t i = state_.tasks.size(); i > 0; --i)
            if (state_.tasks[i - 1].stage == Stage::Todo) append(i - 1);
        pending_ = rows_.size();
        for (size_t i = 0; i < state_.tasks.size(); ++i)
            if (state_.tasks[i].stage == Stage::Done) append(i);
    }
    SelectObject(dc, previous);
    ReleaseDC(list, dc);
    changeHover(std::nullopt);
    scrollTo(reset ? 0 : scroll_);
    InvalidateRect(list, nullptr, FALSE);
}

void Settings::scrollTo(int position) {
    RECT client{};
    const auto list = control(TaskList);
    GetClientRect(list, &client);
    const int clamped = std::clamp(position, 0, maxScroll(client));
    if (scroll_ == clamped) return;
    scroll_ = clamped;
    changeHover(std::nullopt);
    InvalidateRect(list, nullptr, FALSE);
}

int Settings::contentRight(bool trash) const {
    return listWidth_ - px(14) - px(trash ? 96 : 56);
}

int Settings::maxScroll(const RECT& client) const {
    return std::max(0, total_ - static_cast<int>(client.bottom));
}

RECT Settings::trackRect(const RECT& client) const {
    const int left = client.right - px(12);
    return {left, px(10), left + px(3), client.bottom - px(10)};
}

RECT Settings::thumbRect(const RECT& client) const {
    const RECT track = trackRect(client);
    const int height = track.bottom - track.top;
    const int maximum = maxScroll(client);
    if (maximum <= 0 || height <= 0) return track;
    const int thumb = std::clamp(MulDiv(height, static_cast<int>(client.bottom), std::max(1, total_)),
                                 px(40), height);
    const int travel = height - thumb;
    const int top = track.top + (travel > 0 ? MulDiv(travel, scroll_, maximum) : 0);
    const int left = client.right - px(13);
    return {left, top, left + px(6), top + thumb};
}

void Settings::dragScroll(int y) {
    RECT client{};
    GetClientRect(control(TaskList), &client);
    const RECT track = trackRect(client), thumb = thumbRect(client);
    const int height = thumb.bottom - thumb.top, travel = (track.bottom - track.top) - height;
    if (travel <= 0) return;
    const int top = std::clamp(y - dragOffset_, static_cast<int>(track.top),
                               static_cast<int>(track.bottom) - height);
    scrollTo(static_cast<int>(std::lround(static_cast<double>(top - track.top) *
                                          maxScroll(client) / travel)));
}

void Settings::scrollWheel(int delta) {
    wheel_ += delta;
    const int turns = wheel_ / WHEEL_DELTA;
    wheel_ %= WHEEL_DELTA;
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    RECT client{};
    GetClientRect(control(TaskList), &client);
    const int step = lines == WHEEL_PAGESCROLL ? static_cast<int>(client.bottom) : px(18) * static_cast<int>(lines);
    if (turns) scrollTo(scroll_ - turns * step);
}

bool Settings::wheel(WPARAM wParam, LPARAM lParam) {
    RECT bounds{};
    GetWindowRect(control(TaskList), &bounds);
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    if (page_ == Page::Settings || !PtInRect(&bounds, point)) return false;
    scrollWheel(GET_WHEEL_DELTA_WPARAM(wParam));
    return true;
}

RECT Settings::hitRect(const Row& row, Setting action) const {
    if (action != Setting::ToggleTask) return iconArea(row, action);
    const int top = row.top - scroll_;
    return {px(4), top + px(2), listWidth_ - px(16), top + row.height - px(2)};
}

RECT Settings::iconArea(const Row& row, Setting action) const {
    const int x = listWidth_ - px(14) - px(action == Setting::Restore ? 83 : 43);
    const int y = row.top - scroll_ + px(8);
    return {x, y, x + px(34), y + px(34)};
}

std::optional<Settings::Hit> Settings::hitAt(POINT at) const {
    RECT client{};
    GetClientRect(control(TaskList), &client);
    if (!PtInRect(&client, at)) return std::nullopt;
    const int y = at.y + scroll_;
    const auto found = std::lower_bound(rows_.begin(), rows_.end(), y,
                                        [](const Row& row, int pos) { return row.top + row.height <= pos; });
    if (found == rows_.end() || y < found->top) return std::nullopt;
    const auto index = static_cast<size_t>(found - rows_.begin());
    if (page_ == Page::Trash) {
        const auto restore = iconArea(*found, Setting::Restore);
        if (PtInRect(&restore, at)) return Hit{index, Setting::Restore};
        const auto area = iconArea(*found, Setting::Delete);
        if (PtInRect(&area, at)) return Hit{index, Setting::Delete};
        return std::nullopt;
    }
    const auto trashIcon = iconArea(*found, Setting::Trash);
    if (PtInRect(&trashIcon, at)) return Hit{index, Setting::Trash};
    const auto row = hitRect(*found, Setting::ToggleTask);
    return PtInRect(&row, at) ? std::optional<Hit>{Hit{index, Setting::ToggleTask}} : std::nullopt;
}

void Settings::changeHover(std::optional<Hit> hit) {
    if (hoverRow_ == hit) return;
    const auto list = control(TaskList);
    for (const auto& changed : {hoverRow_, hit}) {
        if (changed && changed->row < rows_.size()) {
            const auto area = hitRect(rows_[changed->row], changed->action);
            InvalidateRect(list, &area, FALSE);
        }
    }
    const auto tipFor = [](const std::optional<Hit>& target) -> std::wstring_view {
        if (target) {
            if (target->action == Setting::Restore) return L"恢复";
            if (target->action == Setting::Delete) return L"永久删除";
            if (target->action == Setting::Trash) return L"移入回收站";
        }
        return L"";
    };
    const auto previous = tipFor(hoverRow_);
    hoverRow_ = hit;
    const auto label = tipFor(hit);
    if (label == previous) return;
    TOOLINFOW info{sizeof(info)};
    info.hwnd = hwnd_;
    info.uId = reinterpret_cast<UINT_PTR>(list);
    info.lpszText = const_cast<LPWSTR>(label.data());
    SendMessageW(tip_, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&info));
}

void Settings::rowAction(Hit hit) {
    if (hit.row >= rows_.size()) return;
    if (hit.action == Setting::Delete &&
        MessageBoxW(hwnd_, L"永久删除这条事项？", L"回收站", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        return;
    if (update_(hit.action, rows_[hit.row].index, {})) show(page_);
}

void Settings::paintList(HDC dc, const RECT& clip) {
    const HWND list = control(TaskList);
    RECT client{};
    GetClientRect(list, &client);
    solid(dc, clip, paper);
    if (rows_.empty()) {
        text(dc, body_, page_ == Page::Trash ? L"回收站为空" : L"暂无待办",
             {0, 0, listWidth_, client.bottom - px(54)}, muted, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        return;
    }
    const bool trash = page_ == Page::Trash;
    const auto first = std::lower_bound(rows_.begin(), rows_.end(), scroll_ + clip.top,
                                        [](const Row& row, int pos) { return row.top + row.height <= pos; });
    for (auto it = first; it != rows_.end() && it->top - scroll_ < clip.bottom; ++it) {
        const auto& row = *it;
        const auto& task = state_.tasks[row.index];
        const int y = row.top - scroll_, bottom = y + row.height;
        const bool done = task.stage == Stage::Done;
        if (!trash) {
            const Hit rowHit{static_cast<size_t>(it - rows_.begin()), Setting::ToggleTask};
            if (hoverRow_ == rowHit || pressedRow_ == rowHit) {
                RECT plate{px(4), y + px(2), listWidth_ - px(16), bottom - px(2)};
                round(dc, plate, px(10), pressedRow_ == rowHit ? selected : RGB(242, 246, 249),
                      pressedRow_ == rowHit ? selected : RGB(242, 246, 249));
            }
            glyph(dc, {px(7), y + px(10), px(29), y + px(32)},
                  done ? Glyph::Done : Glyph::Pending, done ? accent : muted);
        }
        const int right = contentRight(trash);
        text(dc, done ? finished_ : body_, task.text,
             {px(36), y + px(13), right, bottom - px(task.dueDate ? 29 : 8)}, done ? muted : ink, wrap);
        if (task.dueDate)
            text(dc, caption_, L"截止 " + formatDueDate(task.dueDate),
                 {px(36), bottom - px(28), right, bottom - px(8)}, muted);
        const auto drawIcon = [&](Setting action, Glyph sign, COLORREF color) {
            const auto area = iconArea(row, action);
            const Hit hit{static_cast<size_t>(it - rows_.begin()), action};
            if (hoverRow_ == hit || pressedRow_ == hit)
                round(dc, area, px(8), action == Setting::Delete ? redTint : hover,
                      action == Setting::Delete ? redTint : hover);
            RECT symbol = area;
            InflateRect(&symbol, -px(7), -px(7));
            glyph(dc, symbol, sign, color);
        };
        if (trash) drawIcon(Setting::Restore, Glyph::Restore, muted);
        drawIcon(trash ? Setting::Delete : Setting::Trash, Glyph::Trash, trash ? danger : muted);
        if (it + 1 != rows_.end())
            solid(dc, {px(36), bottom - 1, listWidth_ - px(22), bottom}, border);
    }

    if (maxScroll(client) > 0) {
        const RECT track = trackRect(client);
        round(dc, track, px(2), RGB(233, 237, 240), RGB(233, 237, 240));
        const RECT thumb = thumbRect(client);
        const COLORREF shade = thumbHot_ || thumbDrag_ ? RGB(150, 163, 172) : RGB(193, 203, 211);
        round(dc, thumb, px(3), shade, shade);
    }
}

LRESULT CALLBACK Settings::listProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                   UINT_PTR, DWORD_PTR data) {
    auto& self = *reinterpret_cast<Settings*>(data);
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        self.listBuffer_.paint(dc, paint.rcPaint, [&](HDC buffer) { self.paintList(buffer, paint.rcPaint); });
        EndPaint(window, &paint);
        return 0;
    }
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
        TrackMouseEvent(&track);
        if (self.thumbDrag_) {
            self.dragScroll(point.y);
            return 0;
        }
        RECT client{};
        GetClientRect(window, &client);
        const RECT thumb = self.thumbRect(client);
        const bool hot = self.maxScroll(client) > 0 && PtInRect(&thumb, point);
        if (hot != self.thumbHot_) {
            self.thumbHot_ = hot;
            RECT gutter{client.right - self.px(16), 0, client.right, client.bottom};
            InvalidateRect(window, &gutter, FALSE);
        }
        self.changeHover(self.thumbHot_ ? std::nullopt : self.hitAt(point));
        return 0;
    }
    case WM_MOUSELEAVE:
        self.changeHover(std::nullopt);
        if (self.thumbHot_) {
            self.thumbHot_ = false;
            RECT client{};
            GetClientRect(window, &client);
            RECT gutter{client.right - self.px(16), 0, client.right, client.bottom};
            InvalidateRect(window, &gutter, FALSE);
        }
        return 0;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, (self.hoverRow_ || self.thumbHot_ || self.thumbDrag_) ?
                                               IDC_HAND : IDC_ARROW));
        return TRUE;
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN: {
        RECT client{};
        GetClientRect(window, &client);
        if (self.maxScroll(client) > 0) {
            const RECT thumb = self.thumbRect(client);
            if (PtInRect(&thumb, point)) {
                self.thumbDrag_ = true;
                self.dragOffset_ = point.y - thumb.top;
                SetCapture(window);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            RECT gutter{client.right - self.px(16), 0, client.right, client.bottom};
            if (PtInRect(&gutter, point)) {
                const int page = std::max(1, static_cast<int>(client.bottom) * 3 / 4);
                self.scrollTo(self.scroll_ + (point.y < thumb.top ? -page : page));
                return 0;
            }
        }
        self.pressedRow_ = self.hitAt(point);
        if (self.pressedRow_) {
            SetCapture(window);
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (self.thumbDrag_) {
            self.thumbDrag_ = false;
            if (GetCapture() == window) ReleaseCapture();
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        const auto pressed = self.pressedRow_;
        self.pressedRow_.reset();
        if (GetCapture() == window) ReleaseCapture();
        if (pressed && pressed == self.hitAt(point)) self.rowAction(*pressed);
        else InvalidateRect(window, nullptr, FALSE);
        return 0;
    }
    case WM_CAPTURECHANGED:
        self.pressedRow_.reset();
        self.thumbDrag_ = false;
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_MOUSEWHEEL:
        self.scrollWheel(GET_WHEEL_DELTA_WPARAM(wParam));
        return 0;
    default:
        return DefSubclassProc(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK Settings::sliderProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                     UINT_PTR, DWORD_PTR data) {
    auto& self = *reinterpret_cast<Settings*>(data);
    switch (message) {
    case WM_GETDLGCODE:
        return DefSubclassProc(window, message, wParam, lParam) | DLGC_WANTARROWS;
    case WM_LBUTTONDOWN:
        SetFocus(window);
        SetCapture(window);
        self.slideTo(window, GET_X_LPARAM(lParam));
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == window) self.slideTo(window, GET_X_LPARAM(lParam));
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == window) {
            self.slideTo(window, GET_X_LPARAM(lParam));
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_LEFT || wParam == VK_DOWN) self.stepSlider(window, -1);
        else if (wParam == VK_RIGHT || wParam == VK_UP) self.stepSlider(window, 1);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
    default:
        return DefSubclassProc(window, message, wParam, lParam);
    }
}

void Settings::paint(HDC dc) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    gradient(dc, client, canvas, canvasBottom);
    text(dc, heading_, L"案上", rect(inset, 12, 180, 40), ink);

    constexpr int row = 122, pitch = 36;
    const auto divider = [&](int y) { solid(dc, rect(44, y, width - 88, 1), border); };

    if (page_ == Page::Settings) {
        card(dc, rect(inset, 84, width - 2 * inset, 336), px(14));
        text(dc, label_, L"外观", rect(44, 94, 200, 22), muted);
        constexpr std::array<const wchar_t*, 8> visual{
            L"界面字体", L"面板宽度", L"标题字号", L"新建字号",
            L"事项字号", L"最多显示", L"显示截止日期", L"深色桌面文字"
        };
        for (size_t i = 0; i < visual.size(); ++i) {
            const int top = row + static_cast<int>(i) * pitch;
            text(dc, body_, visual[i], rect(44, top, 300, pitch), ink);
            if (i) divider(top);
        }
        card(dc, rect(inset, 432, width - 2 * inset, 156), px(14));
        text(dc, label_, L"桌面行为", rect(44, 442, 200, 22), muted);
        constexpr std::array<const wchar_t*, 3> behavior{L"始终置顶", L"鼠标悬停时显示", L"面板位置"};
        for (size_t i = 0; i < behavior.size(); ++i) {
            const int top = 468 + static_cast<int>(i) * pitch;
            text(dc, body_, behavior[i], rect(44, top, 300, pitch), ink);
            if (i) divider(top);
        }
    } else {
        card(dc, rect(inset, 84, width - 2 * inset, 504), px(14));
        const auto count = page_ == Page::Trash ? std::to_wstring(rows_.size()) + L" 项" :
            std::to_wstring(pending_) + L" 待办  /  " + std::to_wstring(rows_.size() - pending_) + L" 已完成";
        text(dc, caption_, count, rect(44, 96, 320, 26), muted);
    }
}

void Settings::draw(const DRAWITEMSTRUCT& item) {
    const auto area = item.rcItem;
    const auto dc = item.hDC;
    const auto id = item.CtlID;
    if (id >= NavTasks && id <= NavSettings) {
        const auto index = id - NavTasks;
        const bool active = static_cast<size_t>(page_) == index;
        const bool pressed = (item.itemState & ODS_SELECTED) != 0;
        solid(dc, area, surface(item, area));
        if (active || pressed) {
            RECT pill = area;
            InflateRect(&pill, -px(3), -px(4));
            round(dc, pill, px(9), active ? selected : hover, active ? selected : hover);
        }
        text(dc, body_, titles[index], area,
             active ? accent : pressed ? ink : muted, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
            auto focus = area;
            InflateRect(&focus, -px(4), -px(4));
            outline(dc, focus, px(8), accent);
        }
    } else if (id == FontFamily) {
        const bool pressed = (item.itemState & ODS_SELECTED) != 0;
        solid(dc, area, paper);
        round(dc, area, px(9), pressed ? hover : paper,
              GetFocus() == item.hwndItem ? accent : border);
        text(dc, body_, font_.family(), {area.left + px(10), area.top, area.right - px(30), area.bottom},
             ink, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        const int middle = (area.top + area.bottom) / 2;
        const int edge = area.right - px(26);
        glyph(dc, {edge, middle - px(8), edge + px(19), middle + px(8)}, Glyph::Chevron, muted);
    } else if (id == Topmost || id == Hover || id == DarkText || id == ShowDue) {
        const bool on = id == Topmost ? state_.topmost : id == Hover ? state_.hover :
                        id == DarkText ? state_.darkText : state_.showDue;
        solid(dc, area, paper);
        RECT track{area.left + px(2), area.top + px(4), area.right - px(2), area.bottom - px(4)};
        const int radius = (track.bottom - track.top) / 2;
        round(dc, track, radius, on ? accent : RGB(228, 232, 235), on ? accent : border);
        const int size = (track.bottom - track.top) - px(4);
        const int left = on ? track.right - px(2) - size : track.left + px(2);
        RECT knob{left, track.top + px(2), left + size, track.bottom - px(2)};
        round(dc, knob, size / 2, paper, RGB(207, 214, 220));
        if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
            auto focus = area;
            InflateRect(&focus, -px(1), -px(1));
            outline(dc, focus, px(8), accent);
        }
    } else if (id == Close) {
        closeButton(item);
    } else if (id == Width || id == Rows || id == FontSize || id == TitleFontSize || id == EntryFontSize) {
        drawSlider(item);
    } else if (id == NewTask) {
        button(item, accent, true, paper);
    } else {
        button(item, id == EmptyTrash ? danger : accent, false, paper);
    }
}

bool Settings::command(int id, int code) {
    if (id >= NavTasks && id <= NavSettings) {
        if (code == BN_CLICKED) show(static_cast<Page>(id - NavTasks));
        return true;
    }
    if (id == Width || id == Rows || id == FontSize || id == TitleFontSize || id == EntryFontSize) return true;
    if (id == FontFamily) {
        if (code != BN_CLICKED) return true;
        RECT anchor{};
        GetWindowRect(control(FontFamily), &anchor);
        FontPicker picker(font_, font_.family(), anchor);
        const auto picked = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_FONTS), hwnd_,
                                            Dialog::procedure,
                                            reinterpret_cast<LPARAM>(static_cast<Dialog*>(&picker)));
        if (picked == IDOK && picker.picked() != font_.family() &&
            update_(Setting::FontFamily, 0, picker.picked())) {
            setFonts();
            for (auto& heights : heights_) heights.clear();
            if (finished_) DeleteObject(finished_);
            finished_ = font_.create(px(bodySize), FW_NORMAL, true, CLEARTYPE_QUALITY);
        }
        refreshOptions();
        return true;
    }
    if (id == NewTask) {
        if (code != BN_CLICKED) return true;
        if (showTaskEditor(GetModuleHandleW(nullptr), hwnd_, font_, insert_))
            show(page_);
        return true;
    }
    if (code != BN_CLICKED) return false;
    Setting action;
    switch (id) {
    case Topmost: action = Setting::Topmost; break;
    case Hover: action = Setting::Hover; break;
    case DarkText: action = Setting::DarkText; break;
    case ShowDue: action = Setting::ShowDue; break;
    case Reset: action = Setting::ResetPosition; break;
    case EmptyTrash:
        if (MessageBoxW(hwnd_, L"永久删除回收站里的所有事项？", L"回收站",
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES &&
            update_(Setting::EmptyTrash, 0, {})) show(page_);
        return true;
    default: return false;
    }
    update_(action, 0, {});
    refreshOptions();
    return true;
}

int dateFromParts(int year, int month, int day) { return year * 10000 + month * 100 + day; }

int daysFromCivil(int year, int month, int day) {
    year -= month <= 2;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(year - era * 400);
    const unsigned doy = (153u * static_cast<unsigned>(month + (month > 2 ? -3 : 9)) + 2u) / 5u +
                         static_cast<unsigned>(day) - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + static_cast<int>(doe) - 719468;
}

int mondayIndex(int days) { return ((days % 7) + 10) % 7; }

int daysInMonth(int year, int month) {
    static constexpr int lengths[]{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) return 30;
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : lengths[month - 1];
}

// A compact, borderless month picker. It is a dialog (rather than a layered window) so the day
// numbers keep the same ClearType rendering as the rest of the interface.
class Calendar final : public Dialog {
public:
    Calendar(const Font& font, int value, RECT anchor)
        : Dialog(font), anchor_(anchor) {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        viewYear_ = now.wYear;
        viewMonth_ = now.wMonth;
        if (value >= 10000101 && value <= 99991231) {
            viewYear_ = value / 10000;
            viewMonth_ = value / 100 % 100;
            selectedYear_ = viewYear_;
            selectedMonth_ = viewMonth_;
            selectedDay_ = value % 100;
        }
        viewMonth_ = std::clamp(viewMonth_, 1, 12);
    }

    int picked() const { return picked_; }

private:
    static constexpr int designWidth = 268, designHeight = 332;

    RECT anchor_;
    int picked_ = 0;
    int viewYear_ = 0, viewMonth_ = 1;
    int selectedYear_ = 0, selectedMonth_ = 0, selectedDay_ = 0;
    int hoverNav_ = 0, hoverAction_ = 0, hoverDay_ = 0;
    bool closing_ = false;

    bool draggable() const override { return false; }
    int initialFocus() const override { return 0; }
    SIZE designSize() const override { return {designWidth, designHeight}; }
    void initialize() override {}
    bool command(int, int) override { return false; }
    void draw(const DRAWITEMSTRUCT&) override {}

    int cellWidth() const { return (px(designWidth) - px(28)) / 7; }
    RECT dayRect(int row, int col) const {
        const int cell = cellWidth();
        const int x = px(14) + col * cell;
        const int y = px(82) + row * px(34);
        return {x, y, x + cell, y + px(34)};
    }
    RECT navRect(int delta) const {
        const int x = delta < 0 ? px(10) : px(designWidth) - px(40);
        return {x, px(11), x + px(30), px(41)};
    }
    RECT clearRect() const { return rect(14, 292, 64, 32); }
    RECT todayRect() const { return rect(designWidth - 78, 292, 64, 32); }

    RECT hoverRect() const {
        if (hoverNav_) return navRect(hoverNav_);
        if (hoverAction_) return hoverAction_ == 1 ? clearRect() : todayRect();
        if (!hoverDay_) return {};
        const int offset = mondayIndex(daysFromCivil(viewYear_, viewMonth_, 1));
        const int cell = offset + hoverDay_ - 1;
        return dayRect(cell / 7, cell % 7);
    }

    void setHover(int nav, int action, int day) {
        if (nav == hoverNav_ && action == hoverAction_ && day == hoverDay_) return;
        const auto previous = hoverRect();
        hoverNav_ = nav;
        hoverAction_ = action;
        hoverDay_ = day;
        const auto current = hoverRect();
        InvalidateRect(hwnd_, &previous, FALSE);
        InvalidateRect(hwnd_, &current, FALSE);
    }

    static RECT centered(const RECT& cell, int size) {
        const int cx = (cell.left + cell.right) / 2, cy = (cell.top + cell.bottom) / 2;
        return {cx - size / 2, cy - size / 2, cx + (size + 1) / 2, cy + (size + 1) / 2};
    }

    int dayAt(POINT point) const {
        const int offset = mondayIndex(daysFromCivil(viewYear_, viewMonth_, 1));
        const int count = daysInMonth(viewYear_, viewMonth_);
        for (int row = 0; row < 6; ++row) {
            for (int col = 0; col < 7; ++col) {
                RECT cell = dayRect(row, col);
                if (!PtInRect(&cell, point)) continue;
                const int day = row * 7 + col - offset + 1;
                return day >= 1 && day <= count ? day : 0;
            }
        }
        return 0;
    }

    void shift(int delta) {
        int month = viewMonth_ + delta, year = viewYear_;
        while (month < 1) { month += 12; --year; }
        while (month > 12) { month -= 12; ++year; }
        viewMonth_ = month;
        viewYear_ = year;
        hoverDay_ = 0;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void dismiss(int result) {
        closing_ = true;
        EndDialog(hwnd_, result);
    }

    void layout() override {
        const int w = px(designWidth), h = px(designHeight);
        int x = anchor_.left;
        int y = anchor_.bottom + px(6);
        MONITORINFO info{sizeof(info)};
        if (GetMonitorInfoW(MonitorFromRect(&anchor_, MONITOR_DEFAULTTONEAREST), &info)) {
            const auto& work = info.rcWork;
            if (y + h > work.bottom) y = anchor_.top - h - px(6);
            x = std::clamp<int>(x, work.left, static_cast<int>(std::max(work.left, work.right - w)));
            y = std::clamp<int>(y, work.top, static_cast<int>(std::max(work.top, work.bottom - h)));
        }
        SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
        roundWindow(hwnd_, px(18));
    }

    void paint(HDC dc) override {
        RECT client{};
        GetClientRect(hwnd_, &client);
        solid(dc, client, paper);

        // Month heading with the two chevrons.
        text(dc, body_, std::to_wstring(viewYear_) + L" 年 " + std::to_wstring(viewMonth_) + L" 月",
             {px(44), 0, client.right - px(44), px(52)}, ink,
             DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        for (int delta : {-1, 1}) {
            const RECT nav = navRect(delta);
            if (!RectVisible(dc, &nav)) continue;
            if (hoverNav_ == delta) round(dc, nav, px(8), hover, hover);
            RECT mark = nav;
            InflateRect(&mark, -px(5), -px(5));
            glyph(dc, mark, delta < 0 ? Glyph::ChevronLeft : Glyph::ChevronRight, ink);
        }

        constexpr const wchar_t* weekdays[]{L"一", L"二", L"三", L"四", L"五", L"六", L"日"};
        const int cell = cellWidth();
        for (int col = 0; col < 7; ++col) {
            RECT label{px(14) + col * cell, px(52), px(14) + (col + 1) * cell, px(82)};
            text(dc, label_, weekdays[col], label, muted, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        }

        SYSTEMTIME now{};
        GetLocalTime(&now);
        const int offset = mondayIndex(daysFromCivil(viewYear_, viewMonth_, 1));
        const int count = daysInMonth(viewYear_, viewMonth_);
        for (int row = 0; row < 6; ++row) {
            for (int col = 0; col < 7; ++col) {
                const int day = row * 7 + col - offset + 1;
                if (day < 1 || day > count) continue;
                RECT box = dayRect(row, col);
                if (!RectVisible(dc, &box)) continue;
                const bool selected = selectedDay_ && selectedYear_ == viewYear_ &&
                                      selectedMonth_ == viewMonth_ && selectedDay_ == day;
                const bool today = now.wYear == viewYear_ && now.wMonth == viewMonth_ && now.wDay == day;
                if (selected) round(dc, centered(box, px(30)), px(15), accent, accent);
                else if (hoverDay_ == day) round(dc, centered(box, px(30)), px(15), hover, hover);
                else if (today) outline(dc, centered(box, px(30)), px(15), accent);
                text(dc, body_, std::to_wstring(day), box, selected ? paper : ink,
                     DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            }
        }

        // Footer actions.
        solid(dc, rect(14, designHeight - 46, designWidth - 28, 1), border);
        const RECT clear = clearRect(), today = todayRect();
        if (hoverAction_ == 1) round(dc, clear, px(8), hover, hover);
        if (hoverAction_ == 2) round(dc, today, px(8), hover, hover);
        text(dc, body_, L"清除", clear, muted, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        text(dc, body_, L"今天", today, accent, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }

    bool mouse(UINT message, WPARAM wParam, LPARAM lParam) override {
        if (message == WM_ACTIVATE) {
            if (LOWORD(wParam) == WA_INACTIVE && !closing_) dismiss(IDCANCEL);
            return true;
        }
        if (message == WM_CAPTURECHANGED) return false;
        if (message == WM_MOUSELEAVE) {
            setHover(0, 0, 0);
            return true;
        }
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (message == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tracking);
            int nav = 0, action = 0, day = 0;
            const RECT previous = navRect(-1), next = navRect(1), clear = clearRect(), today = todayRect();
            if (PtInRect(&previous, point)) nav = -1;
            else if (PtInRect(&next, point)) nav = 1;
            else if (PtInRect(&clear, point)) action = 1;
            else if (PtInRect(&today, point)) action = 2;
            else day = dayAt(point);
            setHover(nav, action, day);
            return true;
        }
        if (message != WM_LBUTTONDOWN) return true;
        const RECT previous = navRect(-1), next = navRect(1), clear = clearRect(), today = todayRect();
        if (PtInRect(&previous, point)) { shift(-1); return true; }
        if (PtInRect(&next, point)) { shift(1); return true; }
        if (PtInRect(&clear, point)) { picked_ = 0; dismiss(IDOK); return true; }
        if (PtInRect(&today, point)) {
            SYSTEMTIME now{};
            GetLocalTime(&now);
            picked_ = dateFromParts(now.wYear, now.wMonth, now.wDay);
            dismiss(IDOK);
            return true;
        }
        if (const int day = dayAt(point)) {
            picked_ = dateFromParts(viewYear_, viewMonth_, day);
            dismiss(IDOK);
        }
        return true;
    }
};

class TaskEditor final : public Dialog {
public:
    TaskEditor(const Font& font, const InsertTask& insert) : Dialog(font), insert_(insert) {}

private:
    static constexpr int designWidth = 500, designHeight = 320;
    const InsertTask& insert_;
    std::wstring value() const;
    int due_ = 0;
    int initialFocus() const override { return IDC_TASK; }
    SIZE designSize() const override { return {designWidth, designHeight}; }
    void initialize() override;
    void layout() override;
    void paint(HDC dc) override;
    void draw(const DRAWITEMSTRUCT& item) override;
    bool command(int id, int code) override;
};

void TaskEditor::initialize() {
    addControl(Close, L"BUTTON", L"", BS_OWNERDRAW | WS_VISIBLE);
    addControl(IDC_TASK, L"EDIT", L"", WS_VISIBLE | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL);
    addControl(DueDate, L"BUTTON", L"", WS_VISIBLE | BS_OWNERDRAW);
    addControl(AddTask, L"BUTTON", L"添加", WS_VISIBLE | BS_OWNERDRAW);
    addControl(IDCANCEL, L"BUTTON", L"取消", WS_VISIBLE | BS_OWNERDRAW);
    SendDlgItemMessageW(hwnd_, IDC_TASK, EM_SETLIMITTEXT, 500, 0);
    EnableWindow(control(AddTask), FALSE);
}

void TaskEditor::layout() {
    fit(designWidth, designHeight);
    move(Close, 442, 15, 34, 34);
    move(IDC_TASK, 38, 78, 424, 108);
    move(DueDate, 110, 230, 170, 32);
    move(IDCANCEL, 300, 272, 84, 34);
    move(AddTask, 392, 272, 84, 34);
}

void TaskEditor::paint(HDC dc) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    gradient(dc, client, canvas, canvasBottom);
    text(dc, heading_, L"新建待办", rect(24, 12, 380, 40), ink);
    card(dc, rect(24, 64, 452, 136), px(14));
    if (GetFocus() == control(IDC_TASK)) outline(dc, rect(24, 64, 452, 136), px(14), accent);
    const auto count = std::to_wstring(GetWindowTextLengthW(control(IDC_TASK))) + L" / 500";
    text(dc, caption_, count, rect(38, 202, 160, 22), muted);
    text(dc, body_, L"截止日期", rect(24, 232, 80, 28), ink);
}

void TaskEditor::draw(const DRAWITEMSTRUCT& item) {
    if (item.CtlID == Close) {
        closeButton(item);
    } else if (item.CtlID == DueDate) {
        const bool pressed = (item.itemState & ODS_SELECTED) != 0;
        solid(item.hDC, item.rcItem, surface(item, item.rcItem));
        round(item.hDC, item.rcItem, px(10), pressed ? hover : paper,
              GetFocus() == item.hwndItem ? accent : border);
        RECT mark = item.rcItem;
        const int middle = (mark.top + mark.bottom) / 2;
        mark.left += px(12);
        mark.right = mark.left + px(18);
        mark.top = middle - px(9);
        mark.bottom = middle + px(9);
        glyph(item.hDC, mark, Glyph::Calendar, muted);
        RECT label = item.rcItem;
        label.left += px(38);
        label.right -= px(10);
        text(item.hDC, body_, due_ ? formatDueDate(due_) : L"选择日期", label,
             due_ ? ink : muted, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);
    } else {
        button(item, ink, item.CtlID == AddTask);
    }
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
    if (id == DueDate) {
        if (code != BN_CLICKED) return true;
        RECT anchor{};
        GetWindowRect(control(DueDate), &anchor);
        Calendar calendar{font_, due_, anchor};
        const auto picked = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CALENDAR), hwnd_,
                                            Dialog::procedure,
                                            reinterpret_cast<LPARAM>(static_cast<Dialog*>(&calendar)));
        if (picked == IDOK) {
            due_ = calendar.picked();
            InvalidateRect(control(DueDate), nullptr, FALSE);
        }
        return true;
    }
    if (id == IDC_TASK) {
        if (code == EN_CHANGE) {
            EnableWindow(control(AddTask), !value().empty());
            const auto count = rect(38, 202, 160, 22);
            InvalidateRect(hwnd_, &count, FALSE);
        } else if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
            const auto frame = rect(24, 64, 452, 136);
            InvalidateRect(hwnd_, &frame, FALSE);
        }
        return true;
    }
    if (id != AddTask || code != BN_CLICKED) return false;
    Task task{Stage::Todo, value()};
    task.dueDate = due_;
    if (!task.text.empty() && insert_(task, hwnd_)) EndDialog(hwnd_, IDOK);
    return true;
}
}

void showSettings(HINSTANCE instance, HWND owner, const State& state, const Font& font, UpdateSetting update,
                  InsertTask insert, bool openSettingsPage) {
    Settings settings(state, font, std::move(update), std::move(insert), openSettingsPage);
    DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_SETTINGS), owner, Dialog::procedure,
                    reinterpret_cast<LPARAM>(static_cast<Dialog*>(&settings)));
}

bool showTaskEditor(HINSTANCE instance, HWND owner, const Font& font, const InsertTask& insert) {
    TaskEditor editor(font, insert);
    return DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_ADD), owner, Dialog::procedure,
                           reinterpret_cast<LPARAM>(static_cast<Dialog*>(&editor))) == IDOK;
}

std::wstring formatDueDate(int date) {
    wchar_t formatted[11]{};
    swprintf(formatted, std::size(formatted), L"%04d-%02d-%02d", date / 10000, date / 100 % 100, date % 100);
    return formatted;
}
