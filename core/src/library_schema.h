// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// The library half of docs/DATA_MODEL.md (sections 2.2-2.6), as one SQL text.
//
// It lives in a header rather than inside library.cpp because all three stores
// (library, playlists, queue) share one database file, and two of them need the
// library tables: playlist entries display their tags by joining `tracks`, and
// both resolve a path through `track_files`.  Every store runs this text on
// open, so whichever one opens the file first leaves a complete database and no
// store depends on being opened after another.
//
// Every statement is `IF NOT EXISTS` for the same reason.  There is no migration
// step: v0.2 had no library at all, so there is nothing older to upgrade.
//
// Deliberate omission: no `updated_at` / `updated_by` / `deleted_at` columns.
// The library does not sync (docs/DATA_MODEL.md 8), so they would be written and
// never read.

#ifndef MP3_LIBRARY_SCHEMA_H_
#define MP3_LIBRARY_SCHEMA_H_

namespace mp3::detail {

inline constexpr const char* kLibrarySchema = R"SQL(
PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;
-- Statement journals (needed by any DELETE whose foreign key actions can
-- fail halfway) go to the temp directory by default.  On a machine where
-- %TEMP% is not writable -- a locked-down profile, a sandbox, a full disk --
-- that turns into "unable to open database file" on a plain DELETE.  Keeping
-- them in memory costs a few pages for the size of transaction this app runs
-- and removes the failure mode entirely.
PRAGMA temp_store = MEMORY;

CREATE TABLE IF NOT EXISTS artists (
    id         INTEGER PRIMARY KEY,
    name       TEXT    NOT NULL,
    name_norm  TEXT    NOT NULL,
    pinyin_key TEXT
);
CREATE UNIQUE INDEX IF NOT EXISTS idx_artists_norm ON artists(name_norm);
CREATE INDEX IF NOT EXISTS idx_artists_pinyin
    ON artists(pinyin_key) WHERE pinyin_key IS NOT NULL;

CREATE TABLE IF NOT EXISTS albums (
    id              INTEGER PRIMARY KEY,
    title           TEXT    NOT NULL,
    title_norm      TEXT    NOT NULL,
    album_artist_id INTEGER REFERENCES artists(id) ON DELETE SET NULL,
    year            INTEGER,
    release_type    TEXT,
    pinyin_key      TEXT
);
CREATE UNIQUE INDEX IF NOT EXISTS idx_albums_norm
    ON albums(title_norm, IFNULL(album_artist_id, -1));
CREATE INDEX IF NOT EXISTS idx_albums_pinyin
    ON albums(pinyin_key) WHERE pinyin_key IS NOT NULL;

CREATE TABLE IF NOT EXISTS tracks (
    id                INTEGER PRIMARY KEY,
    fingerprint       TEXT    NOT NULL UNIQUE,
    work_key          TEXT,
    album_id          INTEGER REFERENCES albums(id)  ON DELETE SET NULL,
    primary_artist_id INTEGER REFERENCES artists(id) ON DELETE SET NULL,
    title             TEXT    NOT NULL,
    title_norm        TEXT    NOT NULL,
    track_no          INTEGER,
    disc_no           INTEGER,
    duration_ms       INTEGER NOT NULL,
    year              INTEGER,
    genre             TEXT,
    codec             TEXT,
    sample_rate       INTEGER,
    channels          INTEGER,
    bitrate           INTEGER,
    has_local_file    INTEGER NOT NULL DEFAULT 0,
    added_at          INTEGER NOT NULL,
    -- Pinyin reading of `title`, NUL-separated one syllable per character, or
    -- NULL when the title has no Han characters (docs/DATA_MODEL.md 3.2: text
    -- columns sort by pinyin, and a title is a text column).  Filled at insert
    -- time; a database from before this column existed is backfilled once in
    -- LibraryStore::open().
    pinyin_key        TEXT
);
CREATE INDEX IF NOT EXISTS idx_tracks_album  ON tracks(album_id);
CREATE INDEX IF NOT EXISTS idx_tracks_artist ON tracks(primary_artist_id);
CREATE INDEX IF NOT EXISTS idx_tracks_added  ON tracks(added_at DESC);
CREATE INDEX IF NOT EXISTS idx_tracks_missing ON tracks(has_local_file);
CREATE INDEX IF NOT EXISTS idx_tracks_workkey
    ON tracks(work_key) WHERE work_key IS NOT NULL;

CREATE TABLE IF NOT EXISTS track_files (
    id             INTEGER PRIMARY KEY,
    track_id       INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
    file_path      TEXT    NOT NULL UNIQUE,
    folder_path    TEXT    NOT NULL,
    file_name      TEXT    NOT NULL,
    file_size      INTEGER NOT NULL,
    file_mtime     INTEGER NOT NULL,
    present        INTEGER NOT NULL DEFAULT 1,
    added_at       INTEGER NOT NULL,
    fp_size        INTEGER,
    fp_mtime       INTEGER,
    fp_verified_at INTEGER
);
CREATE INDEX IF NOT EXISTS idx_files_track  ON track_files(track_id);
CREATE INDEX IF NOT EXISTS idx_files_folder
    ON track_files(folder_path, file_name) WHERE present = 1;
CREATE INDEX IF NOT EXISTS idx_files_absent
    ON track_files(file_size, file_mtime) WHERE present = 0;


CREATE TABLE IF NOT EXISTS track_artists (
    track_id  INTEGER NOT NULL REFERENCES tracks(id)  ON DELETE CASCADE,
    artist_id INTEGER NOT NULL REFERENCES artists(id) ON DELETE CASCADE,
    role      TEXT    NOT NULL DEFAULT 'main',
    position  INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (track_id, artist_id, role)
);

CREATE TABLE IF NOT EXISTS tracks_search (
    track_id    INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
    title_norm  TEXT NOT NULL,
    artist_norm TEXT NOT NULL,
    album_norm  TEXT NOT NULL
);

-- Star ratings (docs/DATA_MODEL.md 2.14).  Keyed by fingerprint rather than
-- track id so a file that is re-registered (moved, re-tagged, its `tracks` row
-- rebuilt) keeps its rating.  `rating` is 0-5 with 0 meaning "explicitly
-- cleared": a row exists only once the user has rated, so absence and a zero
-- row both read as unrated and the UI never has to care which it found.
CREATE TABLE IF NOT EXISTS track_ratings (
    id         INTEGER PRIMARY KEY,
    fingerprint TEXT   NOT NULL UNIQUE,
    rating     INTEGER NOT NULL,
    updated_at INTEGER NOT NULL,
    updated_by TEXT    NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_ratings_sync ON track_ratings(updated_at);

-- Key/value metadata: schema version and this machine's device id
-- (docs/DATA_MODEL.md 2.1).  `device_id` is written by SettingsStore the first
-- time it opens the file and never changes afterwards.
CREATE TABLE IF NOT EXISTS meta (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);

-- Settings (docs/DATA_MODEL.md 2.8).  `value` is a JSON scalar; `scope` decides
-- whether a setting may be pushed to another device once sync exists.
--
-- `updated_by` holds this machine's `meta.device_id` because it is NOT NULL and
-- is the deterministic tie-breaker for last-write-wins.  `deleted_at` stays NULL
-- until settings sync lands (T-E*): without sync there is no peer that could
-- have missed a deletion, so a tombstone would be a row nobody reads.
CREATE TABLE IF NOT EXISTS settings (
    key        TEXT PRIMARY KEY,
    value      TEXT NOT NULL,
    scope      TEXT NOT NULL DEFAULT 'shared',
    updated_at INTEGER NOT NULL,
    updated_by TEXT    NOT NULL,
    deleted_at INTEGER
);

-- Explicitly set music folders (docs/DATA_MODEL.md 2.8.1.1).  Only nodes the
-- user touched have a row; a directory's effective state is the nearest
-- explicit ancestor's `checked`, so the table stays proportional to user
-- actions rather than to tree size.
--
-- The primary key is case-sensitive, so LibraryFolderStore does its own
-- case-insensitive lookup before writing (docs/DATA_MODEL.md 2.8.1.1: Windows
-- paths compare case-insensitively).  Two nodes differing only in case cannot
-- both be inserted because every write goes through that lookup.
CREATE TABLE IF NOT EXISTS library_folders (
    path     TEXT PRIMARY KEY,
    checked  INTEGER NOT NULL,
    added_at INTEGER NOT NULL
);

-- Playback history (docs/DATA_MODEL.md 2.10).  Detail rows, one per play.
--
-- `track_fingerprint` rather than a track id: the library is not synced, so two
-- devices have no shared track identity, but the fingerprint is a *function* of
-- the audio bytes and both sides compute the same value.  `work_key` is the
-- aggregation key and is frozen at write time for the same reason `counted` is.
--
-- The three snapshot columns exist because a merged record may name a file this
-- machine does not have: joining on the fingerprint alone would drop the row.
-- Statistics prefer the live track and fall back to the snapshot.
--
-- No `deleted_at`: playback history does not support cross-device deletion
-- (a local DELETE simply does not travel), so a tombstone would be a row nobody
-- reads.
CREATE TABLE IF NOT EXISTS play_history (
    id         INTEGER PRIMARY KEY,
    uid        TEXT    NOT NULL UNIQUE,
    track_fingerprint TEXT NOT NULL,
    work_key   TEXT,
    played_at  INTEGER NOT NULL,
    played_ms  INTEGER NOT NULL,
    end_reason TEXT    NOT NULL,
    title_snapshot  TEXT,
    artist_snapshot TEXT,
    duration_ms     INTEGER,
    device_id  TEXT    NOT NULL,
    source     TEXT,
    counted           INTEGER NOT NULL,
    count_threshold   INTEGER NOT NULL,
    updated_at INTEGER NOT NULL,
    updated_by TEXT    NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_history_time  ON play_history(played_at DESC);
CREATE INDEX IF NOT EXISTS idx_history_track ON play_history(track_fingerprint, played_at DESC);
CREATE INDEX IF NOT EXISTS idx_history_work  ON play_history(work_key, played_at DESC) WHERE work_key IS NOT NULL;
CREATE INDEX IF NOT EXISTS idx_history_sync  ON play_history(updated_at);

-- Playback totals (docs/DATA_MODEL.md 2.15).  One row per (work, device), never
-- a single shared counter: last-write-wins over one counter loses the other
-- device's listens (5 on the PC + 3 on the phone would sync to 3, not 8).
-- Keeping a row per device makes merging a plain union with no conflict rules.
--
-- `identified = 0` marks a file with no title tag: it still counts towards total
-- time and total songs, but stays off the "most played" list, where a row called
-- "01" would mean nothing.
CREATE TABLE IF NOT EXISTS play_stats (
    stats_key  TEXT    NOT NULL,
    device_id  TEXT    NOT NULL,
    identified INTEGER NOT NULL DEFAULT 1,
    play_count      INTEGER NOT NULL DEFAULT 0,
    total_played_ms INTEGER NOT NULL DEFAULT 0,
    last_played_at  INTEGER,
    title_snapshot  TEXT,
    artist_snapshot TEXT,
    updated_at INTEGER NOT NULL,
    updated_by TEXT    NOT NULL,
    CHECK (identified IN (0, 1)),
    PRIMARY KEY (stats_key, device_id)
);

-- Entries the user removed from the totals by hand (docs/DATA_MODEL.md 2.15).
--
-- Deleting the `play_stats` row is not enough: this machine only owns its own
-- row, so the other device's listens would come back on the next sync.  The
-- marker travels instead.  `restored_at` is required, not decoration: after
-- removing 50 plays and then listening once, only rows newer than `restored_at`
-- count, so the entry reads 1 rather than 51.
CREATE TABLE IF NOT EXISTS stats_hidden (
    stats_key   TEXT    PRIMARY KEY,
    hidden_at   INTEGER NOT NULL,
    restored_at INTEGER,
    updated_at  INTEGER NOT NULL,
    updated_by  TEXT    NOT NULL
);

-- The view the totals are read through, so a hidden entry disappears without
-- touching the aggregation SQL.
--
-- Dropped first: `CREATE VIEW IF NOT EXISTS` would keep an older definition
-- forever in a database that already has one, and a view holds no data, so
-- replacing it costs nothing.
DROP VIEW IF EXISTS v_stats;
--
-- Deliberately no `HAVING SUM(play_count) > 0`: that would drop works that were
-- only ever skipped, and those still contributed listening time.  The "0 plays
-- never appears in the ranking" rule belongs to the ranking query, not here --
-- totals and the ranking answer different questions.
CREATE VIEW IF NOT EXISTS v_stats AS
SELECT s.stats_key,
       s.identified,
       SUM(s.play_count)      AS play_count,
       SUM(s.total_played_ms) AS total_played_ms
FROM play_stats s
LEFT JOIN stats_hidden h ON h.stats_key = s.stats_key
WHERE (h.stats_key IS NULL
       OR (h.restored_at IS NOT NULL AND h.restored_at > h.hidden_at))
  AND (h.stats_key IS NULL
       OR h.restored_at IS NULL
       OR s.updated_at >= h.restored_at)
GROUP BY s.stats_key, s.identified;
)SQL";

}  // namespace mp3::detail

#endif  // MP3_LIBRARY_SCHEMA_H_
