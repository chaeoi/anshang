#pragma once

#include "storage.h"

class Font {
public:
    explicit Font(const fs::path& folder);
    ~Font();
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    HFONT create(int pixels) const;
    bool customFailed() const { return customFailed_; }

private:
    bool load(const fs::path& path);
    fs::path loaded_;
    std::wstring family_ = L"Microsoft YaHei UI";
    bool customFailed_ = false;
};
