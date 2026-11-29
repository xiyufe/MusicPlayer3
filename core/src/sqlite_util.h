// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- small SQLite helpers shared by the stores (private).
//
// `playlist.cpp` and `play_queue_store.cpp` each carry their own copy of this
// class, written before this header existed.  New code uses the shared one;
// folding the two older copies in is a mechanical cleanup left for later so
// that this header does not arrive together with an unrelated refactor.

#ifndef MP3_SRC_SQLITE_UTIL_H_
#define MP3_SRC_SQLITE_UTIL_H_

#include <sqlite3.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "mp3/core.h"

namespace mp3::detail {

/// Turn the last SQLite failure into an IoError carrying the engine's message.
inline Status db_error(sqlite3* db, std::string_view what)
{
    std::string message(what);
    message += ": ";
    message += db != nullptr ? sqlite3_errmsg(db) : "no database";
    return make_error(ErrorCode::IoError, std::move(message));
}

/// RAII wrapper around sqlite3_stmt, prepared per call.
///
/// Preparing per call rather than caching: these statements run on user actions
/// (a click, a drop, a file being added), not in a loop, and a prepare costs a
/// few microseconds -- far less than the bookkeeping a cache would need to stay
/// correct across renames and schema upgrades.
class Stmt {
public:
    Stmt(sqlite3* db, const char* sql) : db_(db)
    {
        if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK) {
            stmt_ = nullptr;
        }
    }

    ~Stmt()
    {
        if (stmt_ != nullptr) sqlite3_finalize(stmt_);
    }

    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;

    [[nodiscard]] bool ok() const noexcept { return stmt_ != nullptr; }
    [[nodiscard]] sqlite3_stmt* get() const noexcept { return stmt_; }

    void reset()
    {
        sqlite3_reset(stmt_);
        sqlite3_clear_bindings(stmt_);
    }

    void bind_text(int index, const std::string& value)
    {
        sqlite3_bind_text(stmt_, index, value.c_str(), static_cast<int>(value.size()),
                          SQLITE_TRANSIENT);
    }

    void bind_int64(int index, std::int64_t value) { sqlite3_bind_int64(stmt_, index, value); }

    void bind_null(int index) { sqlite3_bind_null(stmt_, index); }

    [[nodiscard]] int step() { return sqlite3_step(stmt_); }

    [[nodiscard]] std::string text(int column) const
    {
        const auto* bytes = sqlite3_column_text(stmt_, column);
        if (bytes == nullptr) return {};
        return std::string(reinterpret_cast<const char*>(bytes),
                           static_cast<std::size_t>(sqlite3_column_bytes(stmt_, column)));
    }

    [[nodiscard]] std::int64_t int64(int column) const
    {
        return sqlite3_column_int64(stmt_, column);
    }

    [[nodiscard]] bool is_null(int column) const
    {
        return sqlite3_column_type(stmt_, column) == SQLITE_NULL;
    }

private:
    sqlite3* db_ = nullptr;
    sqlite3_stmt* stmt_ = nullptr;
};

}  // namespace mp3::detail

#endif  // MP3_SRC_SQLITE_UTIL_H_
