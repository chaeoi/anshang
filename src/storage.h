#pragma once

#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

enum class Stage : int { Todo = 0, Done = 1, Trash = 2 };

struct sqlite3;

struct Task {
    Stage stage;
    std::wstring text;
    std::int64_t id = 0;
    Stage restoreTo = Stage::Done;
    int dueDate = 0;
};

struct PanelSettings {
    int x = CW_USEDEFAULT;
    int y = CW_USEDEFAULT;
    bool topmost = false;
    bool locked = false;
    bool hover = false;
    bool darkText = false;
    std::wstring fontFamily;
    bool showDue = true;
    int widthPercent = 100;
    int rows = 15;
    int titlePercent = 100;
    int entryPercent = 100;
    int fontPercent = 100;
};

struct State : PanelSettings {
    std::vector<Task> tasks;
};

class Storage {
public:
    explicit Storage(const fs::path& folder);
    ~Storage();
    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;

    DWORD lock();
    bool load(State& state);
    bool savePanel(const PanelSettings& panel) const;
    bool add(Task& task) const;
    bool setStage(std::int64_t id, Stage stage) const;
    bool erase(std::int64_t id) const;
    bool emptyTrash() const;

private:
    fs::path data_;
    fs::path legacy_;
    fs::path lockPath_;
    sqlite3* db_ = nullptr;
    HANDLE lock_ = INVALID_HANDLE_VALUE;
};
