// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// LibraryFolderStore / LibraryFolderRules implementation.  See the header for
// why only explicit nodes are stored and how the tri-state falls out of that.

#include "mp3/library_folders.h"

#include <algorithm>
#include <cstddef>

#if defined(MP3_HAVE_SQLITE3) && MP3_HAVE_SQLITE3

#include <sqlite3.h>

#include <chrono>
#include <utility>

#include "library_schema.h"
#include "sqlite_util.h"

namespace mp3 {
namespace {

std::int64_t now_ms() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

Status exec_sql(sqlite3* db, const char* sql)
{
    char* err = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
        std::string message = (err != nullptr) ? err : "unknown error";
        sqlite3_free(err);
        return make_error(ErrorCode::IoError, std::move(message));
    }
    return Status::success();
}

bool is_ascii_upper(char c) noexcept { return c >= 'A' && c <= 'Z'; }

char ascii_lower(char c) noexcept
{
    return is_ascii_upper(c) ? static_cast<char>(c - 'A' + 'a') : c;
}

/// True when `path_key` sits strictly inside `ancestor_key` (both already
/// normalised and lowercased).
bool key_is_descendant(std::string_view path_key, std::string_view ancestor_key) noexcept
{
    if (path_key.size() <= ancestor_key.size()) return false;
    if (path_key.compare(0, ancestor_key.size(), ancestor_key) != 0) return false;
    // "D:" must not match "D:/Music" as a sibling of "D:/Movie": the character
    // after the prefix has to be a separator.
    if (ancestor_key == "/") return true;
    return path_key[ancestor_key.size()] == '/';
}

}  // namespace

std::string normalize_folder_path(std::string_view path)
{
    std::string out;
    out.reserve(path.size());
    for (const char raw : path) {
        const char c = (raw == '\\') ? '/' : raw;
        if (c == '/' && !out.empty() && out.back() == '/') continue;
        out.push_back(c);
    }
    // Drop a trailing separator so "D:/Music/" and "D:/Music" are one node.
    // The root "/" is the one case where the separator *is* the path.
    while (out.size() > 1 && out.back() == '/') out.pop_back();
    return out;
}

std::string folder_path_key(std::string_view path)
{
    std::string key = normalize_folder_path(path);
    for (char& c : key) c = ascii_lower(c);
    return key;
}

bool folder_is_descendant(std::string_view path, std::string_view ancestor)
{
    return key_is_descendant(folder_path_key(path), folder_path_key(ancestor));
}

// ---------------------------------------------------------------------------
// LibraryFolderRules
// ---------------------------------------------------------------------------

void LibraryFolderRules::reset(std::vector<LibraryFolder> nodes)
{
    nodes_ = std::move(nodes);
    keys_.clear();
    keys_.reserve(nodes_.size());
    for (const LibraryFolder& node : nodes_) keys_.push_back(folder_path_key(node.path));

    // Longest key first, so the first prefix hit is the nearest ancestor.
    // Indices are carried along because nodes_ and keys_ must stay paired.
    std::vector<std::size_t> order(nodes_.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b) {
        return keys_[a].size() > keys_[b].size();
    });

    std::vector<LibraryFolder> sorted_nodes;
    std::vector<std::string> sorted_keys;
    sorted_nodes.reserve(order.size());
    sorted_keys.reserve(order.size());
    for (const std::size_t index : order) {
        sorted_nodes.push_back(std::move(nodes_[index]));
        sorted_keys.push_back(std::move(keys_[index]));
    }
    nodes_ = std::move(sorted_nodes);
    keys_ = std::move(sorted_keys);
}

bool LibraryFolderRules::is_checked(std::string_view path) const
{
    const std::string key = folder_path_key(path);
    for (std::size_t i = 0; i < keys_.size(); ++i) {
        if (keys_[i] == key) return nodes_[i].checked;
        if (key_is_descendant(key, keys_[i])) return nodes_[i].checked;
    }
    return false;
}

FolderCheckState LibraryFolderRules::state_of(std::string_view path) const
{
    const bool effective = is_checked(path);
    const std::string key = folder_path_key(path);
    for (std::size_t i = 0; i < keys_.size(); ++i) {
        if (!key_is_descendant(keys_[i], key)) continue;
        if (nodes_[i].checked != effective) return FolderCheckState::Partial;
    }
    return effective ? FolderCheckState::Checked : FolderCheckState::Unchecked;
}

// ---------------------------------------------------------------------------
// LibraryFolderStore
// ---------------------------------------------------------------------------

struct LibraryFolderStore::Impl {
    sqlite3* db = nullptr;
    std::string path;

    ~Impl()
    {
        if (db != nullptr) sqlite3_close_v2(db);
    }
};

LibraryFolderStore::LibraryFolderStore() : impl_(std::make_unique<Impl>()) {}

LibraryFolderStore::~LibraryFolderStore() = default;

Status LibraryFolderStore::open(const std::string& db_path)
{
    close();
    if (db_path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "database path is empty");
    }

    sqlite3* db = nullptr;
    const int rc = sqlite3_open_v2(db_path.c_str(), &db,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        Status status = detail::db_error(db, "open library database");
        if (db != nullptr) sqlite3_close_v2(db);
        return status;
    }

    impl_->db = db;
    impl_->path = db_path;
    sqlite3_busy_timeout(db, 2000);

    const Status schema = exec_sql(db, detail::kLibrarySchema);
    if (!schema) {
        close();
        return schema;
    }
    return Status::success();
}

void LibraryFolderStore::close()
{
    if (impl_->db != nullptr) {
        sqlite3_close_v2(impl_->db);
        impl_->db = nullptr;
    }
    impl_->path.clear();
}

bool LibraryFolderStore::is_open() const noexcept { return impl_->db != nullptr; }

std::string LibraryFolderStore::db_path() const { return impl_->path; }

Status LibraryFolderStore::load(std::vector<LibraryFolder>& out) const
{
    out.clear();
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    detail::Stmt st(impl_->db, "SELECT path, checked FROM library_folders ORDER BY path");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare folder load");
    for (;;) {
        const int rc = st.step();
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) return detail::db_error(impl_->db, "read folder row");
        LibraryFolder node;
        node.path = st.text(0);
        node.checked = st.int64(1) != 0;
        out.push_back(std::move(node));
    }
    return Status::success();
}

Status LibraryFolderStore::set_checked(const std::string& path, bool checked)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }
    const std::string normalised = normalize_folder_path(path);
    if (normalised.empty()) {
        return make_error(ErrorCode::InvalidArgument, "folder path is empty");
    }
    const std::string key = folder_path_key(normalised);

    const Status begin = exec_sql(impl_->db, "BEGIN IMMEDIATE");
    if (!begin) return begin;
    auto rollback = [this](Status status) {
        exec_sql(impl_->db, "ROLLBACK");
        return status;
    };

    // Every explicit node strictly below this one is now covered by this
    // decision, so it goes away.  Collect first: the DELETE runs while the
    // cursor above is still open otherwise.
    std::vector<std::string> below;
    {
        detail::Stmt st(impl_->db, "SELECT path FROM library_folders");
        if (!st.ok()) return rollback(detail::db_error(impl_->db, "prepare descendant scan"));
        for (;;) {
            const int rc = st.step();
            if (rc == SQLITE_DONE) break;
            if (rc != SQLITE_ROW) return rollback(detail::db_error(impl_->db, "read folder row"));
            std::string candidate = st.text(0);
            if (key_is_descendant(folder_path_key(candidate), key)) {
                below.push_back(std::move(candidate));
            }
        }
    }

    for (const std::string& candidate : below) {
        detail::Stmt del(impl_->db, "DELETE FROM library_folders WHERE path = ?1");
        if (!del.ok()) return rollback(detail::db_error(impl_->db, "prepare descendant delete"));
        del.bind_text(1, candidate);
        if (del.step() != SQLITE_DONE) {
            return rollback(detail::db_error(impl_->db, "delete descendant"));
        }
    }

    // Case-insensitive upsert: the primary key is case-sensitive, so a folder
    // that differs only in case has to be found here or it becomes a second row.
    std::string existing;
    {
        detail::Stmt st(impl_->db, "SELECT path FROM library_folders");
        if (!st.ok()) return rollback(detail::db_error(impl_->db, "prepare folder match"));
        for (;;) {
            const int rc = st.step();
            if (rc == SQLITE_DONE) break;
            if (rc != SQLITE_ROW) return rollback(detail::db_error(impl_->db, "read folder row"));
            std::string candidate = st.text(0);
            if (folder_path_key(candidate) == key) {
                existing = std::move(candidate);
                break;
            }
        }
    }

    if (!existing.empty()) {
        detail::Stmt upd(impl_->db, "UPDATE library_folders SET checked = ?1 WHERE path = ?2");
        if (!upd.ok()) return rollback(detail::db_error(impl_->db, "prepare folder update"));
        upd.bind_int64(1, checked ? 1 : 0);
        upd.bind_text(2, existing);
        if (upd.step() != SQLITE_DONE) return rollback(detail::db_error(impl_->db, "update folder"));
    } else {
        detail::Stmt ins(impl_->db,
                         "INSERT INTO library_folders(path, checked, added_at) VALUES(?1, ?2, ?3)");
        if (!ins.ok()) return rollback(detail::db_error(impl_->db, "prepare folder insert"));
        ins.bind_text(1, normalised);
        ins.bind_int64(2, checked ? 1 : 0);
        ins.bind_int64(3, now_ms());
        if (ins.step() != SQLITE_DONE) return rollback(detail::db_error(impl_->db, "insert folder"));
    }

    const Status commit = exec_sql(impl_->db, "COMMIT");
    if (!commit) return rollback(commit);
    return Status::success();
}

Status LibraryFolderStore::clear(const std::string& path)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }
    const std::string key = folder_path_key(path);
    if (key.empty()) {
        return make_error(ErrorCode::InvalidArgument, "folder path is empty");
    }

    std::string existing;
    {
        detail::Stmt st(impl_->db, "SELECT path FROM library_folders");
        if (!st.ok()) return detail::db_error(impl_->db, "prepare folder match");
        for (;;) {
            const int rc = st.step();
            if (rc == SQLITE_DONE) break;
            if (rc != SQLITE_ROW) return detail::db_error(impl_->db, "read folder row");
            std::string candidate = st.text(0);
            if (folder_path_key(candidate) == key) {
                existing = std::move(candidate);
                break;
            }
        }
    }
    if (existing.empty()) {
        return make_error(ErrorCode::NotFound, "folder is not explicitly set: " + path);
    }

    detail::Stmt del(impl_->db, "DELETE FROM library_folders WHERE path = ?1");
    if (!del.ok()) return detail::db_error(impl_->db, "prepare folder delete");
    del.bind_text(1, existing);
    if (del.step() != SQLITE_DONE) return detail::db_error(impl_->db, "delete folder");
    return Status::success();
}

}  // namespace mp3

#else  // !MP3_HAVE_SQLITE3

namespace mp3 {

/// Still defined so the header's `std::unique_ptr<Impl>` has a complete type to
/// destroy; it holds nothing without SQLite.
struct LibraryFolderStore::Impl {};

std::string normalize_folder_path(std::string_view path)
{
    std::string out;
    out.reserve(path.size());
    for (const char raw : path) {
        const char c = (raw == '\\') ? '/' : raw;
        if (c == '/' && !out.empty() && out.back() == '/') continue;
        out.push_back(c);
    }
    while (out.size() > 1 && out.back() == '/') out.pop_back();
    return out;
}

std::string folder_path_key(std::string_view path)
{
    std::string key = normalize_folder_path(path);
    for (char& c : key) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return key;
}

bool folder_is_descendant(std::string_view path, std::string_view ancestor)
{
    const std::string p = folder_path_key(path);
    const std::string a = folder_path_key(ancestor);
    if (p.size() <= a.size()) return false;
    if (p.compare(0, a.size(), a) != 0) return false;
    if (a == "/") return true;
    return p[a.size()] == '/';
}

void LibraryFolderRules::reset(std::vector<LibraryFolder> nodes) { nodes_ = std::move(nodes); }

bool LibraryFolderRules::is_checked(std::string_view) const { return false; }

FolderCheckState LibraryFolderRules::state_of(std::string_view) const
{
    return FolderCheckState::Unchecked;
}

LibraryFolderStore::LibraryFolderStore() = default;

LibraryFolderStore::~LibraryFolderStore() = default;

Status LibraryFolderStore::open(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

void LibraryFolderStore::close() {}

bool LibraryFolderStore::is_open() const noexcept { return false; }

std::string LibraryFolderStore::db_path() const { return {}; }

Status LibraryFolderStore::load(std::vector<LibraryFolder>& out) const
{
    out.clear();
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryFolderStore::set_checked(const std::string&, bool)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryFolderStore::clear(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

}  // namespace mp3

#endif  // MP3_HAVE_SQLITE3
