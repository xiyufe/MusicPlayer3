// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// LibraryController: the settings page's window onto the media library.
//
// Three jobs, in the order the page needs them:
//
//   * show the folder tree, with each row's tri-state derived from the explicit
//     rows in library_folders rather than stored -- see LibraryFolderRules;
//   * run a scan without freezing the UI, reporting progress and honouring a
//     stop request;
//   * remember the two switches this page owns (scan on start, and the scan
//     itself being manual-only) in the settings table.
//
// The tree is lazy.  A directory's children are read from disk the first time
// it is expanded and then cached, because the alternative -- walking a whole
// drive before the page can paint -- is the reason folder pickers feel slow.
// Cache invalidation is deliberately coarse: a rescan drops the cache, since a
// directory that appeared during a scan is exactly what the user is looking for.

#ifndef MP3_LIBRARY_CONTROLLER_H_
#define MP3_LIBRARY_CONTROLLER_H_

#include <QAbstractItemModel>
#include <QAbstractListModel>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "mp3/library.h"
#include "mp3/library_folders.h"

namespace mp3 {

class LibraryScanner;
class LibraryFolderStore;
class LibraryStore;
class PlayerController;
class SettingsStore;

/// Directory tree for the "music folders" section.
///
/// Only directories are listed: a tree that also showed files would be a file
/// manager, and the only question this page asks is which folders to walk.
/// Hidden directories are included, because music libraries on Windows are
/// routinely kept under a dot-prefixed or hidden folder.
class LibraryFolderTreeModel : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Roles {
        PathRole = Qt::UserRole + 1,
        NameRole,
        CheckStateRole,  ///< 0 unchecked, 1 partial, 2 checked (FolderCheckState)
        ExplicitRole,    ///< true when this exact path has a row in library_folders
    };

    explicit LibraryFolderTreeModel(QObject* parent = nullptr);
    ~LibraryFolderTreeModel() override;

    [[nodiscard]] QModelIndex index(int row, int column,
                                    const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QModelIndex parent(const QModelIndex& child) const override;
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
    [[nodiscard]] bool hasChildren(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] bool canFetchMore(const QModelIndex& parent) const override;
    void fetchMore(const QModelIndex& parent) override;

    /// Rebuild from the explicit rows.  Roots are the explicit nodes with no
    /// explicit ancestor: anything deeper is reachable by expanding downwards,
    /// and starting there too would show the same directory twice.
    void reset(const std::vector<LibraryFolder>& explicit_nodes);
    /// Number of top-level rows.  Explicit rows deeper in the tree are not
    /// "folders the user added": unchecking a subfolder writes one of those.
    [[nodiscard]] int rootCount() const;

    /// Recompute every visible check state after a write, without touching the
    /// disk-backed structure.  Cheap enough to call after every toggle.
    void refresh_check_states();

    /// Path of a row, or an empty string for the invalid index.
    [[nodiscard]] QString path_at(const QModelIndex& index) const;

    /// Drop the cached children of one node, so the next expand re-reads it.
    void invalidate(const QString& path);

    /// Drop every cached listing.  Called after a scan.
    void invalidate_all();

private:
    struct Node;
    using NodePtr = std::unique_ptr<Node>;

    Node* node_for(const QModelIndex& index) const;
    QModelIndex index_for(const Node* node) const;
    void apply_states(Node* node);
    void load_children(Node* node);

    NodePtr root_;
    LibraryFolderRules rules_;
    QStringList explicit_paths_;
};

/// One row of the middle column: an artist, album, genre or year, with the
/// number of tracks under it.
class LibraryGroupModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        NameRole,
        DetailRole,
        CountRole,
    };

    explicit LibraryGroupModel(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    void reset(std::vector<LibraryGroup> groups);

private:
    std::vector<LibraryGroup> groups_;
};

/// The track table, loaded a page at a time.
///
/// Paging is what keeps a 100k-track library from stalling the UI thread: the
/// first page paints immediately and the rest arrive as the view scrolls.  The
/// total lives on the controller because the model must be able to answer
/// "is there more" without the view knowing about SQL.
class LibraryTrackModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        ArtistRole,
        AlbumRole,
        DurationRole,
        DurationTextRole,
        YearRole,
        GenreRole,
        RatingRole,
        CodecRole,
        BitrateRole,
        PathRole,
        HasFileRole,
        TrackNoRole,
    };

    explicit LibraryTrackModel(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    /// Replace everything with `rows`; `total` is the size of the whole result
    /// set, which may be larger than what was loaded.
    void reset(std::vector<TrackInfo> rows, int total);
    /// Append the next page.
    void append(std::vector<TrackInfo> rows, int total);

    [[nodiscard]] const std::vector<TrackInfo>& rows() const { return rows_; }
    [[nodiscard]] int total() const { return total_; }

    /// Rough resident size of the rows this model holds, in bytes.  Counts the
    /// string bodies plus the vector, so it answers "is the model itself the
    /// memory problem" without a profiler.  Printed by the controller when asked.
    [[nodiscard]] qint64 estimated_bytes() const;

private:
    /// Log the model's own footprint when MP3_MEM_REPORT is set in the
    /// environment.  Debug aid only; never changes what the model contains.
    void report_size() const;

    std::vector<TrackInfo> rows_;
    int total_ = 0;
};

/// The page-facing controller: tree, scan lifecycle, and the two switches.
class LibraryController : public QObject {
    Q_OBJECT

    // Plain C++ getters are invisible to QML: a binding needs a property with a
    // notify signal.  Several getters share one signal on purpose -- the page
    // redraws the scan block as a unit, so splitting progress into four
    // notifications would only cost re-evaluations.
    Q_PROPERTY(bool available READ isAvailable NOTIFY availableChanged)
    Q_PROPERTY(QAbstractItemModel* folders READ folders CONSTANT)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(double scanPercent READ scanPercent NOTIFY scanProgressChanged)
    Q_PROPERTY(QString scanStatus READ scanStatus NOTIFY scanProgressChanged)
    Q_PROPERTY(bool scanOnStart READ scanOnStart NOTIFY scanOnStartChanged)
    /// Whether removing a track from the library also deletes the audio file.
    /// Off by default: deleting a file is not something a mis-click should be
    /// able to do, and the delete confirmation says which of the two it is.
    Q_PROPERTY(bool deleteFilesOnRemoval READ deleteFilesOnRemoval NOTIFY
                   deleteFilesOnRemovalChanged)
    Q_PROPERTY(bool hasFolders READ hasFolders NOTIFY foldersChanged)
    Q_PROPERTY(int folderCount READ folderCount NOTIFY foldersChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString storagePath READ storagePath CONSTANT)

    // --- Browsing side ------------------------------------------------------
    // The library view is one list model plus a "what is it showing" pair of
    // properties.  Views are the left column's categories, so a view is a
    // filter kind and an optional group id (artist/album) or text (genre/year):
    // keeping that in the controller rather than in QML means the model never
    // has to be rebuilt from JavaScript on every click.
    Q_PROPERTY(QAbstractItemModel* groupModel READ groupModel NOTIFY groupModelChanged)
    Q_PROPERTY(QAbstractItemModel* trackModel READ trackModel NOTIFY trackModelChanged)
    Q_PROPERTY(int viewKind READ viewKind NOTIFY viewChanged)
    Q_PROPERTY(QString viewTitle READ viewTitle NOTIFY viewChanged)
    Q_PROPERTY(int trackTotal READ trackTotal NOTIFY trackModelChanged)
    Q_PROPERTY(int trackCount READ trackCount NOTIFY trackModelChanged)
    Q_PROPERTY(int sortColumn READ sortColumn NOTIFY sortChanged)
    Q_PROPERTY(bool sortAscending READ sortAscending NOTIFY sortChanged)
    Q_PROPERTY(QString searchText READ searchText NOTIFY searchChanged)
    Q_PROPERTY(int currentTrackIndex READ currentTrackIndex NOTIFY currentTrackChanged)

public:
    explicit LibraryController(QObject* parent = nullptr);
    ~LibraryController() override;

    /// Open the database and load the folder rows.  Separate from the
    /// constructor so a failure can be reported rather than thrown.
    void start();

    [[nodiscard]] bool isAvailable() const;
    [[nodiscard]] QAbstractItemModel* folders();
    [[nodiscard]] bool scanning() const;
    [[nodiscard]] double scanPercent() const;
    [[nodiscard]] QString scanStatus() const;
    [[nodiscard]] bool scanOnStart() const;
    [[nodiscard]] bool deleteFilesOnRemoval() const;
    [[nodiscard]] bool hasFolders() const;
    /// Number of explicit rows, which is what the first-level description
    /// counts: "3 folders" means three rows the user added, not three rows the
    /// tree happens to be showing after expanding something.
    [[nodiscard]] int folderCount() const;
    [[nodiscard]] QString lastError() const;
    [[nodiscard]] QString storagePath() const;

    [[nodiscard]] QAbstractItemModel* groupModel();
    [[nodiscard]] QAbstractItemModel* trackModel();
    [[nodiscard]] int viewKind() const;
    [[nodiscard]] QString viewTitle() const;
    [[nodiscard]] int trackTotal() const;
    [[nodiscard]] int trackCount() const;
    [[nodiscard]] int sortColumn() const;
    [[nodiscard]] bool sortAscending() const;
    [[nodiscard]] QString searchText() const;
    [[nodiscard]] int currentTrackIndex() const;

    /// Add a folder (from a FolderDialog URL).  Adding an ancestor of an
    /// existing node merges into it instead of creating a second root.
    Q_INVOKABLE void addFolder(const QUrl& url);
    Q_INVOKABLE void addFolderPath(const QString& path);
    /// Remove an explicit row.  The folder stays on disk; its descendants
    /// simply inherit whatever an ancestor says from now on.
    Q_INVOKABLE void removeFolder(const QString& path);
    /// Write an explicit checked/unchecked row for this exact path.
    Q_INVOKABLE void setFolderChecked(const QString& path, bool checked);

    Q_INVOKABLE void startScan();
    Q_INVOKABLE void cancelScan();
    Q_INVOKABLE void setScanOnStart(bool value);
    Q_INVOKABLE void setDeleteFilesOnRemoval(bool value);
    Q_INVOKABLE void clearError();

    /// Re-read library_folders and rebuild the tree.  Exposed for the page to
    /// call after a scan changed the database underneath it.
    Q_INVOKABLE void reload();

    // --- Browsing calls -----------------------------------------------------
    /// Show one category at the top of the list: all tracks, one artist, one
    /// album, one genre or one year.  `id` is the artist/album row id and is
    /// ignored for the others; `value` is the genre name or year text.
    Q_INVOKABLE void showAllTracks();
    Q_INVOKABLE void showArtist(qint64 artistId, const QString& name);
    Q_INVOKABLE void showAlbum(qint64 albumId, const QString& title);
    Q_INVOKABLE void showGenre(const QString& genre);
    Q_INVOKABLE void showYear(const QString& year);
    /// Browse a folder relatively: `path` empty means "no folder filter".
    Q_INVOKABLE void showFolder(const QString& path);

    /// Load one category's rows into groupModel (artist/album/genre/year).
    Q_INVOKABLE void loadGroups(int kind);

    // --- Hierarchical browsing ---------------------------------------------
    // Artists and albums are not listed in the rail: they open as a tree in the
    // wide column, because an album list runs a hundred screens long and a
    // 232 px strip is the wrong place to read one.  This returns maps instead of
    // a model on purpose -- browseGroups() must not disturb groupModel, which
    // the rail still uses, and two independent lists read from one shared model
    // would fight over which one "wins".
    /// The same rows `loadGroups()` builds, as `[{id, name, detail, count}]`.
    /// For GroupKind::ArtistAlbum the artist is in `detail`, which is what lets
    /// the view nest album rows under an artist heading without a second query.
    Q_INVOKABLE QVariantList browseGroups(int kind);
    /// One album's tracks in disc/track order, as
    /// `[{id, title, durationText, path, missing, no}]`.
    ///
    /// `artistId` narrows it to one performer and is what the "artist albums"
    /// view passes: a compilation is listed once per performer there, and
    /// expanding one of those rows must show that performer's tracks only.
    /// Pass 0 for "the whole album".
    ///
    /// Ordered here rather than by `TrackSort`: the table's sort list is a UI
    /// contract in docs/WindowsUI.md and "track number" is not one of its columns, but
    /// an album expanded in a tree has to read 1, 2, 3.
    Q_INVOKABLE QVariantList albumTracks(qint64 albumId, qint64 artistId);

    /// Every track by one artist, in album then disc/track order, as
    /// `[{id, title, durationText, path, missing, no}]`.
    ///
    /// The artist view has no album level (docs/WindowsUI.md): expanding an artist
    /// lists their songs, and the album name is a column on each row rather
    /// than a row of its own.
    Q_INVOKABLE QVariantList artistTracks(qint64 artistId);

    // --- Folder hierarchy ---------------------------------------------------
    // One level of the folder tree at a time, read from the scan results rather
    // than from the disk.  The whole hierarchy is a screen of its own in the
    // wide column: a 200 px rail can hold a list of categories but not a tree
    // whose rows need a count and a duration next to them.
    //
    // Every one of these takes and returns normalised paths ('/' separators),
    // because that is what track_files stores; a row's `path` is passed straight
    // back in when the user opens it.
    /// The roots: checked folders no other checked folder contains, as
    /// `[{name, path, trackCount, durationMs}]`.  A root with no tracks is still
    /// a row with 0 -- it was just ticked, and a checkbox that produces nothing
    /// reads as broken.
    Q_INVOKABLE QVariantList folderRoots();

    /// The folders directly inside `path`, same shape as `folderRoots()`.
    Q_INVOKABLE QVariantList subfolders(const QString& path);

    /// The files directly inside `path`, not the ones below it: the list is one
    /// level, so what is visible here is what plays when a row here is played.
    /// Same shape as `albumTracks()`.
    Q_INVOKABLE QVariantList folderFiles(const QString& path);

    Q_INVOKABLE void setSort(int column, bool ascending);
    Q_INVOKABLE void toggleSort(int column);
    Q_INVOKABLE void setSearchText(const QString& text);
    /// Append the next page.  The view calls this when it reaches the end; a
    /// 100k-track library is then readable without loading 100k rows first.
    Q_INVOKABLE void loadMoreTracks();

    /// Play the row at `index` of the current track list, replacing the queue
    /// with everything currently listed.  Random order is honoured here rather
    /// than in the model so the visible order stays the visible order.
    Q_INVOKABLE void playRow(int index, bool shuffle);
    Q_INVOKABLE void setTrackRating(int index, int rating);

    /// Files behind the given rows, in the order given and skipping rows with no
    /// file.  Returns paths rather than ids because every consumer here (queue,
    /// playlist) works on files, and the caller has just picked rows off screen.
    Q_INVOKABLE QStringList trackPaths(const QVariantList& rows) const;
    /// Remove the given rows from the library.  The audio files stay on disk,
    /// and the deletion is recorded so the next scan does not re-add them.
    /// Returns how many tracks were removed.
    Q_INVOKABLE int deleteTracks(const QVariantList& rows);

    /// Same removal, addressed by track id instead of by row index.
    ///
    /// The tree rows are not in `trackModel` -- they come from their own
    /// queries -- so an index into the table means nothing there.  Ids are the
    /// one handle both views share.  Returns how many tracks were removed.
    Q_INVOKABLE int deleteTrackIds(const QVariantList& ids);

    /// Empty the library: every track, artist and album row goes, the
    /// audio files stay.  Folder choices, playlists, the queue, the ratings and
    /// the play history all survive -- they are separate tables, and the ratings
    /// and history are keyed by fingerprint so they come back with the files.
    ///
    /// Returns how many tracks were removed, or -1 on failure.
    Q_INVOKABLE int clearLibrary();

    void setPlayerController(PlayerController* player);

signals:
    void availableChanged();
    void foldersChanged();
    void scanningChanged();
    void scanProgressChanged();
    void scanOnStartChanged();
    void deleteFilesOnRemovalChanged();
    void lastErrorChanged();
    void scanFinished(int newFiles, int renamedFiles, int updatedFiles, int missingFiles,
                      bool cancelled);

    void groupModelChanged();
    void trackModelChanged();
    void viewChanged();
    void sortChanged();
    void searchChanged();
    void currentTrackChanged();

private:
    void setLastError(const QString& message);
    void publishProgress(const class ScanProgress& progress);
    void refreshTracks();
    /// Shared tail of deleteTracks()/deleteTrackIds(): drop the rows, then the
    /// files if the setting says so, then re-query.
    int removeTracksById(const std::vector<std::int64_t>& ids,
                         const std::vector<QString>& files);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mp3

#endif  // MP3_LIBRARY_CONTROLLER_H_
