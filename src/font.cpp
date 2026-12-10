#include "font.h"

namespace {
BOOL CALLBACK collectFont(const LOGFONTW* font, const TEXTMETRICW*, DWORD type, LPARAM data) {
    if (font->lfFaceName[0] && font->lfFaceName[0] != L'@' && !(type & RASTER_FONTTYPE)) {
        auto& families = *reinterpret_cast<std::set<std::wstring>*>(data);
        families.emplace(font->lfFaceName);
    }
    return TRUE;
}

// Enumerating every installed family is surprisingly expensive on a cold font cache, so the
// picker only pays for it when it opens. Startup instead asks GDI whether one face exists.
bool available(const std::wstring& family) {
    if (family.empty() || family.size() >= LF_FACESIZE) return false;
    const HFONT probe = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                    DEFAULT_PITCH | FF_DONTCARE, family.c_str());
    if (!probe) return false;
    const HDC dc = GetDC(nullptr);
    if (!dc) {
        DeleteObject(probe);
        return false;
    }
    const HGDIOBJ previous = SelectObject(dc, probe);
    wchar_t face[LF_FACESIZE]{};
    const int length = GetTextFaceW(dc, static_cast<int>(std::size(face)), face);
    SelectObject(dc, previous);
    DeleteObject(probe);
    ReleaseDC(nullptr, dc);
    return length > 0 && _wcsicmp(face, family.c_str()) == 0;
}
}

const std::set<std::wstring>& Font::installedFamilies() {
    static const std::set<std::wstring> families = [] {
        const auto dc = GetDC(nullptr);
        std::set<std::wstring> found;
        if (dc) {
            LOGFONTW filter{};
            filter.lfCharSet = DEFAULT_CHARSET;
            EnumFontFamiliesExW(dc, &filter, collectFont, reinterpret_cast<LPARAM>(&found), 0);
            ReleaseDC(nullptr, dc);
        }
        return found;
    }();
    return families;
}

Font::Font(const std::wstring& family) {
    setFamily(family);
}

void Font::setFamily(const std::wstring& family) {
    if (available(family)) {
        family_ = family;
        return;
    }
    for (const auto* preferred : {L"Microsoft YaHei UI", L"Microsoft YaHei", L"Segoe UI",
                                  L"Noto Sans CJK SC"}) {
        if (available(preferred)) {
            family_ = preferred;
            return;
        }
    }
    family_ = L"Segoe UI";
}

HFONT Font::create(int pixels, int weight, bool strikeout, DWORD quality) const {
    return CreateFontW(-pixels, 0, 0, 0, weight, FALSE, FALSE, strikeout, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, quality,
                       DEFAULT_PITCH | FF_DONTCARE, family_.c_str());
}
