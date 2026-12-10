#pragma once

#include <windows.h>
#include <string>
#include <vector>

class Font {
public:
    explicit Font(const std::wstring& family);
    HFONT create(int pixels, int weight = FW_NORMAL, bool strikeout = false,
                 DWORD quality = ANTIALIASED_QUALITY) const;
    const std::wstring& family() const { return family_; }
    // Slow on a cold font cache, so callers run it off the UI thread.
    static std::vector<std::wstring> enumerateFamilies();
    void setFamily(const std::wstring& family);

private:
    std::wstring family_;
};
