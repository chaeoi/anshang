#pragma once

#include "font.h"
#include "storage.h"

#include <functional>
#include <optional>

enum class SettingsPage { Details, Preferences, Trash };
enum class Setting { Topmost, Hover, DarkText, FontFamily, ResetPosition, ToggleTask, Trash, Restore, Delete, EmptyTrash };

using UpdateSetting = std::function<bool(Setting, size_t, const std::wstring&)>;

void showSettings(HINSTANCE instance, HWND owner, const State& state, const Font& font,
                  SettingsPage page, UpdateSetting update);
std::optional<std::wstring> showTaskEditor(HINSTANCE instance, HWND owner, const Font& font);
