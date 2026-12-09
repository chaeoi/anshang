#include "font.h"

#include <array>
#include <cstdint>
#include <fstream>

namespace {
using Byte = unsigned char;

unsigned u16(const Byte* data) {
    return (data[0] << 8) | data[1];
}

uint32_t u32(const Byte* data) {
    return (static_cast<uint32_t>(u16(data)) << 16) | u16(data + 2);
}

std::wstring readFamily(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::array<Byte, 12> header{};
    if (!file.read(reinterpret_cast<char*>(header.data()), header.size())) return {};
    const uint32_t format = u32(header.data());
    if (format != 0x00010000 && format != 0x4f54544f && format != 0x74727565) return {};

    std::vector<Byte> names;
    for (unsigned i = 0; i < u16(header.data() + 4); ++i) {
        std::array<Byte, 16> entry{};
        if (!file.read(reinterpret_cast<char*>(entry.data()), entry.size())) return {};
        if (u32(entry.data()) != 0x6e616d65) continue;

        const auto size = u32(entry.data() + 12);
        if (size < 6 || size > 1024 * 1024) return {};
        names.resize(size);
        file.seekg(u32(entry.data() + 8));
        if (!file.read(reinterpret_cast<char*>(names.data()), size)) return {};
        break;
    }
    if (names.empty()) return {};

    const unsigned count = u16(names.data() + 2);
    const unsigned strings = u16(names.data() + 4);
    if (6 + count * 12 > names.size()) return {};

    int bestRank = 0;
    std::wstring family;
    for (unsigned i = 0; i < count; ++i) {
        const Byte* record = names.data() + 6 + i * 12;
        const unsigned platform = u16(record);
        const unsigned encoding = u16(record + 2);
        const unsigned language = u16(record + 4);
        const unsigned id = u16(record + 6);
        const unsigned length = u16(record + 8);
        const unsigned offset = strings + u16(record + 10);
        if (id != 1 || length == 0 || offset + length > names.size()) continue;

        const bool unicode = platform == 0 || (platform == 3 && (encoding == 0 || encoding == 1 || encoding == 10));
        const int rank = platform == 3 && unicode ? (language == 0x409 ? 4 : 3) : (unicode ? 2 : 1);
        if (rank <= bestRank) continue;

        std::wstring name;
        if (unicode && length % 2 == 0) {
            for (unsigned j = 0; j < length; j += 2) name += static_cast<wchar_t>(u16(names.data() + offset + j));
        } else if (platform == 1 && encoding == 0) {
            for (unsigned j = 0; j < length && names[offset + j] < 128; ++j) name += names[offset + j];
            if (name.size() != length) continue;
        }
        if (name.empty() || name.size() >= LF_FACESIZE || name.find(L'\0') != std::wstring::npos) continue;
        family = std::move(name);
        bestRank = rank;
    }
    return family;
}
}

Font::Font(const fs::path& folder) {
    for (const auto* name : {L"custom.ttf", L"custom.otf"}) {
        const auto path = folder / name;
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (load(path)) return;
        customFailed_ = true;
        break;
    }
    load(folder / L"LXGWWenKai-Regular.ttf");
}

Font::~Font() {
    if (!loaded_.empty()) RemoveFontResourceExW(loaded_.c_str(), FR_PRIVATE, nullptr);
}

bool Font::load(const fs::path& path) {
    auto name = readFamily(path);
    if (name.empty() || !AddFontResourceExW(path.c_str(), FR_PRIVATE, nullptr)) return false;
    loaded_ = path;
    family_ = std::move(name);
    return true;
}

HFONT Font::create(int pixels) const {
    return CreateFontW(-pixels, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, family_.c_str());
}
