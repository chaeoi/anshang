#include "storage.h"

#include <sqlite3.h>
#include <fstream>
#include <sstream>
#include <string_view>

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
constexpr int schemaVersion = 5;

constexpr auto panelSchema = R"sql(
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
)sql";

constexpr auto taskSchema = R"sql(
    CREATE TABLE tasks (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        title TEXT NOT NULL CHECK (length(title) BETWEEN 1 AND 500),
        status INTEGER NOT NULL CHECK (status IN (0, 1, 2)),
        sort_order INTEGER NOT NULL UNIQUE CHECK (sort_order > 0),
        created_at INTEGER NOT NULL DEFAULT (unixepoch()),
        updated_at INTEGER NOT NULL DEFAULT (unixepoch()),
        completed_at INTEGER,
        trashed_at INTEGER,
        prior_status INTEGER CHECK (prior_status IN (0, 1)),
        CHECK ((status = 2) = (prior_status IS NOT NULL)),
        CHECK ((completed_at IS NOT NULL) = (status = 1 OR coalesce(prior_status = 1, 0))),
        CHECK ((status = 2) = (trashed_at IS NOT NULL))
    ) STRICT;
    CREATE INDEX tasks_by_status ON tasks (status, sort_order);
    PRAGMA user_version = 2;
)sql";

constexpr auto displaySchema = R"sql(
    ALTER TABLE panel_settings ADD COLUMN show_due INTEGER NOT NULL DEFAULT 1 CHECK (show_due IN (0, 1));
    ALTER TABLE panel_settings ADD COLUMN panel_width INTEGER NOT NULL DEFAULT 352 CHECK (panel_width BETWEEN 240 AND 840);
    ALTER TABLE panel_settings ADD COLUMN panel_height INTEGER NOT NULL DEFAULT 0
        CHECK (panel_height = 0 OR panel_height BETWEEN 160 AND 1120);
    ALTER TABLE panel_settings ADD COLUMN visible_rows INTEGER NOT NULL DEFAULT 15 CHECK (visible_rows BETWEEN 1 AND 40);
    ALTER TABLE panel_settings ADD COLUMN font_size INTEGER NOT NULL DEFAULT 18 CHECK (font_size BETWEEN 12 AND 32);
    ALTER TABLE tasks ADD COLUMN due_date INTEGER CHECK (due_date BETWEEN 16010101 AND 99991231);
    PRAGMA user_version = 3;
)sql";

constexpr auto percentSchema = R"sql(
    ALTER TABLE panel_settings RENAME TO panel_settings_legacy;
    CREATE TABLE panel_settings (
        id INTEGER PRIMARY KEY CHECK (id = 1),
        x INTEGER NOT NULL,
        y INTEGER NOT NULL,
        topmost INTEGER NOT NULL CHECK (topmost IN (0, 1)),
        locked INTEGER NOT NULL CHECK (locked IN (0, 1)),
        hover_reveal INTEGER NOT NULL CHECK (hover_reveal IN (0, 1)),
        dark_text INTEGER NOT NULL CHECK (dark_text IN (0, 1)),
        font_family TEXT NOT NULL CHECK (length(font_family) <= 31),
        show_due INTEGER NOT NULL DEFAULT 1 CHECK (show_due IN (0, 1)),
        width_percent INTEGER NOT NULL DEFAULT 100 CHECK (width_percent BETWEEN 50 AND 240),
        visible_rows INTEGER NOT NULL DEFAULT 15 CHECK (visible_rows BETWEEN 1 AND 40),
        font_percent INTEGER NOT NULL DEFAULT 100 CHECK (font_percent BETWEEN 50 AND 200)
    ) STRICT;
    INSERT INTO panel_settings
        (id, x, y, topmost, locked, hover_reveal, dark_text, font_family, show_due,
         width_percent, visible_rows, font_percent)
    SELECT id, x, y, topmost, locked, hover_reveal, dark_text, font_family, show_due,
           max(50, min(240, CAST(round(panel_width * 100.0 / 352) AS INTEGER))),
           max(1, min(40, visible_rows)),
           max(50, min(200, CAST(round(font_size * 100.0 / 18) AS INTEGER)))
    FROM panel_settings_legacy;
    DROP TABLE panel_settings_legacy;
    PRAGMA user_version = 4;
)sql";

constexpr auto typeSchema = R"sql(
    ALTER TABLE panel_settings ADD COLUMN title_percent INTEGER NOT NULL DEFAULT 100
        CHECK (title_percent BETWEEN 50 AND 200);
    ALTER TABLE panel_settings ADD COLUMN entry_percent INTEGER NOT NULL DEFAULT 100
        CHECK (entry_percent BETWEEN 50 AND 200);
    UPDATE panel_settings SET title_percent = font_percent, entry_percent = font_percent;
    PRAGMA user_version = 5;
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

bool upgradeTasks(sqlite3* db) {
    return execute(db, "ALTER TABLE tasks RENAME TO old_tasks; DROP INDEX tasks_by_status;") &&
        execute(db, taskSchema) &&
        execute(db, R"sql(
            INSERT INTO tasks
            SELECT *, CASE WHEN status = 2 THEN 1 END FROM old_tasks;
            UPDATE sqlite_sequence SET seq = max(seq, coalesce(
                (SELECT seq FROM sqlite_sequence WHERE name = 'old_tasks'), 0))
                WHERE name = 'tasks';
            INSERT INTO sqlite_sequence (name, seq)
                SELECT 'tasks', seq FROM sqlite_sequence WHERE name = 'old_tasks'
                AND NOT EXISTS (SELECT 1 FROM sqlite_sequence WHERE name = 'tasks');
            DROP TABLE old_tasks;
        )sql");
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
    // Best effort: faster commits on local disks; falls back quietly on network shares.
    execute(db_, "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL");

    const int version = databaseNumber(db_, "PRAGMA user_version");
    const int owner = databaseNumber(db_, "PRAGMA application_id");
    if (version == 0 && owner == 0) {
        if (databaseNumber(db_, "SELECT count(*) FROM sqlite_schema") != 0) return false;
        State imported;
        if (!loadLegacy(legacy_, imported)) return false;
        Transaction create(db_);
        if (!create.ready() || !execute(db_, "PRAGMA encoding = 'UTF-8'") ||
            !execute(db_, panelSchema) || !execute(db_, taskSchema) || !execute(db_, displaySchema) ||
            !execute(db_, percentSchema) || !execute(db_, typeSchema) || !savePanel(imported)) return false;
        for (auto& task : imported.tasks) if (!add(task)) return false;
        if (!create.commit()) return false;
    } else {
        if (owner != applicationId || version < 1 || version > schemaVersion) return false;
        if (version < schemaVersion) {
            Transaction migration(db_);
            if (!migration.ready() || (version == 1 && !upgradeTasks(db_)) ||
                (version <= 2 && !execute(db_, displaySchema)) ||
                (version <= 3 && !execute(db_, percentSchema)) ||
                (version <= 4 && !execute(db_, typeSchema)) || !migration.commit()) return false;
        }
    }

    State loaded;
    Statement panel(db_, R"sql(
        SELECT x, y, topmost, locked, hover_reveal, dark_text, font_family,
               show_due, width_percent, visible_rows, font_percent, title_percent, entry_percent
        FROM panel_settings WHERE id = 1
    )sql");
    if (!panel.ready() || panel.step() != SQLITE_ROW) return false;
    loaded.x = static_cast<int>(panel.number(0));
    loaded.y = static_cast<int>(panel.number(1));
    loaded.topmost = panel.number(2) != 0;
    loaded.locked = panel.number(3) != 0;
    loaded.hover = panel.number(4) != 0;
    loaded.darkText = panel.number(5) != 0;
    loaded.fontFamily = panel.text(6);
    loaded.showDue = panel.number(7) != 0;
    loaded.widthPercent = static_cast<int>(panel.number(8));
    loaded.rows = static_cast<int>(panel.number(9));
    loaded.fontPercent = static_cast<int>(panel.number(10));
    loaded.titlePercent = static_cast<int>(panel.number(11));
    loaded.entryPercent = static_cast<int>(panel.number(12));

    Statement tasks(db_, "SELECT id, title, status, coalesce(prior_status, 1), due_date FROM tasks ORDER BY sort_order");
    if (!tasks.ready()) return false;
    int result = tasks.step();
    for (; result == SQLITE_ROW; result = tasks.step()) {
        auto title = tasks.text(1);
        if (title.empty() || title.size() > 500) return false;
        loaded.tasks.push_back({static_cast<Stage>(tasks.number(2)), std::move(title), tasks.number(0),
                                static_cast<Stage>(tasks.number(3)), static_cast<int>(tasks.number(4))});
    }
    if (result != SQLITE_DONE) return false;
    state = std::move(loaded);
    return true;
}

bool Storage::savePanel(const PanelSettings& next) const {
    Statement panel(db_, R"sql(
        UPDATE panel_settings SET x = ?1, y = ?2, topmost = ?3, locked = ?4,
            hover_reveal = ?5, dark_text = ?6, font_family = ?7, show_due = ?8, width_percent = ?9,
            visible_rows = ?10, font_percent = ?11, title_percent = ?12, entry_percent = ?13
        WHERE id = 1
    )sql");
    return panel.ready() && panel.bind(1, next.x) && panel.bind(2, next.y) &&
           panel.bind(3, next.topmost) && panel.bind(4, next.locked) && panel.bind(5, next.hover) &&
           panel.bind(6, next.darkText) && panel.bind(7, next.fontFamily) && panel.bind(8, next.showDue) &&
           panel.bind(9, next.widthPercent) && panel.bind(10, next.rows) &&
           panel.bind(11, next.fontPercent) && panel.bind(12, next.titlePercent) &&
           panel.bind(13, next.entryPercent) && panel.done();
}

bool Storage::add(Task& task) const {
    Statement insert(db_, R"sql(
        INSERT INTO tasks (title, status, sort_order, completed_at, trashed_at, prior_status, due_date)
        VALUES (?1, ?2, (SELECT coalesce(max(sort_order), 0) + 1 FROM tasks),
                CASE WHEN ?2 = 1 OR (?2 = 2 AND ?3 = 1) THEN unixepoch() END,
                CASE WHEN ?2 = 2 THEN unixepoch() END, CASE WHEN ?2 = 2 THEN ?3 END, nullif(?4, 0))
    )sql");
    if (!insert.ready() || !insert.bind(1, task.text) ||
        !insert.bind(2, static_cast<int>(task.stage)) ||
        !insert.bind(3, static_cast<int>(task.restoreTo)) || !insert.bind(4, task.dueDate) || !insert.done()) return false;
    task.id = sqlite3_last_insert_rowid(db_);
    return true;
}

bool Storage::setStage(std::int64_t id, Stage stage) const {
    Statement change(db_, R"sql(
        UPDATE tasks SET status = ?2, updated_at = unixepoch(),
            sort_order = (SELECT coalesce(max(sort_order), 0) + 1 FROM tasks),
            completed_at = CASE WHEN ?2 = 1 THEN coalesce(completed_at, unixepoch())
                                WHEN ?2 = 2 THEN completed_at END,
            trashed_at = CASE WHEN ?2 = 2 THEN unixepoch() END,
            prior_status = CASE WHEN ?2 = 2 THEN status END
        WHERE id = ?1 AND status <> ?2
    )sql");
    return change.ready() && change.bind(1, id) && change.bind(2, static_cast<int>(stage)) &&
           change.done() && sqlite3_changes(db_) == 1;
}

bool Storage::erase(std::int64_t id) const {
    Statement remove(db_, "DELETE FROM tasks WHERE id = ?1 AND status = 2");
    return remove.ready() && remove.bind(1, id) && remove.done() && sqlite3_changes(db_) == 1;
}

bool Storage::emptyTrash() const {
    return execute(db_, "DELETE FROM tasks WHERE status = 2");
}
