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
};

struct State {
    int x = CW_USEDEFAULT;
    int y = CW_USEDEFAULT;
    bool topmost = false;
    bool locked = false;
    bool hover = false;
    bool darkText = false;
    std::wstring fontFamily;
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
    bool save(const State& previous, State& next) const;

private:
    fs::path data_;
    fs::path legacy_;
    fs::path lockPath_;
    sqlite3* db_ = nullptr;
    HANDLE lock_ = INVALID_HANDLE_VALUE;
};
