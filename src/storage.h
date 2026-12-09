#pragma once

#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

enum class Stage { Todo, Done, Trash };

struct Task {
    Stage stage;
    std::wstring text;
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
    bool load(State& state) const;
    bool save(const State& state) const;

private:
    fs::path data_;
    fs::path temp_;
    fs::path lockPath_;
    HANDLE lock_ = INVALID_HANDLE_VALUE;
};
