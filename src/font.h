#pragma once

#include <windows.h>
#include <set>
#include <string>

class Font {
public:
    explicit Font(const std::wstring& family);
    HFONT create(int pixels, int weight = FW_NORMAL, bool strikeout = false,
                 DWORD quality = ANTIALIASED_QUALITY) const;
    const std::wstring& family() const { return family_; }
    static const std::set<std::wstring>& installedFamilies();
    void setFamily(const std::wstring& family);

private:
    std::wstring family_;
};
