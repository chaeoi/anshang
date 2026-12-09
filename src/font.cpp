#include "font.h"

namespace {
BOOL CALLBACK collectFont(const LOGFONTW* font, const TEXTMETRICW*, DWORD type, LPARAM data) {
    if (font->lfFaceName[0] && font->lfFaceName[0] != L'@' && !(type & RASTER_FONTTYPE)) {
        auto& families = *reinterpret_cast<std::set<std::wstring>*>(data);
        families.emplace(font->lfFaceName);
    }
    return TRUE;
}

}

std::set<std::wstring> Font::installedFamilies() {
    const auto dc = GetDC(nullptr);
    std::set<std::wstring> families;
    if (dc) {
        LOGFONTW filter{};
        filter.lfCharSet = DEFAULT_CHARSET;
        EnumFontFamiliesExW(dc, &filter, collectFont, reinterpret_cast<LPARAM>(&families), 0);
        ReleaseDC(nullptr, dc);
    }
    return families;
}

Font::Font(const std::wstring& family) {
    setFamily(family);
}

void Font::setFamily(const std::wstring& family) {
    const auto installed = installedFamilies();
    if (installed.count(family)) {
        family_ = family;
        return;
    }
    for (const auto* preferred : {L"LXGW WenKai", L"霞鹜文楷", L"Microsoft YaHei UI", L"Microsoft YaHei",
                                  L"Noto Sans CJK SC", L"Segoe UI"}) {
        if (installed.count(preferred)) {
            family_ = preferred;
            return;
        }
    }
    family_ = L"Segoe UI";
}

HFONT Font::create(int pixels, int weight, bool strikeout) const {
    return CreateFontW(-pixels, 0, 0, 0, weight, FALSE, FALSE, strikeout, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, family_.c_str());
}
