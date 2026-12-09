#include "storage.h"

#include <sqlite3.h>
#include <fstream>
#include <sstream>
#include <string_view>
#include <unordered_map>

namespace {
constexpr std::string_view signature = "DesktopTodo 1";

std::wstring decode(std::string_view text) {
    const int bytes = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, nullptr, 0);
    std::wstring result(length, L'\0');
    if (length) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, result.data(), length);
    return result;
}

bool line(std::istream& input, std::string& value) {
    if (!std::getline(input, value)) return false;
    if (!value.empty() && value.back() == '\r') value.pop_back();
    return true;
}
bool loadLegacy(const fs::path& path, State& state) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND;

    std::ifstream file(path, std::ios::binary);
    std::string row;
    if (!line(file, row) || row != signature || !line(file, row)) return false;

    State loaded;
    std::istringstream header(row);
    unsigned flags = 0;
    if (!(header >> loaded.x >> loaded.y >> flags) || flags > 15) {
        return false;
    }
    std::string family;
    if (std::getline(header >> std::ws, family)) {
        loaded.fontFamily = decode(family);
        if (loaded.fontFamily.empty() || loaded.fontFamily.size() >= LF_FACESIZE ||
            loaded.fontFamily.find_first_of(L"\t\r\n") != std::wstring::npos ||
            loaded.fontFamily.find(L'\0') != std::wstring::npos) return false;
    }
    loaded.topmost = (flags & 1) != 0;
    loaded.locked = (flags & 2) != 0;
    loaded.hover = (flags & 4) != 0;
    loaded.darkText = (flags & 8) != 0;

    while (line(file, row)) {
        if (row.size() < 3 || row[0] < '0' || row[0] > '2' || row[1] != '\t' ||
            row.size() > 2048 || row.find('\0') != std::string::npos) return false;

        auto value = decode(std::string_view(row).substr(2));
        if (value.empty() || value.size() > 500) return false;
        loaded.tasks.push_back({static_cast<Stage>(row[0] - '0'), std::move(value)});
    }
    if (!file.eof() || file.bad()) return false;

    state = std::move(loaded);
    return true;
}

constexpr int applicationId = 0x414E5348;
constexpr int schemaVersion = 1;

constexpr auto schema = R"sql(
    PRAGMA application_id = 0x414E5348;
    CREATE TABLE panel_settings (
        id INTEGER PRIMARY KEY CHECK (id = 1),
        x INTEGER NOT NULL,
        y INTEGER NOT NULL,
        topmost INTEGER NOT NULL CHECK (topmost IN (0, 1)),
        locked INTEGER NOT NULL CHECK (locked IN (0, 1)),
        hover_reveal INTEGER NOT NULL CHECK (hover_reveal IN (0, 1)),
        dark_text INTEGER NOT NULL CHECK (dark_text IN (0, 1)),
        font_family TEXT NOT NULL CHECK (length(font_family) <= 31)
    ) STRICT;
    INSERT INTO panel_settings VALUES (1, -2147483648, -2147483648, 0, 0, 0, 0, '');
    CREATE TABLE tasks (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        title TEXT NOT NULL CHECK (length(title) BETWEEN 1 AND 500),
        status INTEGER NOT NULL CHECK (status IN (0, 1, 2)),
        sort_order INTEGER NOT NULL UNIQUE CHECK (sort_order > 0),
        created_at INTEGER NOT NULL DEFAULT (unixepoch()),
        updated_at INTEGER NOT NULL DEFAULT (unixepoch()),
        completed_at INTEGER,
        trashed_at INTEGER,
        CHECK ((status = 0) = (completed_at IS NULL)),
        CHECK ((status = 2) = (trashed_at IS NOT NULL))
    ) STRICT;
    CREATE INDEX tasks_by_status ON tasks (status, sort_order);
    PRAGMA user_version = 1;
)sql";

bool execute(sqlite3* db, const char* sql) {
    return sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
}

class Transaction {
public:
    explicit Transaction(sqlite3* db) : db_(db), active_(execute(db, "BEGIN IMMEDIATE")) {}
    ~Transaction() { if (active_) execute(db_, "ROLLBACK"); }
    bool ready() const { return active_; }
    bool commit() {
        if (!execute(db_, "COMMIT")) return false;
        active_ = false;
        return true;
    }

private:
    sqlite3* db_;
    bool active_;
};

class Statement {
public:
    Statement(sqlite3* db, const char* sql) { sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr); }
    ~Statement() { sqlite3_finalize(stmt_); }
    bool ready() const { return stmt_ != nullptr; }
    bool bind(int index, std::int64_t value) { return sqlite3_bind_int64(stmt_, index, value) == SQLITE_OK; }
    bool bind(int index, const std::wstring& value) {
        return sqlite3_bind_text16(stmt_, index, value.c_str(), static_cast<int>(value.size() * sizeof(wchar_t)),
                                   SQLITE_TRANSIENT) == SQLITE_OK;
    }
    int step() { return sqlite3_step(stmt_); }
    std::int64_t number(int index) const { return sqlite3_column_int64(stmt_, index); }
    std::wstring text(int index) const {
        const auto* value = static_cast<const wchar_t*>(sqlite3_column_text16(stmt_, index));
        if (!value) return {};
        return {value, static_cast<size_t>(sqlite3_column_bytes16(stmt_, index)) / sizeof(wchar_t)};
    }
    bool done() {
        if (step() != SQLITE_DONE) return false;
        sqlite3_reset(stmt_);
        return true;
    }

private:
    sqlite3_stmt* stmt_ = nullptr;
};

int databaseNumber(sqlite3* db, const char* sql) {
    Statement query(db, sql);
    return query.ready() && query.step() == SQLITE_ROW ? static_cast<int>(query.number(0)) : -1;
}

bool writeState(sqlite3* db, const State& previous, State& next) {
    Statement panel(db, R"sql(
        UPDATE panel_settings SET x = ?1, y = ?2, topmost = ?3, locked = ?4,
            hover_reveal = ?5, dark_text = ?6, font_family = ?7
        WHERE id = 1 AND (x, y, topmost, locked, hover_reveal, dark_text, font_family)
            IS NOT (?1, ?2, ?3, ?4, ?5, ?6, ?7)
    )sql");
    if (!panel.ready() || !panel.bind(1, next.x) || !panel.bind(2, next.y) ||
        !panel.bind(3, next.topmost) || !panel.bind(4, next.locked) || !panel.bind(5, next.hover) ||
        !panel.bind(6, next.darkText) || !panel.bind(7, next.fontFamily) || !panel.done()) return false;

    std::unordered_map<std::int64_t, const Task*> prior;
    for (const auto& task : previous.tasks) prior.emplace(task.id, &task);
    Statement insert(db, R"sql(
        INSERT INTO tasks (title, status, sort_order, completed_at, trashed_at)
        VALUES (?1, ?2, (SELECT coalesce(max(sort_order), 0) + 1 FROM tasks),
                CASE WHEN ?2 <> 0 THEN unixepoch() END, CASE WHEN ?2 = 2 THEN unixepoch() END)
    )sql");
    Statement update(db, R"sql(
        UPDATE tasks SET title = ?1, status = ?2, updated_at = unixepoch(),
            sort_order = CASE WHEN status <> ?2
                THEN (SELECT coalesce(max(sort_order), 0) + 1 FROM tasks) ELSE sort_order END,
            completed_at = CASE WHEN ?2 <> 0 THEN coalesce(completed_at, unixepoch()) END,
            trashed_at = CASE WHEN ?2 = 2 THEN coalesce(trashed_at, unixepoch()) END
        WHERE id = ?3
    )sql");
    Statement remove(db, "DELETE FROM tasks WHERE id = ?1 AND status = 2");
    if (!insert.ready() || !update.ready() || !remove.ready()) return false;

    for (auto& task : next.tasks) {
        const auto status = static_cast<int>(task.stage);
        if (!task.id) {
            if (!insert.bind(1, task.text) || !insert.bind(2, status) || !insert.done()) return false;
            task.id = sqlite3_last_insert_rowid(db);
            continue;
        }
        const auto found = prior.find(task.id);
        if (found == prior.end()) return false;
        const auto& old = *found->second;
        if (old.stage != task.stage || old.text != task.text) {
            if (!update.bind(1, task.text) || !update.bind(2, status) ||
                !update.bind(3, task.id) || !update.done() || sqlite3_changes(db) != 1) return false;
        }
        prior.erase(found);
    }
    for (const auto& item : prior) {
        if (!remove.bind(1, item.first) || !remove.done() || sqlite3_changes(db) != 1) return false;
    }
    return true;
}
}

Storage::Storage(const fs::path& folder)
    : data_(folder / L"anshang.db"), legacy_(folder / L"todo.tsv"), lockPath_(folder / L"todo.lock") {}

Storage::~Storage() {
    if (db_) sqlite3_close(db_);
    if (lock_ != INVALID_HANDLE_VALUE) CloseHandle(lock_);
}

DWORD Storage::lock() {
    const auto folder = data_.parent_path();
    if (!CreateDirectoryW(folder.c_str(), nullptr)) {
        const auto error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS) return error;
    }
    lock_ = CreateFileW(lockPath_.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS,
                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    return lock_ == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
}

bool Storage::load(State& state) {
    if (sqlite3_open16(data_.c_str(), &db_) != SQLITE_OK || sqlite3_busy_timeout(db_, 2500) != SQLITE_OK ||
        !execute(db_, "PRAGMA foreign_keys = ON; PRAGMA trusted_schema = OFF")) return false;

    const int version = databaseNumber(db_, "PRAGMA user_version");
    const int owner = databaseNumber(db_, "PRAGMA application_id");
    if (version == 0 && owner == 0) {
        if (databaseNumber(db_, "SELECT count(*) FROM sqlite_schema") != 0) return false;
        State imported;
        if (!loadLegacy(legacy_, imported)) return false;
        Transaction create(db_);
        if (!create.ready() || !execute(db_, "PRAGMA encoding = 'UTF-8'") || !execute(db_, schema) ||
            !writeState(db_, State{}, imported) || !create.commit()) return false;
    } else if (owner != applicationId || version != schemaVersion) {
        return false;
    }

    State loaded;
    Statement panel(db_, "SELECT x, y, topmost, locked, hover_reveal, dark_text, font_family FROM panel_settings WHERE id = 1");
    if (!panel.ready() || panel.step() != SQLITE_ROW) return false;
    loaded.x = static_cast<int>(panel.number(0));
    loaded.y = static_cast<int>(panel.number(1));
    loaded.topmost = panel.number(2) != 0;
    loaded.locked = panel.number(3) != 0;
    loaded.hover = panel.number(4) != 0;
    loaded.darkText = panel.number(5) != 0;
    loaded.fontFamily = panel.text(6);

    Statement tasks(db_, "SELECT id, title, status FROM tasks ORDER BY sort_order");
    if (!tasks.ready()) return false;
    int result = tasks.step();
    for (; result == SQLITE_ROW; result = tasks.step()) {
        auto title = tasks.text(1);
        if (title.empty() || title.size() > 500) return false;
        loaded.tasks.push_back({static_cast<Stage>(tasks.number(2)), std::move(title), tasks.number(0)});
    }
    if (result != SQLITE_DONE) return false;
    state = std::move(loaded);
    return true;
}

bool Storage::save(const State& previous, State& next) const {
    Transaction change(db_);
    return change.ready() && writeState(db_, previous, next) && change.commit();
}
