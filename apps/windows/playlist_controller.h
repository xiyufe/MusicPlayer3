// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlaylistController: two list models and the operations the QML side calls.
//
// The split from PlayerController is deliberate.  PlayerController answers "what
// is playing"; this answers "what did the user build".  They meet at exactly one
// point -- playItem() -- where this object hands a list of paths to the player
// so next/previous walk the playlist instead of the folder.
//
// Both models are re-read from SQLite wholesale after every mutation.  A
// playlist holds tens of rows, so a full reload costs microseconds and removes
// the whole class of "the model and the database disagree" bugs; incremental
// row patching would be faster and wrong more often.

#ifndef MP3_PLAYLIST_CONTROLLER_H_
#define MP3_PLAYLIST_CONTROLLER_H_

#include <QAbstractListModel>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

#include <memory>
#include <vector>

#include "mp3/playlist.h"

namespace mp3 {

class PlayerController;

/// Sidebar list: one row per playlist, with its live entry count.
class PlaylistListModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        UidRole,
        CountRole,
    };

    explicit PlaylistListModel(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    void reset(std::vector<PlaylistInfo> playlists);

private:
    std::vector<PlaylistInfo> rows_;
};

/// The selected playlist's entries, in play order.
class PlaylistItemModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        TitleRole = Qt::UserRole + 1,
        ArtistRole,
        AlbumRole,
        DurationRole,
        PathRole,
        UidRole,
        SubtitleRole,
        DurationTextRole,
    };

    explicit PlaylistItemModel(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    void reset(std::vector<PlaylistItem> items);

    /// Every entry's local path, in order -- what playWithQueue() wants.
    [[nodiscard]] QStringList paths() const;

private:
    std::vector<PlaylistItem> rows_;
};

class PlaylistController : public QObject {
    Q_OBJECT

    /// False when the database could not be opened.  QML hides the whole panel
    /// instead of showing an empty list, because an empty list looks like "you
    /// have no playlists" rather than "this feature is unavailable".
    Q_PROPERTY(bool available READ isAvailable NOTIFY availableChanged)
    /// Model for the sidebar.  Exposed as a property so QML can bind a ListView
    /// straight to it without a context property.
    Q_PROPERTY(QAbstractItemModel* playlists READ playlists CONSTANT)
    /// Model for the selected playlist's entries.
    Q_PROPERTY(QAbstractItemModel* items READ items CONSTANT)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY currentChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentChanged)
    Q_PROPERTY(QString storagePath READ storagePath CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    explicit PlaylistController(QObject* parent = nullptr);
    ~PlaylistController() override;

    [[nodiscard]] bool isAvailable() const;
    [[nodiscard]] QAbstractItemModel* playlists();
    [[nodiscard]] QAbstractItemModel* items();
    [[nodiscard]] int currentIndex() const;
    [[nodiscard]] QString currentName() const;
    [[nodiscard]] QString storagePath() const;
    [[nodiscard]] QString lastError() const;

    /// Set once from main().  Null means the panel works but cannot play, which
    /// is how the controller stays usable in a test harness.
    void setPlayerController(PlayerController* player);

    /// Create a playlist and select it.
    Q_INVOKABLE bool createPlaylist(const QString& name);
    Q_INVOKABLE bool renamePlaylist(int index, const QString& name);
    Q_INVOKABLE bool deletePlaylist(int index);
    Q_INVOKABLE void selectPlaylist(int index);

    /// Every playlist as `{uid, name}`, for building "add to which list"
    /// menus.  A uid rather than a row index because the menu outlives a
    /// reload: an index would point at a different list after a rename.
    [[nodiscard]] Q_INVOKABLE QVariantList targets() const;

    /// Append the queue rows in `rows` to playlist `uid`.  Rows are queue row
    /// numbers; the queue owns them, so they come back through
    /// PlayerController::queueEntries() rather than being read from its store
    /// here.  Returns how many entries landed.
    Q_INVOKABLE int addQueueRows(const QString& uid, const QVariantList& rows);
    /// Copy the current playlist's rows in `rows` into playlist `uid`.
    Q_INVOKABLE int addItemRows(const QString& uid, const QVariantList& rows);
    /// Append the files at `paths` to playlist `uid`.  Used by the library's
    /// context menu, where the rows on screen are library tracks rather than
    /// queue or playlist entries and only their paths are portable.
    Q_INVOKABLE int addPaths(const QString& uid, const QStringList& paths);
    Q_INVOKABLE bool removeItem(int row);
    /// Drag-and-drop reorder: move the entry at `from` so it lands at `to`.
    Q_INVOKABLE bool moveItem(int from, int to);
    Q_INVOKABLE bool playItem(int row);
    /// Queue the entry at `row` to play right after the current track.  Consumed
    /// once, then dropped from the queue.
    Q_INVOKABLE bool playNext(int row);
    /// Append the entry at `row` to the end of the play queue.
    Q_INVOKABLE bool appendToQueue(int row);

signals:
    void availableChanged();
    void currentChanged();
    void lastErrorChanged();

private:
    void reloadPlaylists();
    void reloadItems();
    void setLastError(const QString& text);
    /// Push `items` into the playlist with `uid`, then report what happened.
    /// Shared by both add paths so their duplicate handling cannot diverge.
    int appendItems(const QString& uid, const std::vector<PlaylistItem>& items);

    std::unique_ptr<PlaylistStore> store_;
    PlaylistListModel playlists_;
    PlaylistItemModel items_;
    PlayerController* player_ = nullptr;
    std::vector<PlaylistInfo> playlist_rows_;
    std::vector<PlaylistItem> item_rows_;
    int current_index_ = -1;
    QString storage_path_;
    QString last_error_;
};

}  // namespace mp3

#endif  // MP3_PLAYLIST_CONTROLLER_H_
