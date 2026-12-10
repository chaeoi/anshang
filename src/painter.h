#pragma once

#include <windows.h>
#include <cstdint>
#include <string_view>
#include <vector>

enum class Icon { Square, Checked, Plus };

class Painter {
public:
    Painter(int width, int height);
    ~Painter();
    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;

    bool ready() const { return canvas_ && mask_; }
    bool fits(int width, int height) const { return width_ == width && height_ == height; }
    void clear();
    void text(HFONT font, std::wstring_view value, RECT area, UINT format, COLORREF color);
    void icon(Icon icon, RECT area, int size, COLORREF color);
    // A translucent, anti-aliased rounded surface. Drawn before present(), so text and glyphs layer on top.
    void plate(RECT area, int radius, COLORREF color, int alpha);
    void hitArea(RECT area);
    void present(HWND window);

private:
    struct Ink {
        RECT area;
        COLORREF color;
    };
    struct Glyph {
        Icon icon;
        RECT area;
        int size;
        COLORREF color;
    };

    int width_, height_;
    HDC canvasDC_, maskDC_;
    HBITMAP canvas_ = nullptr, mask_ = nullptr;
    HGDIOBJ oldCanvas_ = nullptr, oldMask_ = nullptr;
    uint32_t* image_ = nullptr;
    uint32_t* coverage_ = nullptr;
    std::vector<Ink> inks_;
    std::vector<Glyph> glyphs_;

    void blendInk(const Ink& ink);
    void paintGlyphs();
};
