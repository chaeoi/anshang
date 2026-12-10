#pragma once

#include "font.h"
#include "storage.h"

#include <functional>
#include <optional>

enum class Setting { Topmost, Hover, DarkText, FontFamily, ResetPosition, ToggleTask, Trash, Restore, Delete, EmptyTrash,
                     ShowDue, Width, Rows, FontSize, TitleFontSize, EntryFontSize };

using UpdateSetting = std::function<bool(Setting, size_t, const std::wstring&)>;
using InsertTask = std::function<bool(Task&)>;

void showSettings(HINSTANCE instance, HWND owner, const State& state, const Font& font, UpdateSetting update,
                  InsertTask insert, bool openSettingsPage = false);
std::optional<Task> showTaskEditor(HINSTANCE instance, HWND owner, const Font& font);
std::wstring formatDueDate(int date);
