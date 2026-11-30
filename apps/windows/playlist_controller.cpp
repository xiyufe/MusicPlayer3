// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "playlist_controller.h"

#include "app_storage.h"

#include "player_controller.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>
#include <QVariantMap>

#include <string>

namespace mp3 {
namespace {

constexpr char kDatabaseName[] = "playlists.db";

QString format_duration(std::int64_t ms)
{
    if (ms <= 0) return {};
    const std::int64_t total_seconds = ms / 1000;
    const std::int64_t hours = total_seconds / 3600;
    const std::int64_t minutes = (total_seconds % 3600) / 60;
    const std::int64_t seconds = total_seconds % 60;
    if (hours > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(seconds, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(minutes).arg(seconds, 2, 10, QLatin1Char('0'));
}

}  // namespace

// ---------------------------------------------------------------------------
// PlaylistListModel
// ---------------------------------------------------------------------------

PlaylistListModel::PlaylistListModel(QObject* parent) : QAbstractListModel(parent) {}

int PlaylistListModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(rows_.size());
}

QVariant PlaylistListModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(rows_.size())) {
        return {};
    }
    const PlaylistInfo& row = rows_[static_cast<std::size_t>(index.row())];
    switch (role) {
    case NameRole:
        return QString::fromStdString(row.name);
    case UidRole:
        return QString::fromStdString(row.uid);
    case CountRole:
        return row.item_count;
    case Qt::DisplayRole:
        return QString::fromStdString(row.name);
    default:
        return {};
    }
}

QHash<int, QByteArray> PlaylistListModel::roleNames() const
{
    return {
        {NameRole, "name"},
        {UidRole, "uid"},
        {CountRole, "count"},
    };
}

void PlaylistListModel::reset(std::vector<PlaylistInfo> playlists)
{
    beginResetModel();
    rows_ = std::move(playlists);
    endResetModel();
}

// ---------------------------------------------------------------------------
// PlaylistItemModel
// ---------------------------------------------------------------------------

PlaylistItemModel::PlaylistItemModel(QObject* parent) : QAbstractListModel(parent) {}

int PlaylistItemModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(rows_.size());
}

QVariant PlaylistItemModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(rows_.size())) {
        return {};
    }
    const PlaylistItem& row = rows_[static_cast<std::size_t>(index.row())];
    switch (role) {
    case TitleRole:
        return QString::fromStdString(row.title);
    case ArtistRole:
        return QString::fromStdString(row.artist);
    case AlbumRole:
        return QString::fromStdString(row.album);
    case DurationRole:
        return row.duration_ms;
    case PathRole:
        return QString::fromStdString(row.path);
    case UidRole:
        return QString::fromStdString(row.uid);
    case SubtitleRole: {
        // "Artist · Album" with whatever is present; the delegate shows this as
        // a single dim line, which is enough at this size.
        QStringList parts;
        if (!row.artist.empty()) parts << QString::fromStdString(row.artist);
        if (!row.album.empty()) parts << QString::fromStdString(row.album);
        return parts.join(QStringLiteral(" · "));
    }
    case DurationTextRole:
        return format_duration(row.duration_ms);
    case Qt::DisplayRole:
        return QString::fromStdString(row.title);
    default:
        return {};
    }
}

QHash<int, QByteArray> PlaylistItemModel::roleNames() const
{
    return {
        {TitleRole, "title"},
        {ArtistRole, "artist"},
        {AlbumRole, "album"},
        {DurationRole, "durationMs"},
        {PathRole, "path"},
        {UidRole, "uid"},
        {SubtitleRole, "subtitle"},
        {DurationTextRole, "durationText"},
    };
}

void PlaylistItemModel::reset(std::vector<PlaylistItem> items)
{
    beginResetModel();
    rows_ = std::move(items);
    endResetModel();
}

QStringList PlaylistItemModel::paths() const
{
    QStringList out;
    out.reserve(static_cast<qsizetype>(rows_.size()));
    for (const PlaylistItem& row : rows_) {
        out << QString::fromStdString(row.path);
    }
    return out;
}

// ---------------------------------------------------------------------------
// PlaylistController
// ---------------------------------------------------------------------------

PlaylistController::PlaylistController(QObject* parent)
    : QObject(parent), store_(std::make_unique<PlaylistStore>())
{
    storage_path_ = resolve_storage_path(QString::fromLatin1(kDatabaseName), nullptr);

    const Status status = store_->open(storage_path_.toStdString());
    if (!status.ok()) {
        setLastError(tr("播放列表数据库打不开：%1")
                         .arg(QString::fromStdString(status.describe())));
        return;
    }
    reloadPlaylists();
}

PlaylistController::~PlaylistController() = default;

bool PlaylistController::isAvailable() const
{
    return store_->is_open();
}

QAbstractItemModel* PlaylistController::playlists()
{
    return &playlists_;
}

QAbstractItemModel* PlaylistController::items()
{
    return &items_;
}

int PlaylistController::currentIndex() const
{
    return current_index_;
}

QString PlaylistController::currentName() const
{
    if (current_index_ < 0 || current_index_ >= static_cast<int>(playlist_rows_.size())) {
        return {};
    }
    return QString::fromStdString(playlist_rows_[static_cast<std::size_t>(current_index_)].name);
}

QString PlaylistController::storagePath() const
{
    return storage_path_;
}

QString PlaylistController::lastError() const
{
    return last_error_;
}

void PlaylistController::setPlayerController(PlayerController* player)
{
    player_ = player;
}

void PlaylistController::setLastError(const QString& text)
{
    last_error_ = text;
    emit lastErrorChanged();
}

void PlaylistController::reloadPlaylists()
{
    std::vector<PlaylistInfo> rows;
    const Status status = store_->list_playlists(rows);
    if (!status.ok()) {
        setLastError(tr("读取播放列表失败：%1").arg(QString::fromStdString(status.describe())));
        return;
    }
    playlist_rows_ = rows;
    playlists_.reset(rows);

    // Keep the selection on the same playlist by position after a rename, and
    // always have something selected once a playlist exists: on startup an empty
    // entry pane reads as a broken panel rather than as a list waiting to be
    // clicked.
    const int count = static_cast<int>(playlist_rows_.size());
    if (count == 0) {
        if (current_index_ != -1) {
            current_index_ = -1;
            emit currentChanged();
        }
    } else if (current_index_ < 0 || current_index_ >= count) {
        current_index_ = (current_index_ < 0) ? 0 : count - 1;
        emit currentChanged();
    }
    reloadItems();
}

void PlaylistController::reloadItems()
{
    std::vector<PlaylistItem> rows;
    if (current_index_ >= 0 && current_index_ < static_cast<int>(playlist_rows_.size())) {
        const Status status = store_->list_items(
            playlist_rows_[static_cast<std::size_t>(current_index_)].uid, rows);
        if (!status.ok()) {
            setLastError(tr("读取条目失败：%1").arg(QString::fromStdString(status.describe())));
            rows.clear();
        }
    }
    item_rows_ = rows;
    items_.reset(rows);
}

bool PlaylistController::createPlaylist(const QString& name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        setLastError(tr("播放列表名称不能为空"));
        return false;
    }

    std::string uid;
    const Status status = store_->create_playlist(trimmed.toStdString(), &uid);
    if (!status.ok()) {
        setLastError(tr("创建播放列表失败：%1").arg(QString::fromStdString(status.describe())));
        return false;
    }
    setLastError(QString());

    // Select the new playlist: creating one and then having to hunt for it is
    // the sort of small insult that makes a feature feel unfinished.
    reloadPlaylists();
    for (std::size_t i = 0; i < playlist_rows_.size(); ++i) {
        if (playlist_rows_[i].uid == uid) {
            current_index_ = static_cast<int>(i);
            emit currentChanged();
            reloadItems();
            break;
        }
    }
    return true;
}

bool PlaylistController::renamePlaylist(int index, const QString& name)
{
    if (index < 0 || index >= static_cast<int>(playlist_rows_.size())) return false;
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        setLastError(tr("播放列表名称不能为空"));
        return false;
    }

    const Status status = store_->rename_playlist(
        playlist_rows_[static_cast<std::size_t>(index)].uid, trimmed.toStdString());
    if (!status.ok()) {
        setLastError(tr("重命名失败：%1").arg(QString::fromStdString(status.describe())));
        return false;
    }
    setLastError(QString());
    reloadPlaylists();
    return true;
}

bool PlaylistController::deletePlaylist(int index)
{
    if (index < 0 || index >= static_cast<int>(playlist_rows_.size())) return false;

    const Status status = store_->delete_playlist(
        playlist_rows_[static_cast<std::size_t>(index)].uid);
    if (!status.ok()) {
        setLastError(tr("删除失败：%1").arg(QString::fromStdString(status.describe())));
        return false;
    }
    setLastError(QString());

    // After a delete, keep something selected: leaving the panel showing
    // "nothing selected" makes the user click again to carry on with a list they
    // were already working in.  Fall to the same position, else the new last,
    // else nothing.
    const int remaining = static_cast<int>(playlist_rows_.size()) - 1;
    if (current_index_ == index) {
        current_index_ = std::min(index, remaining - 1);
        if (current_index_ < 0) current_index_ = -1;
        emit currentChanged();
    } else if (current_index_ > index) {
        --current_index_;
        emit currentChanged();
    }
    reloadPlaylists();
    return true;
}

void PlaylistController::selectPlaylist(int index)
{
    if (index < 0 || index >= static_cast<int>(playlist_rows_.size())) return;
    if (index == current_index_) return;
    current_index_ = index;
    emit currentChanged();
    reloadItems();
}

QVariantList PlaylistController::targets() const
{
    QVariantList out;
    for (const PlaylistInfo& info : playlist_rows_) {
        QVariantMap map;
        map.insert(QStringLiteral("uid"), QString::fromStdString(info.uid));
        map.insert(QStringLiteral("name"), QString::fromStdString(info.name));
        out.push_back(map);
    }
    return out;
}

int PlaylistController::addQueueRows(const QString& uid, const QVariantList& rows)
{
    if (player_ == nullptr) {
        setLastError(tr("播放器不可用"));
        return 0;
    }
    const QVariantList entries = player_->queueEntries(rows);
    std::vector<PlaylistItem> items;
    items.reserve(static_cast<std::size_t>(entries.size()));
    for (const QVariant& value : entries) {
        // Only the path travels: the store registers it against the library and
        // takes the tags from there, so copying the queue's copy of a title here
        // would be the second source of truth the data model forbids.
        PlaylistItem item;
        item.path = value.toMap().value(QStringLiteral("path")).toString().toStdString();
        items.push_back(std::move(item));
    }
    return appendItems(uid, items);
}

int PlaylistController::addPaths(const QString& uid, const QStringList& paths)
{
    std::vector<PlaylistItem> items;
    items.reserve(static_cast<std::size_t>(paths.size()));
    for (const QString& path : paths) {
        if (path.isEmpty()) continue;
        PlaylistItem item;
        item.path = path.toStdString();
        items.push_back(std::move(item));
    }
    return appendItems(uid, items);
}

int PlaylistController::addItemRows(const QString& uid, const QVariantList& rows)
{
    if (current_index_ < 0 || current_index_ >= static_cast<int>(playlist_rows_.size())) {
        return 0;
    }
    const std::string source_uid =
        playlist_rows_[static_cast<std::size_t>(current_index_)].uid;
    if (source_uid == uid.toStdString()) {
        // Copying a playlist onto itself would duplicate the whole list.  Saying
        // so is clearer than silently adding nothing or adding everything.
        setLastError(tr("不能把播放列表添加到它自己"));
        return 0;
    }

    std::vector<PlaylistItem> source;
    const Status listed = store_->list_items(source_uid, source);
    if (!listed.ok()) {
        setLastError(tr("读取播放列表失败：%1")
                         .arg(QString::fromStdString(listed.describe())));
        return 0;
    }

    std::vector<PlaylistItem> picked;
    picked.reserve(static_cast<std::size_t>(rows.size()));
    for (const QVariant& value : rows) {
        const int row = value.toInt();
        if (row < 0 || row >= static_cast<int>(source.size())) continue;
        picked.push_back(source[static_cast<std::size_t>(row)]);
    }
    return appendItems(uid, picked);
}

int PlaylistController::appendItems(const QString& uid,
                                   const std::vector<PlaylistItem>& items)
{
    if (items.empty()) return 0;

    // Store absolute paths: duplicate detection compares path strings, so a
    // relative path and the same file's absolute path would look like two
    // different songs.
    std::vector<PlaylistItem> normalized = items;
    for (PlaylistItem& item : normalized) {
        if (item.path.empty()) continue;
        item.path = QFileInfo(QString::fromStdString(item.path)).absoluteFilePath().toStdString();
    }

    AddItemsResult result;
    const Status status = store_->add_items(uid.toStdString(), normalized, result);
    if (!status.ok()) {
        setLastError(tr("添加条目失败：%1")
                         .arg(QString::fromStdString(status.describe())));
        return 0;
    }

    // Say what was skipped instead of only what was added: the user picked ten
    // songs and got seven, and the reason is actionable.
    QStringList skipped;
    if (result.duplicate > 0) skipped << tr("已存在 %1 条").arg(result.duplicate);
    if (result.no_path > 0) skipped << tr("%1 条没有文件路径").arg(result.no_path);
    if (result.unregistered > 0) skipped << tr("曲库无相应条目 %1 条").arg(result.unregistered);
    if (skipped.isEmpty()) {
        setLastError(QString());
    } else {
        setLastError(tr("已添加 %1 条，跳过：%2")
                         .arg(result.added)
                         .arg(skipped.join(QStringLiteral("，"))));
    }

    reloadPlaylists();
    reloadItems();
    return result.added;
}

bool PlaylistController::removeItem(int row)
{
    if (row < 0 || row >= static_cast<int>(item_rows_.size())) return false;

    const Status status = store_->remove_item(item_rows_[static_cast<std::size_t>(row)].uid);
    if (!status.ok()) {
        setLastError(tr("删除条目失败：%1").arg(QString::fromStdString(status.describe())));
        return false;
    }
    setLastError(QString());
    reloadPlaylists();
    return true;
}

bool PlaylistController::moveItem(int from, int to)
{
    if (from < 0 || from >= static_cast<int>(item_rows_.size())) return false;
    if (current_index_ < 0 || current_index_ >= static_cast<int>(playlist_rows_.size())) {
        return false;
    }

    const std::string playlist_uid =
        playlist_rows_[static_cast<std::size_t>(current_index_)].uid;
    const std::string item_uid = item_rows_[static_cast<std::size_t>(from)].uid;

    const Status status = store_->move_item(playlist_uid, item_uid, to);
    if (!status.ok()) {
        setLastError(tr("移动条目失败：%1").arg(QString::fromStdString(status.describe())));
        return false;
    }
    setLastError(QString());
    reloadItems();
    return true;
}

bool PlaylistController::playItem(int row)
{
    if (row < 0 || row >= static_cast<int>(item_rows_.size())) return false;
    if (player_ == nullptr) {
        setLastError(tr("播放器不可用"));
        return false;
    }

    // Only playable entries go into the queue: an entry whose file has gone
    // missing stays visible (so the user can see it and re-point it later) but
    // must not become a silent stop in the middle of playback.
    QStringList paths;
    int target = -1;
    for (std::size_t i = 0; i < item_rows_.size(); ++i) {
        const QString path = QString::fromStdString(item_rows_[i].path);
        if (path.isEmpty() || !QFileInfo::exists(path)) continue;
        if (static_cast<int>(i) == row) target = static_cast<int>(paths.size());
        paths << path;
    }
    if (target < 0) {
        setLastError(tr("这一条的文件找不到了"));
        return false;
    }

    return player_->playWithQueue(paths, target);
}

bool PlaylistController::playNext(int row)
{
    if (row < 0 || row >= static_cast<int>(item_rows_.size())) return false;
    if (player_ == nullptr) {
        setLastError(tr("播放器不可用"));
        return false;
    }

    const QString path = QString::fromStdString(item_rows_[row].path);
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        setLastError(tr("这一条的文件找不到了"));
        return false;
    }

    return player_->playNextUrl(QUrl::fromLocalFile(path));
}

bool PlaylistController::appendToQueue(int row)
{
    if (row < 0 || row >= static_cast<int>(item_rows_.size())) return false;
    if (player_ == nullptr) {
        setLastError(tr("播放器不可用"));
        return false;
    }

    const QString path = QString::fromStdString(item_rows_[row].path);
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        setLastError(tr("这一条的文件找不到了"));
        return false;
    }

    return player_->appendUrls({QUrl::fromLocalFile(path)});
}

}  // namespace mp3
