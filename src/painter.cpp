#include "painter.h"

#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>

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

void Painter::plate(RECT area, int radius, COLORREF color, int alpha) {
    const RECT surface{0, 0, width_, height_};
    RECT clip{};
    if (alpha <= 0 || area.right <= area.left || area.bottom <= area.top ||
        !IntersectRect(&clip, &area, &surface)) return;

    const int red = GetRValue(color), green = GetGValue(color), blue = GetBValue(color);
    const float source = std::min(255, alpha) / 255.0f;
    const float width = static_cast<float>(area.right - area.left);
    const float height = static_cast<float>(area.bottom - area.top);
    const float corner = std::clamp(static_cast<float>(radius), 0.0f,
                                    std::min(width, height) / 2.0f);
    const float left = static_cast<float>(area.left), top = static_cast<float>(area.top);
    const float right = left + width, bottom = top + height;

    for (int y = clip.top; y < clip.bottom; ++y) {
        const float cy = y + 0.5f;
        for (int x = clip.left; x < clip.right; ++x) {
            const float cx = x + 0.5f;
            float coverage = 1.0f;
            if (corner > 0.0f) {
                const float dx = std::max({left + corner - cx, 0.0f, cx - (right - corner)});
                const float dy = std::max({top + corner - cy, 0.0f, cy - (bottom - corner)});
                const float distance = std::sqrt(dx * dx + dy * dy) - corner;
                coverage = std::clamp(0.5f - distance, 0.0f, 1.0f);
            }
            if (coverage <= 0.0f) continue;

            const auto i = static_cast<size_t>(y) * width_ + x;
            const float a = source * coverage;
            const uint32_t under = image_[i];
            const float da = (under >> 24) / 255.0f;
            const float outA = a + da * (1.0f - a);
            if (outA <= 0.0f) continue;
            const float keep = 1.0f - a;
            const auto channel = [&](float value, int dest) {
                return std::clamp(static_cast<int>(std::lround(value * a + dest * keep)), 0, 255);
            };
            const int r = channel(static_cast<float>(red), static_cast<int>((under >> 16) & 255));
            const int g = channel(static_cast<float>(green), static_cast<int>((under >> 8) & 255));
            const int b = channel(static_cast<float>(blue), static_cast<int>(under & 255));
            image_[i] = (static_cast<uint32_t>(std::lround(outA * 255.0f)) << 24) |
                        (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) |
                        static_cast<uint32_t>(b);
        }
    }
}

void Painter::hitArea(RECT area) {
    const RECT surface{0, 0, width_, height_};
    RECT clip{};
    if (!IntersectRect(&clip, &area, &surface)) return;
    for (int y = clip.top; y < clip.bottom; ++y) {
        auto* row = image_ + y * width_;
        // Keep the alpha of any plate already painted here; only guarantee a hit-testable pixel.
        for (int x = clip.left; x < clip.right; ++x) row[x] |= 0x01000000u;
    }
}

void Painter::blendInk(const Ink& ink) {
    const float red = static_cast<float>(GetRValue(ink.color));
    const float green = static_cast<float>(GetGValue(ink.color));
    const float blue = static_cast<float>(GetBValue(ink.color));
    for (int y = ink.area.top; y < ink.area.bottom; ++y) {
        for (int x = ink.area.left; x < ink.area.right; ++x) {
            const auto i = static_cast<size_t>(y) * width_ + x;
            const uint32_t alpha = coverage_[i] & 255;
            if (!alpha) continue;

            const uint32_t under = image_[i];
            const float a = alpha / 255.0f;
            const float da = (under >> 24) / 255.0f;
            const float outA = a + da * (1.0f - a);
            if (outA <= 0.0f) continue;
            const float keep = 1.0f - a;
            const auto channel = [&](float value, int dest) {
                return std::clamp(static_cast<int>(std::lround(value * a + dest * keep)), 0, 255);
            };
            const int r = channel(red, static_cast<int>((under >> 16) & 255));
            const int g = channel(green, static_cast<int>((under >> 8) & 255));
            const int b = channel(blue, static_cast<int>(under & 255));
            image_[i] = (static_cast<uint32_t>(std::lround(outA * 255.0f)) << 24) |
                        (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) |
                        static_cast<uint32_t>(b);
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
