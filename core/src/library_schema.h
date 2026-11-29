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
    added_at          INTEGER NOT NULL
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
)SQL";

}  // namespace mp3::detail

#endif  // MP3_LIBRARY_SCHEMA_H_
