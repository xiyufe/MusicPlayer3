// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- the set of music folders the user explicitly checked.
//
// Only nodes the user touched have a row (docs/DATA_MODEL.md 2.8.1.1).  A
// directory's effective state is the nearest explicit ancestor's `checked`, so
// the table stays proportional to user actions rather than to tree size: a
// library rooted at one folder is one row no matter how deep it goes.
//
// Two rules make the tri-state checkbox behaviour fall out of that:
//
//   * Writing a node drops every explicit node strictly below it.  "Check this
//     folder" then means "everything under it", including folders that were
//     checked earlier and are now covered.
//   * A node shows Partial when some descendant disagrees with it.  That is
//     computed, never stored -- there is no third state in the table.
//
// Paths are normalised before they are stored ('/' separators, no trailing
// separator) and compared case-insensitively, because Windows paths are.  The
// comparison lowercases ASCII only; see folder_path_key().

#ifndef MP3_LIBRARY_FOLDERS_H_
#define MP3_LIBRARY_FOLDERS_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "mp3/core.h"

namespace mp3 {

/// One node the user has explicitly checked or unchecked.
struct LibraryFolder {
    std::string path;  ///< normalised absolute path, or SAF document id on Android
    bool checked = false;
};

/// What a tree node's checkbox shows.
enum class FolderCheckState {
    Unchecked = 0,
    Checked = 1,
    Partial = 2,  ///< some descendant disagrees with this node
};

/// Normalise a folder path for storage: '/' separators, no duplicate or
/// trailing separators.  Case is preserved; comparison goes through
/// folder_path_key().
///
/// "D:\\Music\\" and "D:/Music" both become "D:/Music".  "D:/" becomes "D:" --
/// the same directory, and dropping the separator is what lets prefix matching
/// treat "D:" as the parent of "D:/Music".
std::string normalize_folder_path(std::string_view path);

/// Comparison key for a normalised path: ASCII-lowercased.
///
/// Windows paths compare case-insensitively, so "D:/Music" and "d:/music" are
/// the same folder and must not become two rows.  Lowercasing ASCII only is a
/// deliberate limit: two paths differing solely in the case of a non-ASCII
/// letter are treated as different folders.  Full Unicode case folding would
/// need a table this project does not otherwise carry.
std::string folder_path_key(std::string_view path);

/// True when `path` is strictly inside `ancestor` (both normalised).
bool folder_is_descendant(std::string_view path, std::string_view ancestor);

/// The explicit node set held in memory, answering what a tree node shows.
///
/// Kept separate from the store so the tri-state rules can be tested without a
/// database, and so the UI can ask about a whole visible level without a query
/// per row.
class MP3_API LibraryFolderRules {
public:
    void reset(std::vector<LibraryFolder> nodes);

    [[nodiscard]] const std::vector<LibraryFolder>& nodes() const noexcept { return nodes_; }

    /// Effective state: the nearest explicit ancestor's flag, false when there
    /// is none.  The node itself counts as its own ancestor.
    [[nodiscard]] bool is_checked(std::string_view path) const;

    /// What the checkbox should show for `path`.
    [[nodiscard]] FolderCheckState state_of(std::string_view path) const;

private:
    /// Sorted by key length descending so the first prefix hit is the longest.
    std::vector<LibraryFolder> nodes_;
    std::vector<std::string> keys_;
};

class MP3_API LibraryFolderStore {
public:
    LibraryFolderStore();
    ~LibraryFolderStore();

    LibraryFolderStore(const LibraryFolderStore&) = delete;
    LibraryFolderStore& operator=(const LibraryFolderStore&) = delete;

    Status open(const std::string& db_path);
    void close();
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] std::string db_path() const;

    /// Every explicit node, in unspecified order.
    Status load(std::vector<LibraryFolder>& out) const;

    /// Record `checked` for `path` and drop every explicit node strictly below
    /// it.  `added_at` is kept when the row already exists.
    Status set_checked(const std::string& path, bool checked);

    /// Drop the explicit row for `path`, so it inherits from its parent again.
    /// Returns NotFound when there was no row.
    Status clear(const std::string& path);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mp3

#endif  // MP3_LIBRARY_FOLDERS_H_
