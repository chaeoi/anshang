#include "font.h"
#include "resource.h"

#include <set>

namespace {
BOOL CALLBACK collectFont(const LOGFONTW* font, const TEXTMETRICW*, DWORD type, LPARAM data) {
    if (font->lfFaceName[0] && font->lfFaceName[0] != L'@' && !(type & RASTER_FONTTYPE)) {
        auto& families = *reinterpret_cast<std::set<std::wstring>*>(data);
        families.emplace(font->lfFaceName);
    }
    return TRUE;
}

std::set<std::wstring> installedFonts() {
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

INT_PTR CALLBACK chooseDialog(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        auto& selected = *reinterpret_cast<std::wstring*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        const auto combo = GetDlgItem(dialog, IDC_FONT_FAMILY);
        for (const auto& family : installedFonts()) {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(family.c_str()));
        }
        const auto current = SendMessageW(combo, CB_FINDSTRINGEXACT, -1, reinterpret_cast<LPARAM>(selected.c_str()));
        SendMessageW(combo, CB_SETCURSEL, current == CB_ERR ? 0 : current, 0);
        EnableWindow(GetDlgItem(dialog, IDOK), SendMessageW(combo, CB_GETCURSEL, 0, 0) != CB_ERR);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    switch (LOWORD(wParam)) {
    case IDCANCEL:
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    case IDOK: {
        const auto combo = GetDlgItem(dialog, IDC_FONT_FAMILY);
        const auto index = SendMessageW(combo, CB_GETCURSEL, 0, 0);
        if (index == CB_ERR) return TRUE;
        wchar_t family[LF_FACESIZE]{};
        if (SendMessageW(combo, CB_GETLBTEXT, index, reinterpret_cast<LPARAM>(family)) == CB_ERR) return TRUE;
        *reinterpret_cast<std::wstring*>(GetWindowLongPtrW(dialog, DWLP_USER)) = family;
        EndDialog(dialog, IDOK);
        return TRUE;
    }
    default:
        return FALSE;
    }
}
}

Font::Font(const std::wstring& family) {
    setFamily(family);
}

void Font::setFamily(const std::wstring& family) {
    const auto installed = installedFonts();
    if (installed.count(family)) {
        family_ = family;
        return;
    }
    for (const auto* preferred : {L"Microsoft YaHei UI", L"Microsoft YaHei", L"Noto Sans CJK SC", L"Segoe UI"}) {
        if (installed.count(preferred)) {
            family_ = preferred;
            return;
        }
    }
    family_ = L"Segoe UI";
}

HFONT Font::create(int pixels, int weight) const {
    return CreateFontW(-pixels, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, family_.c_str());
}

std::optional<std::wstring> Font::choose(HINSTANCE instance, HWND owner) const {
    auto selected = family_;
    const auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_FONT), owner, chooseDialog,
                                        reinterpret_cast<LPARAM>(&selected));
    if (result != IDOK) return std::nullopt;
    return selected;
}
