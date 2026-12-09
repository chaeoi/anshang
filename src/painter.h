#pragma once

#include <windows.h>
#include <cstdint>
#include <objidl.h>
#include <gdiplus.h>
#include <string>

enum class Icon { Square, Checked, Bin, Plus };

class Painter {
public:
    Painter(int width, int height);
    ~Painter();
    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;

    int measure(HFONT font, const std::wstring& value, int width);
    void text(HFONT font, const std::wstring& value, RECT area, UINT format, COLORREF color, const RECT* viewport = nullptr);
    void icon(Icon icon, RECT area, int size, COLORREF color);
    void fill(RECT area, COLORREF color, int alpha);
    void present(HWND window);
    bool ready() const { return canvas_ && mask_; }

private:
    int width_;
    int height_;
    HDC canvasDC_;
    HDC maskDC_;
    HBITMAP canvas_ = nullptr;
    HBITMAP mask_ = nullptr;
    HGDIOBJ oldCanvas_ = nullptr;
    HGDIOBJ oldMask_ = nullptr;
    uint32_t* image_ = nullptr;
    uint32_t* coverage_ = nullptr;

    void blend(RECT area, COLORREF color, int alpha);
};
