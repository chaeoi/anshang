#include "painter.h"

#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>

Painter::Painter(int width, int height) : width_(width), height_(height),
    canvasDC_(CreateCompatibleDC(nullptr)), maskDC_(CreateCompatibleDC(nullptr)) {
    if (!canvasDC_ || !maskDC_) return;

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;

    void* bits = nullptr;
    canvas_ = CreateDIBSection(canvasDC_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    image_ = static_cast<uint32_t*>(bits);
    mask_ = CreateDIBSection(maskDC_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    coverage_ = static_cast<uint32_t*>(bits);
    if (!ready()) return;

    oldCanvas_ = SelectObject(canvasDC_, canvas_);
    oldMask_ = SelectObject(maskDC_, mask_);
    SetBkMode(maskDC_, TRANSPARENT);
    SetTextColor(maskDC_, RGB(255, 255, 255));
    inks_.reserve(18);
    glyphs_.reserve(16);
}

Painter::~Painter() {
    if (oldCanvas_) SelectObject(canvasDC_, oldCanvas_);
    if (oldMask_) SelectObject(maskDC_, oldMask_);
    if (canvas_) DeleteObject(canvas_);
    if (mask_) DeleteObject(mask_);
    if (canvasDC_) DeleteDC(canvasDC_);
    if (maskDC_) DeleteDC(maskDC_);
}

void Painter::clear() {
    const auto pixels = static_cast<size_t>(width_) * height_;
    std::fill_n(image_, pixels, 0);
    std::fill_n(coverage_, pixels, 0);
    inks_.clear();
    glyphs_.clear();
}

void Painter::text(HFONT font, std::wstring_view value, RECT area, UINT format, COLORREF color) {
    const auto old = SelectObject(maskDC_, font);
    DrawTextW(maskDC_, value.data(), static_cast<int>(value.size()), &area, format | DT_NOPREFIX);
    SelectObject(maskDC_, old);

    const RECT surface{0, 0, width_, height_};
    RECT clip{};
    if (IntersectRect(&clip, &area, &surface)) inks_.push_back({clip, color});
}

void Painter::hitArea(RECT area) {
    const RECT surface{0, 0, width_, height_};
    RECT clip{};
    if (!IntersectRect(&clip, &area, &surface)) return;
    for (int y = clip.top; y < clip.bottom; ++y) {
        auto* row = image_ + y * width_;
        std::fill(row + clip.left, row + clip.right, 0x01000000u);
    }
}

void Painter::blendInk(const Ink& ink) {
    const int r = GetRValue(ink.color), g = GetGValue(ink.color), b = GetBValue(ink.color);
    for (int y = ink.area.top; y < ink.area.bottom; ++y) {
        for (int x = ink.area.left; x < ink.area.right; ++x) {
            const auto i = y * width_ + x;
            const uint32_t alpha = coverage_[i] & 255;
            if (!alpha) continue;

            const uint32_t a = alpha + ((image_[i] >> 24) && alpha < 128 ? 1 : 0);
            image_[i] = (a << 24) | (((r * alpha + 127) / 255) << 16) |
                        (((g * alpha + 127) / 255) << 8) | ((b * alpha + 127) / 255);
        }
    }
}

void Painter::icon(Icon icon, RECT area, int size, COLORREF rgb) {
    glyphs_.push_back({icon, area, size, rgb});
}

void Painter::paintGlyphs() {
    using namespace Gdiplus;
    Bitmap bitmap(width_, height_, width_ * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(image_));
    Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    for (const auto& glyph : glyphs_) {
        const auto& area = glyph.area;
        const float scale = glyph.size / 24.0f;
        graphics.ResetTransform();
        graphics.TranslateTransform((area.left + area.right - glyph.size) / 2.0f,
                                    (area.top + area.bottom - glyph.size) / 2.0f);
        graphics.ScaleTransform(scale, scale);

        const Color color(255, GetRValue(glyph.color), GetGValue(glyph.color), GetBValue(glyph.color));
        Pen pen(color, 1.65f);
        pen.SetStartCap(LineCapRound);
        pen.SetEndCap(LineCapRound);
        pen.SetLineJoin(LineJoinRound);
        if (glyph.icon == Icon::Plus) {
            graphics.DrawLine(&pen, 5, 12, 19, 12);
            graphics.DrawLine(&pen, 12, 5, 12, 19);
        } else {
            graphics.DrawRectangle(&pen, 4, 4, 16, 16);
            if (glyph.icon == Icon::Checked) {
                const Point points[]{{7, 12}, {11, 16}, {17, 8}};
                graphics.DrawLines(&pen, points, 3);
            }
        }
    }
}

void Painter::present(HWND window) {
    // All text is drawn to the reusable mask before the CPU reads any pixels.
    GdiFlush();
    for (const auto& ink : inks_) blendInk(ink);
    paintGlyphs();

    SIZE size{width_, height_};
    POINT source{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(window, nullptr, nullptr, &size, canvasDC_, &source, 0, &blend, ULW_ALPHA);
}
