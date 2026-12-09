#pragma once

#include <windows.h>
#include <optional>
#include <string>

class Font {
public:
    explicit Font(const std::wstring& family);
    HFONT create(int pixels, int weight = FW_NORMAL) const;
    std::optional<std::wstring> choose(HINSTANCE instance, HWND owner) const;
    void setFamily(const std::wstring& family);

private:
    std::wstring family_;
};
