#pragma once

#include "font.h"
#include "storage.h"

#include <functional>

enum class Setting { Topmost, Hover, DarkText, FontFamily, ResetPosition, Restore, Delete, EmptyTrash };

using UpdateSetting = std::function<bool(Setting, size_t, const std::wstring&)>;

void showSettings(HINSTANCE instance, HWND owner, const State& state, const Font& font, UpdateSetting update);
