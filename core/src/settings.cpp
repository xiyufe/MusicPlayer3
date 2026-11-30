// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// SettingsStore implementation.  See the header for the storage rationale.

#include "mp3/settings.h"

#include <charconv>
#include <cstdio>
#include <string_view>
#include <utility>

#if defined(MP3_HAVE_SQLITE3) && MP3_HAVE_SQLITE3

#include <sqlite3.h>

#include <chrono>
#include <random>

#include "library_schema.h"
#include "sqlite_util.h"

namespace mp3 {

std::string settings_encode_bool(bool value) { return value ? "true" : "false"; }

std::string settings_encode_int(std::int64_t value) { return std::to_string(value); }

std::string settings_encode_string(const std::string& value)
{
    std::string out;
    out.reserve(value.size() + 2);
    out.push_back('"');
    for (const char c : value) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(c));
                    out += buffer;
                } else {
                    out.push_back(c);
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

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

const char* scope_name(SettingScope scope) noexcept
{
    return scope == SettingScope::Shared ? "shared" : "device";
}

/// A 32 hex digit random id.  Not RFC 4122 -- nothing consumes this as a UUID,
/// it only has to be stable per device and unlikely to collide between two
/// installations, which 128 random bits give.
std::string generate_device_id()
{
    std::random_device device;
    std::mt19937_64 engine(static_cast<std::mt19937_64::result_type>(device()) ^
                           static_cast<std::mt19937_64::result_type>(now_ms()));
    static constexpr char kHex[] = "0123456789abcdef";
    std::string id;
    id.reserve(32);
    for (int word = 0; word < 2; ++word) {
        std::uint64_t value = engine();
        for (int i = 0; i < 16; ++i) {
            id.push_back(kHex[value & 0xF]);
            value >>= 4;
        }
    }
    return id;
}

/// Reads one raw TEXT value.  Returns false when there is no row (not an error).
bool read_raw(sqlite3* db, const std::string& key, std::string& out, Status& status)
{
    detail::Stmt st(db, "SELECT value FROM settings WHERE key = ?1");
    if (!st.ok()) {
        status = detail::db_error(db, "prepare setting read");
        return false;
    }
    st.bind_text(1, key);
    const int rc = st.step();
    if (rc == SQLITE_DONE) {
        status = Status::success();
        return false;
    }
    if (rc != SQLITE_ROW) {
        status = detail::db_error(db, "read setting");
        return false;
    }
    out = st.text(0);
    status = Status::success();
    return true;
}

/// Strips JSON string quotes and undoes the escapes settings_encode_string()
/// writes.  Anything that is not a well-formed quoted string is rejected.
bool decode_json_string(std::string_view text, std::string& out)
{
    if (text.size() < 2 || text.front() != '"' || text.back() != '"') return false;
    out.clear();
    out.reserve(text.size() - 2);
    for (std::size_t i = 1; i + 1 < text.size(); ++i) {
        const char c = text[i];
        if (c != '\\') {
            out.push_back(c);
            continue;
        }
        if (i + 2 >= text.size()) return false;
        const char escape = text[++i];
        switch (escape) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'u':
                // Only the ASCII control range is ever written by the encoder;
                // a \u escape here means the row was written by something else,
                // and guessing an encoding for it is worse than failing.
                return false;
            default: return false;
        }
    }
    return true;
}

}  // namespace

struct SettingsStore::Impl {
    sqlite3* db = nullptr;
    std::string path;
    std::string device_id;

    ~Impl()
    {
        if (db != nullptr) sqlite3_close_v2(db);
    }
};

namespace {

Status write_value(sqlite3* db, const std::string& device_id, const std::string& key,
                   const std::string& encoded, SettingScope scope)
{
    // Upsert rather than read-then-write: one statement, so two writers cannot
    // interleave between the check and the store.
    detail::Stmt st(db,
                    "INSERT INTO settings(key, value, scope, updated_at, updated_by, deleted_at) "
                    "VALUES(?1, ?2, ?3, ?4, ?5, NULL) "
                    "ON CONFLICT(key) DO UPDATE SET value = excluded.value, "
                    "scope = excluded.scope, updated_at = excluded.updated_at, "
                    "updated_by = excluded.updated_by, deleted_at = NULL");
    if (!st.ok()) return detail::db_error(db, "prepare setting write");
    st.bind_text(1, key);
    st.bind_text(2, encoded);
    st.bind_text(3, scope_name(scope));
    st.bind_int64(4, now_ms());
    st.bind_text(5, device_id);
    if (st.step() != SQLITE_DONE) return detail::db_error(db, "write setting");
    return Status::success();
}

}  // namespace

SettingsStore::SettingsStore() : impl_(std::make_unique<Impl>()) {}

SettingsStore::~SettingsStore() = default;

Status SettingsStore::open(const std::string& db_path)
{
    close();
    if (db_path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "database path is empty");
    }

    sqlite3* db = nullptr;
    const int rc = sqlite3_open_v2(db_path.c_str(), &db,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        Status status = detail::db_error(db, "open settings database");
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

    // device_id: read it if present, otherwise mint one inside a transaction so
    // two processes racing on first launch cannot end up with two ids.
    const Status begin = exec_sql(db, "BEGIN IMMEDIATE");
    if (!begin) {
        close();
        return begin;
    }
    auto rollback = [this, db](Status status) {
        exec_sql(db, "ROLLBACK");
        return status;
    };

    {
        detail::Stmt st(db, "SELECT value FROM meta WHERE key = 'device_id'");
        if (!st.ok()) return rollback(detail::db_error(db, "prepare device id read"));
        const int step_rc = st.step();
        if (step_rc == SQLITE_ROW) {
            impl_->device_id = st.text(0);
        } else if (step_rc != SQLITE_DONE) {
            return rollback(detail::db_error(db, "read device id"));
        }
    }

    if (impl_->device_id.empty()) {
        impl_->device_id = generate_device_id();
        detail::Stmt st(db, "INSERT INTO meta(key, value) VALUES('device_id', ?1)");
        if (!st.ok()) return rollback(detail::db_error(db, "prepare device id write"));
        st.bind_text(1, impl_->device_id);
        if (st.step() != SQLITE_DONE) return rollback(detail::db_error(db, "write device id"));
    }

    {
        // schema_version is informational until there is a migration to run;
        // writing it now means the first migration has something to compare.
        detail::Stmt st(db, "INSERT OR IGNORE INTO meta(key, value) VALUES('schema_version', '1')");
        if (!st.ok()) return rollback(detail::db_error(db, "prepare schema version"));
        if (st.step() != SQLITE_DONE) return rollback(detail::db_error(db, "write schema version"));
    }

    const Status commit = exec_sql(db, "COMMIT");
    if (!commit) return rollback(commit);
    return Status::success();
}

void SettingsStore::close()
{
    if (impl_->db != nullptr) {
        sqlite3_close_v2(impl_->db);
        impl_->db = nullptr;
    }
    impl_->path.clear();
    impl_->device_id.clear();
}

bool SettingsStore::is_open() const noexcept { return impl_->db != nullptr; }

std::string SettingsStore::db_path() const { return impl_->path; }

const std::string& SettingsStore::device_id() const { return impl_->device_id; }

Status SettingsStore::get_bool(const std::string& key, bool default_value, bool& out) const
{
    out = default_value;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "settings are not open");
    }
    std::string raw;
    Status status = Status::success();
    if (!read_raw(impl_->db, key, raw, status)) return status;
    if (raw == "true") {
        out = true;
    } else if (raw == "false") {
        out = false;
    } else {
        return make_error(ErrorCode::InvalidArgument,
                          "setting '" + key + "' is not a JSON bool: " + raw);
    }
    return Status::success();
}

Status SettingsStore::get_int(const std::string& key, std::int64_t default_value,
                              std::int64_t& out) const
{
    out = default_value;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "settings are not open");
    }
    std::string raw;
    Status status = Status::success();
    if (!read_raw(impl_->db, key, raw, status)) return status;

    // std::from_chars rather than stoll: it rejects trailing garbage, which is
    // the difference between "this is a number" and "this starts like one".
    std::int64_t value = 0;
    const char* begin = raw.data();
    const char* end = begin + raw.size();
    const auto parsed = std::from_chars(begin, end, value);
    if (parsed.ec != std::errc() || parsed.ptr != end) {
        return make_error(ErrorCode::InvalidArgument,
                          "setting '" + key + "' is not a JSON number: " + raw);
    }
    out = value;
    return Status::success();
}

Status SettingsStore::get_string(const std::string& key, const std::string& default_value,
                                 std::string& out) const
{
    out = default_value;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "settings are not open");
    }
    std::string raw;
    Status status = Status::success();
    if (!read_raw(impl_->db, key, raw, status)) return status;
    std::string decoded;
    if (!decode_json_string(raw, decoded)) {
        return make_error(ErrorCode::InvalidArgument,
                          "setting '" + key + "' is not a JSON string: " + raw);
    }
    out = std::move(decoded);
    return Status::success();
}

Status SettingsStore::set_bool(const std::string& key, bool value, SettingScope scope)
{
    if (impl_->db == nullptr) return make_error(ErrorCode::InvalidState, "settings are not open");
    return write_value(impl_->db, impl_->device_id, key, settings_encode_bool(value), scope);
}

Status SettingsStore::set_int(const std::string& key, std::int64_t value, SettingScope scope)
{
    if (impl_->db == nullptr) return make_error(ErrorCode::InvalidState, "settings are not open");
    return write_value(impl_->db, impl_->device_id, key, settings_encode_int(value), scope);
}

Status SettingsStore::set_string(const std::string& key, const std::string& value,
                                 SettingScope scope)
{
    if (impl_->db == nullptr) return make_error(ErrorCode::InvalidState, "settings are not open");
    return write_value(impl_->db, impl_->device_id, key, settings_encode_string(value), scope);
}

Status SettingsStore::remove(const std::string& key)
{
    if (impl_->db == nullptr) return make_error(ErrorCode::InvalidState, "settings are not open");
    detail::Stmt st(impl_->db, "DELETE FROM settings WHERE key = ?1");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare setting delete");
    st.bind_text(1, key);
    if (st.step() != SQLITE_DONE) return detail::db_error(impl_->db, "delete setting");
    return Status::success();
}

}  // namespace mp3

#else  // !MP3_HAVE_SQLITE3

namespace mp3 {

std::string settings_encode_bool(bool value) { return value ? "true" : "false"; }

std::string settings_encode_int(std::int64_t value) { return std::to_string(value); }

std::string settings_encode_string(const std::string& value) { return "\"" + value + "\""; }

struct SettingsStore::Impl {
    std::string path;
};

SettingsStore::SettingsStore() : impl_(std::make_unique<Impl>()) {}

SettingsStore::~SettingsStore() = default;

Status SettingsStore::open(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

void SettingsStore::close() {}

bool SettingsStore::is_open() const noexcept { return false; }

std::string SettingsStore::db_path() const { return {}; }

const std::string& SettingsStore::device_id() const
{
    static const std::string empty;
    return empty;
}

Status SettingsStore::get_bool(const std::string&, bool default_value, bool& out) const
{
    out = default_value;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status SettingsStore::get_int(const std::string&, std::int64_t default_value,
                              std::int64_t& out) const
{
    out = default_value;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status SettingsStore::get_string(const std::string&, const std::string& default_value,
                                 std::string& out) const
{
    out = default_value;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status SettingsStore::set_bool(const std::string&, bool, SettingScope)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status SettingsStore::set_int(const std::string&, std::int64_t, SettingScope)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status SettingsStore::set_string(const std::string&, const std::string&, SettingScope)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status SettingsStore::remove(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

}  // namespace mp3

#endif  // MP3_HAVE_SQLITE3
