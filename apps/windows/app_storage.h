// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Where the application keeps its database.
//
// One file, shared by everything that persists local state (playlists, the play
// queue).  Two stores opening the same SQLite file is fine -- WAL is designed
// for that -- and it keeps "back up my playlists" from meaning "find four
// files".
//
// The per-user directory is tried first, because that is where a Windows program
// is expected to keep user data.  When nothing can be created there -- a
// locked-down profile, a read-only machine, an ACL that denies writes to a
// directory that already exists -- the directory beside the executable is used
// instead: a player that refuses to remember anything is worse than one that
// keeps its data next to itself.
//
// "Can be written to" is tested, not assumed.  QDir::mkpath() reports success for
// a directory that merely exists, so on its own it says nothing about permission
// to create a file inside it -- and SQLite needs to create its journal beside the
// database, not just open the database itself.

#ifndef MP3_APP_STORAGE_H_
#define MP3_APP_STORAGE_H_

#include <QString>

namespace mp3 {

/// Absolute path of the database named `file_name` (e.g. "playlists.db").
///
/// `out_path` -- if given -- receives the same path.  It exists because the
/// caller usually wants to show the user where the data went; passing nullptr is
/// the same as ignoring it.
QString resolve_storage_path(const QString& file_name, QString* out_path);

}  // namespace mp3

#endif  // MP3_APP_STORAGE_H_
