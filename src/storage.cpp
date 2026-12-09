#include "storage.h"

#include <fstream>
#include <limits>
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

std::string encode(const std::wstring& text) {
    const int length = static_cast<int>(text.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
    std::string result(bytes, '\0');
    if (bytes) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, result.data(), bytes, nullptr, nullptr);
    return result;
}

bool line(std::istream& input, std::string& value) {
    if (!std::getline(input, value)) return false;
    if (!value.empty() && value.back() == '\r') value.pop_back();
    return true;
}
}

Storage::Storage(const fs::path& folder)
    : data_(folder / L"todo.tsv"), temp_(folder / L"todo.tmp"), lockPath_(folder / L"todo.lock") {}

Storage::~Storage() {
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

bool Storage::load(State& state) const {
    const DWORD attrs = GetFileAttributesW(data_.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND;

    std::ifstream file(data_, std::ios::binary);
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

bool Storage::save(const State& state) const {
    std::ostringstream output;
    const unsigned flags = (state.topmost ? 1 : 0) | (state.locked ? 2 : 0) |
                           (state.hover ? 4 : 0) | (state.darkText ? 8 : 0);
    output << signature << '\n' << state.x << '\t' << state.y << '\t' << flags;
    if (!state.fontFamily.empty()) {
        const auto family = encode(state.fontFamily);
        if (family.empty()) return false;
        output << '\t' << family;
    }
    output << '\n';
    for (const auto& task : state.tasks) {
        auto encoded = encode(task.text);
        if (encoded.empty()) return false;
        output << static_cast<int>(task.stage) << '\t' << encoded << '\n';
    }
    const std::string bytes = output.str();
    if (bytes.size() > std::numeric_limits<DWORD>::max()) return false;
    const DWORD length = static_cast<DWORD>(bytes.size());

    HANDLE file = CreateFileW(temp_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;

    DWORD written = 0;
    const bool flushed = WriteFile(file, bytes.data(), length, &written, nullptr) &&
                         written == length && FlushFileBuffers(file);
    CloseHandle(file);
    if (flushed && MoveFileExW(temp_.c_str(), data_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    DeleteFileW(temp_.c_str());
    return false;
}
