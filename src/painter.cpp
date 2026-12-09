#include "painter.h"

#include <algorithm>

Painter::Painter(int width, int height) : width_(width), height_(height),
    canvasDC_(CreateCompatibleDC(nullptr)), maskDC_(CreateCompatibleDC(nullptr)) {
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    if (!canvasDC_ || !maskDC_) return;

    void* data = nullptr;
    canvas_ = CreateDIBSection(canvasDC_, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    image_ = static_cast<uint32_t*>(data);
    mask_ = CreateDIBSection(maskDC_, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    coverage_ = static_cast<uint32_t*>(data);
    if (!ready()) return;

    oldCanvas_ = SelectObject(canvasDC_, canvas_);
    oldMask_ = SelectObject(maskDC_, mask_);
    std::fill_n(image_, static_cast<size_t>(width) * height, 0);
    SetBkMode(maskDC_, TRANSPARENT);
    SetTextColor(maskDC_, RGB(255, 255, 255));
}

Painter::~Painter() {
    if (oldCanvas_) SelectObject(canvasDC_, oldCanvas_);
    if (oldMask_) SelectObject(maskDC_, oldMask_);
    if (canvas_) DeleteObject(canvas_);
    if (mask_) DeleteObject(mask_);
    if (canvasDC_) DeleteDC(canvasDC_);
    if (maskDC_) DeleteDC(maskDC_);
}

int Painter::measure(HFONT font, const std::wstring& value, int width) {
    RECT bounds{0, 0, width, 0};
    const auto old = SelectObject(maskDC_, font);
    DrawTextW(maskDC_, value.c_str(), static_cast<int>(value.size()), &bounds,
              DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
    SelectObject(maskDC_, old);
    return bounds.bottom;
}

void Painter::text(HFONT font, const std::wstring& value, RECT area, UINT format, COLORREF color, const RECT* viewport) {
    const RECT surface{0, 0, width_, height_};
    RECT clip;
    if (!IntersectRect(&clip, &area, &surface)) return;
    if (viewport && !IntersectRect(&clip, &clip, viewport)) return;
    const int saved = SaveDC(maskDC_);
    IntersectClipRect(maskDC_, clip.left, clip.top, clip.right, clip.bottom);
    PatBlt(maskDC_, clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top, BLACKNESS);
    SelectObject(maskDC_, font);
    DrawTextW(maskDC_, value.c_str(), static_cast<int>(value.size()), &area, format | DT_NOPREFIX);
    RestoreDC(maskDC_, saved);
    GdiFlush();
    blend(clip, color, -1);
}

void Painter::fill(RECT area, COLORREF color, int alpha) {
    const RECT surface{0, 0, width_, height_};
    RECT clip;
    if (IntersectRect(&clip, &area, &surface)) blend(clip, color, alpha);
}

void Painter::blend(RECT area, COLORREF color, int alpha) {
    const int r = GetRValue(color), g = GetGValue(color), b = GetBValue(color);
    for (int y = area.top; y < area.bottom; ++y) {
        for (int x = area.left; x < area.right; ++x) {
            const auto i = y * width_ + x;
            const int a = alpha < 0 ? (coverage_[i] & 255) : alpha;
            if (a == 0) continue;

            const uint32_t pixel = image_[i];
            const int inverse = 255 - a;
            const auto channel = [&](int src, int shift) -> uint32_t {
                return (src * a + ((pixel >> shift) & 255) * inverse + 127) / 255;
            };
            image_[i] = (channel(255, 24) << 24) | (channel(r, 16) << 16) |
                        (channel(g, 8) << 8) | channel(b, 0);
        }
    }
}

void Painter::icon(Icon icon, RECT area, int size, COLORREF rgb) {
    using namespace Gdiplus;
    Bitmap bitmap(width_, height_, width_ * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(image_));
    Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    graphics.TranslateTransform((area.left + area.right - size) / 2.0f, (area.top + area.bottom - size) / 2.0f);
    graphics.ScaleTransform(size / 24.0f, size / 24.0f);
    const Color color(255, GetRValue(rgb), GetGValue(rgb), GetBValue(rgb));
    Pen pen(color, 1.65f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    auto line = [&](float x1, float y1, float x2, float y2) {
        graphics.DrawLine(&pen, x1, y1, x2, y2);
    };
    auto lines = [&](std::initializer_list<PointF> points) {
        graphics.DrawLines(&pen, points.begin(), static_cast<INT>(points.size()));
    };

    switch (icon) {
    case Icon::Square:
        graphics.DrawRectangle(&pen, 5, 5, 14, 14);
        break;
    case Icon::Bin:
        line(4, 7, 20, 7);
        lines({{9, 7}, {9, 4}, {15, 4}, {15, 7}});
        lines({{6, 8}, {7, 20}, {17, 20}, {18, 8}});
        line(10.5f, 11, 10.5f, 17);
        line(13.5f, 11, 13.5f, 17);
        break;
    case Icon::Restore:
        graphics.DrawArc(&pen, 5, 6, 14, 14, 220, 295);
        lines({{5, 5}, {5, 11}, {11, 11}});
        break;
    case Icon::Plus:
        line(5, 12, 19, 12);
        line(12, 5, 12, 19);
        break;
    }
}

void Painter::present(HWND window) {
    SIZE size{width_, height_};
    POINT source{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(window, nullptr, nullptr, &size, canvasDC_, &source, 0, &blend, ULW_ALPHA);
}
