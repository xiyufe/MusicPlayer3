// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- the `settings` table (docs/DATA_MODEL.md 2.8).
//
// Values are JSON scalars in a TEXT column rather than typed columns: the key
// set grows every release, and a schema migration per new toggle is not worth
// it.  Only scalars are supported -- anything structured belongs in its own
// table (music folders do: see library_folders.h).
//
// `scope` says whether a row may travel between devices once sync exists.
// Nothing syncs today, so the column is written but not yet read; it is filled
// in now because a row without it cannot be classified later without guessing.
//
// `updated_by` is this device's id.  It exists to break timestamp ties during
// sync, and it is NOT NULL, so writing a setting requires the device id --
// which is why SettingsStore owns `meta.device_id` creation.

#ifndef MP3_SETTINGS_H_
#define MP3_SETTINGS_H_

#include <cstdint>
#include <memory>
#include <string>

#include "mp3/core.h"

namespace mp3 {

/// Whether a setting is per-device or shared across devices (once sync exists).
enum class SettingScope {
    Shared,  ///< theme, language, EQ curve, volume, playback mode
    Device,  ///< output device, buffer size, output mode, window geometry
};

class MP3_API SettingsStore {
public:
    SettingsStore();
    ~SettingsStore();

    SettingsStore(const SettingsStore&) = delete;
    SettingsStore& operator=(const SettingsStore&) = delete;

    Status open(const std::string& db_path);
    void close();
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] std::string db_path() const;

    /// This device's stable id, created on first use and then never changed.
    ///
    /// Empty only when the store is closed.  Cached after the first call, so
    /// repeated reads do not hit the database.
    [[nodiscard]] const std::string& device_id() const;

    /// Typed reads.  A missing row is not an error: `out` is set to
    /// `default_value` and the status is success.  A row whose stored value is
    /// the wrong JSON type is reported as InvalidArgument rather than silently
    /// falling back, because that means the writer and reader disagree.
    Status get_bool(const std::string& key, bool default_value, bool& out) const;
    Status get_int(const std::string& key, std::int64_t default_value, std::int64_t& out) const;
    Status get_string(const std::string& key, const std::string& default_value,
                      std::string& out) const;

    Status set_bool(const std::string& key, bool value, SettingScope scope);
    Status set_int(const std::string& key, std::int64_t value, SettingScope scope);
    Status set_string(const std::string& key, const std::string& value, SettingScope scope);

    /// Drop the row entirely.  Callers that need a default to win should
    /// prefer writing the default: a removed key is indistinguishable from a
    /// key that was never set, which is the intent here.
    Status remove(const std::string& key);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Minimal JSON scalar encoding, exposed because tests and the QML bridge both
/// want to see exactly what lands in the column.
std::string settings_encode_bool(bool value);
std::string settings_encode_int(std::int64_t value);
std::string settings_encode_string(const std::string& value);

}  // namespace mp3

#endif  // MP3_SETTINGS_H_
