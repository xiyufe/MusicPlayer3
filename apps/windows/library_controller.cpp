// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// LibraryController implementation.
//
// The scan runs on a worker thread because it is the one operation on this page
// that can take minutes.  Everything the worker touches -- the scanner, its
// SQLite connection -- is created and destroyed inside the worker, so the GUI
// thread never shares a connection with it.  Results come back through queued
// signal emissions; the worker never touches a QObject field directly.
//
// Progress is reported as a percentage with one deliberate exception: during
// enumeration the total is unknown, so scanPercent() returns -1 and the page
// shows an indeterminate bar rather than a bar that jumps from 0% to 100%.

#include "library_controller.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QUrl>
#include <QVariant>

#include <algorithm>
#include <utility>

#include "app_storage.h"
#include "mp3/decoder.h"
#include "mp3/library.h"
#include "mp3/library_folders.h"
#include "mp3/library_scanner.h"
#include "mp3/settings.h"
#include "player_controller.h"

namespace mp3 {
namespace {

constexpr char kDatabaseName[] = "playlists.db";
constexpr char kScanOnStartKey[] = "library.scan_on_start";
constexpr char kDeleteFilesKey[] = "library.delete_files_on_removal";

/// Directory names that must not be walked: they are enormous, they never hold
/// user music, and expanding one by accident would hang the page.
bool is_walkable(const QString& name)
{
    static const QStringList skipped = {QStringLiteral("$Recycle.Bin"),
                                        QStringLiteral("System Volume Information"),
                                        QStringLiteral("node_modules"),
                                        QStringLiteral(".git")};
    return !skipped.contains(name);
}

}  // namespace

// ---------------------------------------------------------------------------
// LibraryFolderTreeModel::Node
// ---------------------------------------------------------------------------

struct LibraryFolderTreeModel::Node {
    QString path;   ///< normalised, '/' separators; empty for the virtual root
    QString name;   ///< leaf name, empty for the virtual root
    Node* parent = nullptr;
    std::vector<NodePtr> children;
    bool loaded = false;
    bool explicit_row = false;
    FolderCheckState state = FolderCheckState::Unchecked;
};

LibraryFolderTreeModel::LibraryFolderTreeModel(QObject* parent)
    : QAbstractItemModel(parent), root_(std::make_unique<Node>())
{
    root_->loaded = true;
}

LibraryFolderTreeModel::~LibraryFolderTreeModel() = default;

LibraryFolderTreeModel::Node* LibraryFolderTreeModel::node_for(const QModelIndex& index) const
{
    if (!index.isValid()) return root_.get();
    return static_cast<Node*>(index.internalPointer());
}

QModelIndex LibraryFolderTreeModel::index_for(const Node* node) const
{
    if (node == nullptr || node->parent == nullptr) return QModelIndex();
    const auto& siblings = node->parent->children;
    for (std::size_t i = 0; i < siblings.size(); ++i) {
        if (siblings[i].get() == node) {
            return createIndex(static_cast<int>(i), 0, const_cast<Node*>(node));
        }
    }
    return QModelIndex();
}

QModelIndex LibraryFolderTreeModel::index(int row, int column, const QModelIndex& parent) const
{
    if (column != 0 || row < 0) return QModelIndex();
    Node* parent_node = node_for(parent);
    if (parent_node == nullptr) return QModelIndex();
    const int count = static_cast<int>(parent_node->children.size());
    if (row >= count) return QModelIndex();
    return createIndex(row, column, parent_node->children[static_cast<std::size_t>(row)].get());
}

QModelIndex LibraryFolderTreeModel::parent(const QModelIndex& child) const
{
    if (!child.isValid()) return QModelIndex();
    Node* node = node_for(child);
    if (node == nullptr || node->parent == nullptr) return QModelIndex();
    return index_for(node->parent);
}

int LibraryFolderTreeModel::rowCount(const QModelIndex& parent) const
{
    if (parent.column() > 0) return 0;
    const Node* node = node_for(parent);
    return node == nullptr ? 0 : static_cast<int>(node->children.size());
}

int LibraryFolderTreeModel::columnCount(const QModelIndex&) const { return 1; }

bool LibraryFolderTreeModel::hasChildren(const QModelIndex& parent) const
{
    const Node* node = node_for(parent);
    if (node == nullptr) return false;
    if (node->loaded) return !node->children.empty();
    // Not read from disk yet: assume yes so the expander is offered.  A leaf
    // that turns out to be empty simply expands to nothing.
    return node->parent != nullptr || !node->path.isEmpty();
}

bool LibraryFolderTreeModel::canFetchMore(const QModelIndex& parent) const
{
    if (!parent.isValid()) return false;
    const Node* node = node_for(parent);
    return node != nullptr && !node->loaded;
}

void LibraryFolderTreeModel::fetchMore(const QModelIndex& parent)
{
    if (!parent.isValid()) return;
    Node* node = node_for(parent);
    if (node == nullptr || node->loaded) return;
    load_children(node);
}

void LibraryFolderTreeModel::load_children(Node* node)
{
    if (node == nullptr || node->loaded) return;
    node->loaded = true;

    const QString dir_path = node->path;
    QDir dir(dir_path);
    if (!dir.exists()) return;

    // QDir::Dirs | QDir::Hidden | QDir::System: hidden folders are included on
    // purpose (a library under AppData is normal), and NoDotAndDotDot keeps the
    // two entries that would otherwise recurse forever.
    const QFileInfoList entries = dir.entryInfoList(
        QDir::Dirs | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
        QDir::Name | QDir::IgnoreCase);

    std::vector<NodePtr> fresh;
    fresh.reserve(static_cast<std::size_t>(entries.size()));
    for (const QFileInfo& info : entries) {
        if (!is_walkable(info.fileName())) continue;
        auto child = std::make_unique<Node>();
        child->path = normalize_folder_path(info.absoluteFilePath().toStdString()).c_str();
        child->name = info.fileName();
        child->parent = node;
        child->explicit_row = explicit_paths_.contains(child->path);
        child->state = rules_.state_of(child->path.toStdString());
        fresh.push_back(std::move(child));
    }

    if (fresh.empty()) {
        emit dataChanged(index_for(node), index_for(node));
        return;
    }

    const QModelIndex parent_index = index_for(node);
    beginInsertRows(parent_index, 0, static_cast<int>(fresh.size()) - 1);
    node->children = std::move(fresh);
    endInsertRows();
}

void LibraryFolderTreeModel::apply_states(Node* node)
{
    if (node == nullptr) return;
    node->explicit_row = explicit_paths_.contains(node->path);
    node->state = rules_.state_of(node->path.toStdString());
    for (auto& child : node->children) apply_states(child.get());
}

void LibraryFolderTreeModel::refresh_check_states()
{
    apply_states(root_.get());
    // One dataChanged for the whole tree: every visible row may have changed
    // state, and enumerating them costs more than the rebuild the view does
    // anyway.
    const int count = rowCount(QModelIndex());
    if (count > 0) {
        emit dataChanged(index(0, 0), index(count - 1, 0),
                         {Qt::CheckStateRole, ExplicitRole});
    }
    // Children of loaded nodes are not covered by the root range.
    for (auto& child : root_->children) {
        const int child_count = static_cast<int>(child->children.size());
        if (child_count > 0) {
            emit dataChanged(index(0, 0, index_for(child.get())),
                             index(child_count - 1, 0, index_for(child.get())),
                             {Qt::CheckStateRole, ExplicitRole});
        }
    }
}

void LibraryFolderTreeModel::reset(const std::vector<LibraryFolder>& explicit_nodes)
{
    beginResetModel();

    explicit_paths_.clear();
    for (const LibraryFolder& node : explicit_nodes) {
        explicit_paths_.append(QString::fromStdString(normalize_folder_path(node.path)));
    }
    rules_.reset(explicit_nodes);

    root_ = std::make_unique<Node>();
    root_->loaded = true;

    // A root is an explicit node with no explicit ancestor.  Everything deeper
    // is reachable by expanding downwards; listing it here as well would show
    // the same directory twice.
    std::vector<const LibraryFolder*> roots;
    for (const LibraryFolder& node : explicit_nodes) {
        bool has_ancestor = false;
        for (const LibraryFolder& other : explicit_nodes) {
            if (&other == &node) continue;
            if (folder_is_descendant(node.path, other.path)) {
                has_ancestor = true;
                break;
            }
        }
        if (!has_ancestor) roots.push_back(&node);
    }

    std::sort(roots.begin(), roots.end(), [](const LibraryFolder* a, const LibraryFolder* b) {
        return QString::fromStdString(a->path).compare(QString::fromStdString(b->path),
                                                       Qt::CaseInsensitive) < 0;
    });

    for (const LibraryFolder* folder : roots) {
        auto node = std::make_unique<Node>();
        node->path = QString::fromStdString(normalize_folder_path(folder->path));
        node->parent = root_.get();
        node->explicit_row = true;
        node->state = rules_.state_of(folder->path);
        // The display name of a drive root is the whole path: "D:" alone would
        // read as a mystery row.
        const QString name = QFileInfo(node->path).fileName();
        node->name = name.isEmpty() ? node->path : name;
        root_->children.push_back(std::move(node));
    }

    endResetModel();
}

int LibraryFolderTreeModel::rootCount() const
{
    return root_ == nullptr ? 0 : static_cast<int>(root_->children.size());
}

QString LibraryFolderTreeModel::path_at(const QModelIndex& index) const
{
    const Node* node = node_for(index);
    return node == nullptr ? QString() : node->path;
}

void LibraryFolderTreeModel::invalidate(const QString& path)
{
    const QString key = QString::fromStdString(normalize_folder_path(path.toStdString()));
    // Walk what is loaded and drop the cache on the matching node.  Nothing
    // signals the view: the next expand re-reads and that is enough.
    std::vector<Node*> stack;
    for (auto& child : root_->children) stack.push_back(child.get());
    while (!stack.empty()) {
        Node* node = stack.back();
        stack.pop_back();
        if (node->path == key) {
            const QModelIndex node_index = index_for(node);
            if (!node->children.empty()) {
                beginRemoveRows(node_index, 0, static_cast<int>(node->children.size()) - 1);
                node->children.clear();
                endRemoveRows();
            }
            node->loaded = false;
            return;
        }
        for (auto& child : node->children) stack.push_back(child.get());
    }
}

void LibraryFolderTreeModel::invalidate_all()
{
    beginResetModel();
    for (auto& child : root_->children) {
        child->children.clear();
        child->loaded = false;
    }
    endResetModel();
}

QVariant LibraryFolderTreeModel::data(const QModelIndex& index, int role) const
{
    const Node* node = node_for(index);
    if (node == nullptr || node == root_.get()) return {};

    switch (role) {
        case Qt::DisplayRole:
        case NameRole:
            return node->name;
        case PathRole:
            return node->path;
        case ExplicitRole:
            return node->explicit_row;
        case Qt::CheckStateRole:
            // FolderCheckState and Qt::CheckState disagree about which value
            // means "partial" (1 vs 2), so translate rather than cast.
            switch (node->state) {
                case FolderCheckState::Checked:
                    return Qt::Checked;
                case FolderCheckState::Partial:
                    return Qt::PartiallyChecked;
                case FolderCheckState::Unchecked:
                    break;
            }
            return Qt::Unchecked;
        case Qt::ToolTipRole:
            return node->path;
        default:
            break;
    }
    return {};
}

QHash<int, QByteArray> LibraryFolderTreeModel::roleNames() const
{
    return {
        {PathRole, "path"},
        {NameRole, "name"},
        {ExplicitRole, "explicitRow"},
        {Qt::CheckStateRole, "checkState"},
        // TreeViewDelegate looks this up to decide whether to draw an expander.
        {Qt::DisplayRole, "display"},
    };
}

// ---------------------------------------------------------------------------
// LibraryGroupModel
// ---------------------------------------------------------------------------

LibraryGroupModel::LibraryGroupModel(QObject* parent) : QAbstractListModel(parent) {}

int LibraryGroupModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(groups_.size());
}

QVariant LibraryGroupModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid()) return {};
    const int row = index.row();
    if (row < 0 || row >= static_cast<int>(groups_.size())) return {};
    const LibraryGroup& group = groups_[static_cast<std::size_t>(row)];

    switch (role) {
        case IdRole:
            return QVariant::fromValue(group.id);
        case NameRole:
            return QString::fromStdString(group.name);
        case DetailRole:
            return QString::fromStdString(group.detail);
        case CountRole:
            return group.track_count;
        case Qt::DisplayRole:
            return QString::fromStdString(group.name);
        default:
            return {};
    }
}

QHash<int, QByteArray> LibraryGroupModel::roleNames() const
{
    return {
        {IdRole, "groupId"},
        {NameRole, "groupName"},
        {DetailRole, "groupDetail"},
        {CountRole, "groupCount"},
    };
}

void LibraryGroupModel::reset(std::vector<LibraryGroup> groups)
{
    beginResetModel();
    groups_ = std::move(groups);
    endResetModel();
}

// ---------------------------------------------------------------------------
// LibraryTrackModel
// ---------------------------------------------------------------------------

LibraryTrackModel::LibraryTrackModel(QObject* parent) : QAbstractListModel(parent) {}

int LibraryTrackModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(rows_.size());
}

QVariant LibraryTrackModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid()) return {};
    const int row = index.row();
    if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
    const TrackInfo& track = rows_[static_cast<std::size_t>(row)];

    switch (role) {
        case IdRole:
            return QVariant::fromValue(track.id);
        case TitleRole:
            return QString::fromStdString(track.title);
        case ArtistRole:
            return QString::fromStdString(track.artist);
        case AlbumRole:
            return QString::fromStdString(track.album);
        case DurationRole:
            return QVariant::fromValue(track.duration_ms);
        case DurationTextRole: {
            // m:ss, matching the player bar: a list where one column said
            // "0:03:12" and the bar said "3:12" reads as two different numbers.
            const std::int64_t seconds = track.duration_ms / 1000;
            return QStringLiteral("%1:%2")
                .arg(seconds / 60)
                .arg(seconds % 60, 2, 10, QLatin1Char('0'));
        }
        case YearRole:
            return track.year;
        case GenreRole:
            return QString::fromStdString(track.genre);
        case RatingRole:
            return track.rating;
        case CodecRole:
            return QString::fromStdString(track.codec);
        case BitrateRole:
            return track.bitrate;
        case PathRole:
            return QString::fromStdString(track.path);
        case HasFileRole:
            return track.has_local_file;
        case TrackNoRole:
            return track.track_no;
        case Qt::DisplayRole:
            return QString::fromStdString(track.title);
        default:
            return {};
    }
}

QHash<int, QByteArray> LibraryTrackModel::roleNames() const
{
    return {
        {IdRole, "trackId"},         {TitleRole, "trackTitle"},
        {ArtistRole, "trackArtist"}, {AlbumRole, "trackAlbum"},
        {DurationRole, "trackDurationMs"},
        {DurationTextRole, "trackDurationText"},
        {YearRole, "trackYear"},     {GenreRole, "trackGenre"},
        {RatingRole, "trackRating"}, {CodecRole, "trackCodec"},
        {BitrateRole, "trackBitrate"},
        {PathRole, "trackPath"},     {HasFileRole, "trackHasFile"},
        {TrackNoRole, "trackNo"},
    };
}

void LibraryTrackModel::reset(std::vector<TrackInfo> rows, int total)
{
    beginResetModel();
    rows_ = std::move(rows);
    total_ = total;
    endResetModel();
    report_size();
}

void LibraryTrackModel::append(std::vector<TrackInfo> rows, int total)
{
    if (rows.empty()) {
        total_ = total;
        return;
    }
    const int first = static_cast<int>(rows_.size());
    beginInsertRows(QModelIndex(), first, first + static_cast<int>(rows.size()) - 1);
    rows_.insert(rows_.end(), std::make_move_iterator(rows.begin()),
                 std::make_move_iterator(rows.end()));
    total_ = total;
    endInsertRows();
    report_size();
}

qint64 LibraryTrackModel::estimated_bytes() const
{
    // std::string objects are counted at sizeof(std::string) by the vector; the
    // characters they point at live on the heap and are counted separately.
    // Anything that holds a std::vector or a container itself (the paths, the
    // artwork) is not in TrackInfo and not counted here.
    qint64 bytes = static_cast<qint64>(rows_.capacity() * sizeof(TrackInfo));
    for (const TrackInfo& row : rows_) {
        bytes += static_cast<qint64>(row.fingerprint.size() + row.title.size()
                                     + row.artist.size() + row.album.size()
                                     + row.path.size() + row.work_key.size()
                                     + row.genre.size() + row.codec.size());
    }
    return bytes;
}

void LibraryTrackModel::report_size() const
{
    // Off by default: a table that logs on every filter change is noise in a
    // release build.  Run with MP3_MEM_REPORT=1 to answer "is the model itself
    // the memory problem", which is the question a profiler answers more slowly.
    if (!qEnvironmentVariableIsSet("MP3_MEM_REPORT")) return;
    qInfo("track model: %lld rows, ~%lld KiB of strings and rows",
          static_cast<long long>(rows_.size()),
          static_cast<long long>(estimated_bytes() / 1024));
}

// ---------------------------------------------------------------------------
// LibraryController
// ---------------------------------------------------------------------------

struct LibraryController::Impl {
    std::unique_ptr<LibraryFolderStore> folders;
    std::unique_ptr<SettingsStore> settings;
    /// A second, independent connection for the reading side.  Sharing one
    /// with the scanner would mean the browser blocks while a scan holds the
    /// write lock; WAL lets readers proceed on their own connection.
    std::unique_ptr<LibraryStore> library;
    LibraryFolderTreeModel model;

    LibraryGroupModel groups;
    LibraryTrackModel tracks;

    PlayerController* player = nullptr;

    QString db_path;
    QString error;
    QString status;

    std::thread worker;
    std::atomic<bool> cancel{false};
    std::atomic<bool> running{false};

    double percent = 0.0;
    bool scan_on_start = false;
    bool delete_files_on_removal = false;
    bool has_folders = false;
    int folder_count = 0;

    // --- Browsing state -----------------------------------------------------
    // Everything needed to rebuild the query lives here, so the model can be
    // refreshed without the view having to remember its own filters.
    int view_kind = 0;  // 0 = all tracks, 1 = artist, 2 = album, 3 = genre, 4 = year,
                        // 5 = folder
    QString view_title;
    qint64 view_artist_id = 0;
    qint64 view_album_id = 0;
    QString view_genre;
    int view_year = 0;
    QString view_folder;

    TrackSort sort = TrackSort::Title;
    bool ascending = true;
    QString search_text;
    int current_track = -1;

    /// Loaded page size.  One screenful is ~40 rows at 32 px; 200 leaves room
    /// to scroll two full screens before the next fetch.
    static constexpr int kPageSize = 200;

    [[nodiscard]] TrackQuery build_query(int offset, int limit) const
    {
        TrackQuery query;
        query.sort = sort;
        query.ascending = ascending;
        query.offset = offset;
        query.limit = limit;
        query.only_present = true;
        switch (view_kind) {
            case 1:
                query.filter = TrackFilter::Artist;
                query.artist_id = view_artist_id;
                break;
            case 2:
                query.filter = TrackFilter::Album;
                query.album_id = view_album_id;
                break;
            case 3:
                query.filter = TrackFilter::Genre;
                query.genre = view_genre.toStdString();
                break;
            case 4:
                query.filter = TrackFilter::Year;
                query.year = view_year;
                break;
            case 5:
                query.filter = TrackFilter::Folder;
                query.folder = view_folder.toStdString();
                break;
            default:
                query.filter = TrackFilter::All;
                break;
        }
        // A search narrows whatever view is open rather than replacing it, so
        // typing in the box while an artist is selected searches that artist.
        query.search = search_text.toStdString();
        return query;
    }
};

LibraryController::LibraryController(QObject* parent)
    : QObject(parent), impl_(std::make_unique<Impl>())
{
}

LibraryController::~LibraryController()
{
    impl_->cancel.store(true);
    if (impl_->worker.joinable()) impl_->worker.join();
}

void LibraryController::start()
{
    impl_->db_path = resolve_storage_path(QString::fromLatin1(kDatabaseName), nullptr);
    if (impl_->db_path.isEmpty()) {
        setLastError(tr("找不到可写的数据目录"));
        return;
    }

    impl_->folders = std::make_unique<LibraryFolderStore>();
    const Status folder_status = impl_->folders->open(impl_->db_path.toStdString());
    if (!folder_status.ok()) {
        setLastError(tr("曲库数据库打不开：%1")
                         .arg(QString::fromStdString(folder_status.describe())));
        return;
    }

    impl_->settings = std::make_unique<SettingsStore>();
    const Status settings_status = impl_->settings->open(impl_->db_path.toStdString());
    if (!settings_status.ok()) {
        // Not fatal: the page still works, it just cannot remember its switch.
        setLastError(tr("设置存储打不开：%1")
                         .arg(QString::fromStdString(settings_status.describe())));
    } else {
        bool value = false;
        impl_->settings->get_bool(kScanOnStartKey, false, value);
        impl_->scan_on_start = value;
        impl_->settings->get_bool(kDeleteFilesKey, false, value);
        impl_->delete_files_on_removal = value;
    }

    reload();
    emit scanningChanged();
    emit scanOnStartChanged();
    emit deleteFilesOnRemovalChanged();

    // The reading side gets its own connection.  Opening it after the folder
    // store keeps the "cannot write the folder list" error the one the page
    // reports first, because without folders nothing can be scanned anyway.
    impl_->library = std::make_unique<LibraryStore>();
    const Status library_status = impl_->library->open(impl_->db_path.toStdString());
    if (!library_status.ok()) {
        setLastError(tr("曲库打不开：%1")
                         .arg(QString::fromStdString(library_status.describe())));
        impl_->library.reset();
        return;
    }
    impl_->view_title = tr("全部曲目");
    emit viewChanged();
    refreshTracks();
}

bool LibraryController::isAvailable() const
{
    return impl_->folders != nullptr && impl_->folders->is_open();
}

QAbstractItemModel* LibraryController::folders() { return &impl_->model; }

bool LibraryController::scanning() const { return impl_->running.load(); }

double LibraryController::scanPercent() const { return impl_->percent; }

QString LibraryController::scanStatus() const { return impl_->status; }

bool LibraryController::scanOnStart() const { return impl_->scan_on_start; }

bool LibraryController::deleteFilesOnRemoval() const { return impl_->delete_files_on_removal; }

bool LibraryController::hasFolders() const { return impl_->has_folders; }

int LibraryController::folderCount() const { return impl_->folder_count; }

QString LibraryController::lastError() const { return impl_->error; }

QString LibraryController::storagePath() const { return impl_->db_path; }

void LibraryController::reload()
{
    if (!isAvailable()) return;
    std::vector<LibraryFolder> nodes;
    const Status status = impl_->folders->load(nodes);
    if (!status.ok()) {
        setLastError(tr("读取曲库文件夹失败：%1")
                         .arg(QString::fromStdString(status.describe())));
        return;
    }
    impl_->has_folders = !nodes.empty();
    impl_->model.reset(nodes);
    // Counted after reset(), from the model's roots: an explicit row can be a
    // *cancelled* subfolder, and calling that an added folder would make the
    // hint read "3 folders" after the user added two and unchecked one child.
    impl_->folder_count = impl_->model.rootCount();
    emit foldersChanged();
}

void LibraryController::addFolderPath(const QString& path)
{
    if (!isAvailable() || path.isEmpty()) return;
    // Adding a folder always means "include it".  Merging into an existing
    // ancestor is handled by LibraryFolderStore::set_checked, which drops the
    // explicit descendants of the node it writes.
    const Status status = impl_->folders->set_checked(path.toStdString(), true);
    if (!status.ok()) {
        setLastError(tr("添加文件夹失败：%1").arg(QString::fromStdString(status.describe())));
        return;
    }
    reload();
}

void LibraryController::addFolder(const QUrl& url)
{
    const QString local = url.isLocalFile() ? url.toLocalFile() : url.toString();
    addFolderPath(local);
}

void LibraryController::removeFolder(const QString& path)
{
    if (!isAvailable() || path.isEmpty()) return;
    const Status status = impl_->folders->clear(path.toStdString());
    if (!status.ok() && status.code() != ErrorCode::NotFound) {
        setLastError(tr("移除文件夹失败：%1").arg(QString::fromStdString(status.describe())));
        return;
    }
    reload();
}

void LibraryController::setFolderChecked(const QString& path, bool checked)
{
    if (!isAvailable() || path.isEmpty()) return;
    const Status status = impl_->folders->set_checked(path.toStdString(), checked);
    if (!status.ok()) {
        setLastError(tr("更新文件夹失败：%1").arg(QString::fromStdString(status.describe())));
        return;
    }
    reload();
}

void LibraryController::setScanOnStart(bool value)
{
    if (impl_->scan_on_start == value) return;
    impl_->scan_on_start = value;
    if (impl_->settings && impl_->settings->is_open()) {
        const Status status =
            impl_->settings->set_bool(kScanOnStartKey, value, SettingScope::Device);
        if (!status.ok()) {
            setLastError(tr("保存设置失败：%1").arg(QString::fromStdString(status.describe())));
        }
    }
    emit scanOnStartChanged();
}

void LibraryController::setDeleteFilesOnRemoval(bool value)
{
    if (impl_->delete_files_on_removal == value) return;
    impl_->delete_files_on_removal = value;
    if (impl_->settings && impl_->settings->is_open()) {
        const Status status =
            impl_->settings->set_bool(kDeleteFilesKey, value, SettingScope::Shared);
        if (!status.ok()) {
            setLastError(tr("保存设置失败：%1").arg(QString::fromStdString(status.describe())));
        }
    }
    emit deleteFilesOnRemovalChanged();
}

void LibraryController::clearError()
{
    if (impl_->error.isEmpty()) return;
    impl_->error.clear();
    emit lastErrorChanged();
}

void LibraryController::setLastError(const QString& message)
{
    if (impl_->error == message) return;
    impl_->error = message;
    emit lastErrorChanged();
}

void LibraryController::publishProgress(const ScanProgress& progress)
{
    impl_->status = QString::fromStdString(progress.current_path);

    switch (progress.phase) {
        case ScanPhase::Idle:
            impl_->percent = 0.0;
            break;
        case ScanPhase::Enumerating:
            // Total unknown while walking: -1 asks the page for an
            // indeterminate bar instead of a lie.
            impl_->percent = -1.0;
            break;
        case ScanPhase::Reconciling:
            impl_->percent = 5.0;
            break;
        case ScanPhase::Registering: {
            const double total = static_cast<double>(std::max<std::size_t>(1, progress.files_seen));
            const double done = static_cast<double>(progress.files_done);
            impl_->percent = 10.0 + 85.0 * std::min(1.0, done / total);
            break;
        }
        case ScanPhase::Refreshing:
            impl_->percent = 97.0;
            break;
        case ScanPhase::Finished:
            impl_->percent = 100.0;
            break;
    }
    emit scanProgressChanged();
}

void LibraryController::startScan()
{
    if (impl_->running.load()) return;
    if (!isAvailable()) {
        setLastError(tr("曲库不可用"));
        return;
    }
    if (!impl_->has_folders) {
        setLastError(tr("还没有添加曲库文件夹"));
        return;
    }

    impl_->cancel.store(false);
    impl_->running.store(true);
    impl_->percent = 0.0;
    impl_->status.clear();
    emit scanningChanged();
    emit scanProgressChanged();

    const std::string db_path = impl_->db_path.toStdString();
    // The previous worker is joined before a new one starts; two scans writing
    // the same tables would be a self-inflicted lock timeout.
    if (impl_->worker.joinable()) impl_->worker.join();

    impl_->worker = std::thread([this, db_path]() {
        LibraryScanner scanner;
        const Status opened = scanner.open(db_path);
        if (!opened.ok()) {
            const QString message = tr("扫描器打不开数据库：%1")
                                        .arg(QString::fromStdString(opened.describe()));
            QMetaObject::invokeMethod(
                this,
                [this, message]() {
                    impl_->running.store(false);
                    setLastError(message);
                    emit scanningChanged();
                },
                Qt::QueuedConnection);
            return;
        }

        ScanResult result;
        const Status status = scanner.scan(
            &impl_->cancel,
            [this](const ScanProgress& progress) {
                // Copy what the GUI needs; the scanner reuses its instance.
                const ScanProgress copy = progress;
                QMetaObject::invokeMethod(
                    this, [this, copy]() { publishProgress(copy); }, Qt::QueuedConnection);
            },
            result);

        const QString failure = status.ok() ? QString()
                                            : QString::fromStdString(status.describe());
        const int new_files = static_cast<int>(result.new_files);
        const int renamed = static_cast<int>(result.renamed_files);
        const int updated = static_cast<int>(result.updated_files);
        const int missing = static_cast<int>(result.missing_files);
        const bool cancelled = result.cancelled;

        QMetaObject::invokeMethod(
            this,
            [this, failure, new_files, renamed, updated, missing, cancelled]() {
                impl_->running.store(false);
                impl_->percent = 100.0;
                if (!failure.isEmpty()) setLastError(failure);
                // Cached listings are dropped: a folder created during the scan
                // is exactly the one the user is about to look for.
                impl_->model.invalidate_all();
                emit scanningChanged();
                emit scanProgressChanged();
                // The browser has to re-read: the scan just added or removed
                // rows underneath whatever view was open.
                refreshTracks();
                emit scanFinished(new_files, renamed, updated, missing, cancelled);
            },
            Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------------------
// Browsing
// ---------------------------------------------------------------------------

QAbstractItemModel* LibraryController::groupModel() { return &impl_->groups; }

QAbstractItemModel* LibraryController::trackModel() { return &impl_->tracks; }

int LibraryController::viewKind() const { return impl_->view_kind; }

QString LibraryController::viewTitle() const { return impl_->view_title; }

int LibraryController::trackTotal() const { return impl_->tracks.total(); }

int LibraryController::trackCount() const
{
    return static_cast<int>(impl_->tracks.rows().size());
}

int LibraryController::sortColumn() const { return static_cast<int>(impl_->sort); }

bool LibraryController::sortAscending() const { return impl_->ascending; }

QString LibraryController::searchText() const { return impl_->search_text; }

int LibraryController::currentTrackIndex() const { return impl_->current_track; }

void LibraryController::setPlayerController(PlayerController* player)
{
    impl_->player = player;
}

void LibraryController::loadGroups(int kind)
{
    if (!impl_->library || !impl_->library->is_open()) {
        impl_->groups.reset({});
        emit groupModelChanged();
        return;
    }
    if (kind < static_cast<int>(GroupKind::Artist) || kind > static_cast<int>(GroupKind::Year)) {
        impl_->groups.reset({});
        emit groupModelChanged();
        return;
    }
    std::vector<LibraryGroup> rows;
    const Status status =
        impl_->library->load_groups(static_cast<GroupKind>(kind), rows);
    if (!status.ok()) {
        setLastError(tr("读取分类失败：%1").arg(QString::fromStdString(status.describe())));
        impl_->groups.reset({});
    } else {
        impl_->groups.reset(std::move(rows));
    }
    emit groupModelChanged();
}

QVariantList LibraryController::browseGroups(int kind)
{
    QVariantList out;
    if (!impl_->library || !impl_->library->is_open()) return out;
    if (kind < static_cast<int>(GroupKind::Artist) || kind > static_cast<int>(GroupKind::Year)) {
        return out;
    }
    std::vector<LibraryGroup> rows;
    const Status status = impl_->library->load_groups(static_cast<GroupKind>(kind), rows);
    if (!status.ok()) {
        setLastError(tr("读取分类失败：%1").arg(QString::fromStdString(status.describe())));
        return out;
    }
    out.reserve(static_cast<qsizetype>(rows.size()));
    for (const LibraryGroup& group : rows) {
        QVariantMap map;
        map.insert(QStringLiteral("id"), QVariant::fromValue<qint64>(group.id));
        map.insert(QStringLiteral("name"), QString::fromStdString(group.name));
        map.insert(QStringLiteral("detail"), QString::fromStdString(group.detail));
        map.insert(QStringLiteral("detailId"), QVariant::fromValue<qint64>(group.detail_id));
        map.insert(QStringLiteral("count"), group.track_count);
        out.push_back(map);
    }
    return out;
}

void LibraryController::refreshTracks()
{
    if (!impl_->library || !impl_->library->is_open()) {
        impl_->tracks.reset({}, 0);
        impl_->current_track = -1;
        emit trackModelChanged();
        emit currentTrackChanged();
        return;
    }
    std::vector<TrackInfo> rows;
    int total = 0;
    const TrackQuery query = impl_->build_query(0, Impl::kPageSize);
    const Status status = impl_->library->query_tracks(query, rows, total);
    if (!status.ok()) {
        setLastError(tr("读取曲目失败：%1").arg(QString::fromStdString(status.describe())));
        impl_->tracks.reset({}, 0);
    } else {
        impl_->tracks.reset(std::move(rows), total);
    }
    impl_->current_track = -1;
    emit trackModelChanged();
    emit currentTrackChanged();
}

void LibraryController::loadMoreTracks()
{
    if (!impl_->library || !impl_->library->is_open()) return;
    const int have = static_cast<int>(impl_->tracks.rows().size());
    if (have >= impl_->tracks.total()) return;

    std::vector<TrackInfo> rows;
    int total = 0;
    const TrackQuery query = impl_->build_query(have, Impl::kPageSize);
    const Status status = impl_->library->query_tracks(query, rows, total);
    if (!status.ok()) {
        setLastError(tr("读取曲目失败：%1").arg(QString::fromStdString(status.describe())));
        return;
    }
    impl_->tracks.append(std::move(rows), total);
    emit trackModelChanged();
}

void LibraryController::showAllTracks()
{
    impl_->view_kind = 0;
    impl_->view_artist_id = 0;
    impl_->view_album_id = 0;
    impl_->view_genre.clear();
    impl_->view_year = 0;
    impl_->view_folder.clear();
    impl_->view_title = tr("全部曲目");
    emit viewChanged();
    refreshTracks();
}

void LibraryController::showArtist(qint64 artistId, const QString& name)
{
    impl_->view_kind = 1;
    impl_->view_artist_id = artistId;
    impl_->view_album_id = 0;
    impl_->view_genre.clear();
    impl_->view_year = 0;
    impl_->view_folder.clear();
    impl_->view_title = name;
    emit viewChanged();
    refreshTracks();
}

void LibraryController::showAlbum(qint64 albumId, const QString& title)
{
    impl_->view_kind = 2;
    impl_->view_artist_id = 0;
    impl_->view_album_id = albumId;
    impl_->view_genre.clear();
    impl_->view_year = 0;
    impl_->view_folder.clear();
    impl_->view_title = title;
    emit viewChanged();
    refreshTracks();
}

void LibraryController::showGenre(const QString& genre)
{
    impl_->view_kind = 3;
    impl_->view_artist_id = 0;
    impl_->view_album_id = 0;
    impl_->view_genre = genre;
    impl_->view_year = 0;
    impl_->view_folder.clear();
    impl_->view_title = genre.isEmpty() ? tr("未分类") : genre;
    emit viewChanged();
    refreshTracks();
}

void LibraryController::showYear(const QString& year)
{
    impl_->view_kind = 4;
    impl_->view_artist_id = 0;
    impl_->view_album_id = 0;
    impl_->view_genre.clear();
    impl_->view_year = year.toInt();
    impl_->view_folder.clear();
    impl_->view_title = year;
    emit viewChanged();
    refreshTracks();
}

void LibraryController::showFolder(const QString& path)
{
    impl_->view_kind = 5;
    impl_->view_artist_id = 0;
    impl_->view_album_id = 0;
    impl_->view_genre.clear();
    impl_->view_year = 0;
    impl_->view_folder = path;
    // The last segment is what belongs in the title bar; the full path would
    // push everything else off it.
    impl_->view_title = path.isEmpty() ? tr("全部曲目") : QDir(path).dirName();
    if (impl_->view_title.isEmpty()) impl_->view_title = path;
    emit viewChanged();
    refreshTracks();
}

void LibraryController::setSort(int column, bool ascending)
{
    if (column < 0 || column > static_cast<int>(TrackSort::Rating)) return;
    const TrackSort requested = static_cast<TrackSort>(column);
    if (impl_->sort == requested && impl_->ascending == ascending) return;
    impl_->sort = requested;
    impl_->ascending = ascending;
    emit sortChanged();
    refreshTracks();
}

void LibraryController::toggleSort(int column)
{
    if (column < 0 || column > static_cast<int>(TrackSort::Rating)) return;
    const TrackSort requested = static_cast<TrackSort>(column);
    // Clicking the current column flips it; clicking another starts ascending,
    // which is what every file manager does and therefore what a user expects.
    setSort(column, (impl_->sort == requested) ? !impl_->ascending : true);
}

void LibraryController::setSearchText(const QString& text)
{
    if (impl_->search_text == text) return;
    impl_->search_text = text;
    emit searchChanged();
    refreshTracks();
}

void LibraryController::playRow(int index, bool shuffle)
{
    if (!impl_->player) return;
    const std::vector<TrackInfo>& rows = impl_->tracks.rows();
    if (index < 0 || index >= static_cast<int>(rows.size())) return;

    const std::int64_t tapped_id = rows[static_cast<std::size_t>(index)].id;

    // The queue is the whole category, not the pages read so far.  Scrolling
    // decides what is on screen; it must not decide what plays next, or a
    // 1642-row list stops after the 200 that happen to be loaded.  The rows
    // already in hand are only used to find *which* track was tapped -- its id,
    // not its position -- and the full set is read with the same filter, sort
    // and search text the table is showing.
    std::vector<TrackInfo> all;
    const int total = impl_->tracks.total();
    if (total > 0 && impl_->library && impl_->library->is_open()) {
        int counted = 0;
        const TrackQuery query = impl_->build_query(0, total);
        const Status status = impl_->library->query_tracks(query, all, counted);
        if (!status.ok()) {
            setLastError(tr("读取曲目失败：%1").arg(QString::fromStdString(status.describe())));
            all.clear();
        }
    }
    const std::vector<TrackInfo>& source = all.empty() ? rows : all;

    // The queue is built from playable rows only, so a listed row without a
    // file must not shift the target index: recount against that filtered list.
    QStringList paths;
    paths.reserve(static_cast<int>(source.size()));
    int target = -1;
    for (int i = 0; i < static_cast<int>(source.size()); ++i) {
        const TrackInfo& track = source[static_cast<std::size_t>(i)];
        if (!track.has_local_file || track.path.empty()) continue;
        if (track.id == tapped_id) target = static_cast<int>(paths.size());
        paths.append(QString::fromStdString(track.path));
    }
    if (target < 0) return;  // The clicked row itself has no file.

    impl_->current_track = index;
    emit currentTrackChanged();
    impl_->player->setShuffle(shuffle);
    impl_->player->playWithQueue(paths, target);
}

void LibraryController::setTrackRating(int index, int rating)
{
    if (!impl_->library || !impl_->library->is_open()) return;
    const std::vector<TrackInfo>& rows = impl_->tracks.rows();
    if (index < 0 || index >= static_cast<int>(rows.size())) return;
    const std::int64_t id = rows[static_cast<std::size_t>(index)].id;
    const int clamped = std::max(0, std::min(5, rating));
    const Status status = impl_->library->set_track_rating(id, clamped);
    if (!status.ok()) {
        setLastError(tr("保存评分失败：%1").arg(QString::fromStdString(status.describe())));
        return;
    }
    // Re-query instead of patching the row in place: when the list is sorted by
    // rating the edited row moves, and the page boundary moves with it.
    refreshTracks();
}

QStringList LibraryController::trackPaths(const QVariantList& rows) const
{
    const std::vector<TrackInfo>& all = impl_->tracks.rows();
    QStringList paths;
    paths.reserve(rows.size());
    for (const QVariant& value : rows) {
        const int index = value.toInt();
        if (index < 0 || index >= static_cast<int>(all.size())) continue;
        const TrackInfo& track = all[static_cast<std::size_t>(index)];
        if (!track.has_local_file || track.path.empty()) continue;
        paths.append(QString::fromStdString(track.path));
    }
    return paths;
}

int LibraryController::deleteTracks(const QVariantList& rows)
{
    if (!impl_->library || !impl_->library->is_open()) return 0;

    const std::vector<TrackInfo>& all = impl_->tracks.rows();
    std::vector<std::int64_t> ids;
    std::vector<QString> files;
    ids.reserve(rows.size());
    for (const QVariant& value : rows) {
        const int index = value.toInt();
        if (index < 0 || index >= static_cast<int>(all.size())) continue;
        const TrackInfo& track = all[static_cast<std::size_t>(index)];
        ids.push_back(track.id);
        if (!track.path.empty()) files.push_back(QString::fromStdString(track.path));
    }
    if (ids.empty()) return 0;
    return removeTracksById(ids, files);
}

int LibraryController::deleteTrackIds(const QVariantList& rows)
{
    if (!impl_->library || !impl_->library->is_open()) return 0;

    std::vector<std::int64_t> ids;
    std::vector<QString> files;
    ids.reserve(rows.size());
    for (const QVariant& value : rows) {
        const qint64 id = value.toLongLong();
        if (id <= 0) continue;
        ids.push_back(static_cast<std::int64_t>(id));
        // The file path is only needed when the setting asks for it, and the
        // caller already has it -- but reading it here keeps one code path.
        TrackInfo track;
        if (impl_->delete_files_on_removal
            && impl_->library->load_track(id, track).ok() && !track.path.empty()) {
            files.push_back(QString::fromStdString(track.path));
        }
    }
    if (ids.empty()) return 0;
    return removeTracksById(ids, files);
}

int LibraryController::removeTracksById(const std::vector<std::int64_t>& ids,
                                        const std::vector<QString>& files)
{
    int removed = 0;
    const Status status = impl_->library->delete_tracks(ids, removed);
    if (!status.ok()) {
        setLastError(tr("从曲库删除失败：%1").arg(QString::fromStdString(status.describe())));
        return 0;
    }

    // The file goes only after the rows are gone, and only when the setting is
    // on.  Doing it the other way round would delete the audio and then fail to
    // update the database, which is the one order a user cannot recover from.
    // A file that refuses to delete is reported but does not undo the removal:
    // the row is already gone, and the next scan will find the file again --
    // which is the honest outcome, and the same one as deleting from the library
    // without this setting.
    if (impl_->delete_files_on_removal) {
        QStringList refused;
        for (const QString& file : files) {
            if (!QFile::exists(file)) continue;
            if (!QFile::remove(file)) refused.append(file);
        }
        if (!refused.isEmpty()) {
            setLastError(tr("以下文件无法删除，已从曲库移除但文件仍在：%1")
                             .arg(refused.join(QStringLiteral("；"))));
        }
    }

    // Re-query because the visible list just lost rows.  Playlist entries that
    // pointed at them fell back to their ref_* snapshot (ON DELETE SET NULL).
    refreshTracks();
    return removed;
}

int LibraryController::clearLibrary()
{
    if (!impl_->library || !impl_->library->is_open()) return -1;

    int removed = 0;
    const Status status = impl_->library->clear_library(removed);
    if (!status.ok()) {
        setLastError(tr("清空曲库失败：%1").arg(QString::fromStdString(status.describe())));
        return -1;
    }

    // Everything the page shows came from the tables that just went away, so
    // reload rather than patch: the group list, the folder tree and the track
    // list all have to be re-read anyway.
    reload();
    impl_->view_title = tr("全部曲目");
    emit viewChanged();
    refreshTracks();
    return removed;
}

namespace {

/// One tree row for a track: the fields GroupTree paints.  Shared by
/// albumTracks() and artistTracks() so the two cannot drift apart.
QVariantMap track_tree_row(const TrackInfo& track)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), QVariant::fromValue<qint64>(track.id));
    map.insert(QStringLiteral("title"), QString::fromStdString(track.title));
    const int seconds = static_cast<int>(track.duration_ms / 1000);
    map.insert(QStringLiteral("durationText"),
               QStringLiteral("%1:%2")
                   .arg(seconds / 60)
                   .arg(seconds % 60, 2, 10, QLatin1Char('0')));
    map.insert(QStringLiteral("path"), QString::fromStdString(track.path));
    map.insert(QStringLiteral("missing"), !track.has_local_file);
    map.insert(QStringLiteral("no"), track.track_no);
    map.insert(QStringLiteral("album"), QString::fromStdString(track.album));
    return map;
}

}  // namespace

QVariantList LibraryController::albumTracks(qint64 albumId, qint64 artistId)
{
    QVariantList out;
    if (!impl_->library || !impl_->library->is_open()) return out;
    if (albumId <= 0) return out;

    // One query with a limit chosen for albums, not for the table: a box set is
    // a few hundred tracks and the tree shows them all, while the table's
    // kPageSize exists to keep a 100k-track scroll cheap.  The rows are then
    // sorted by disc/track here because TrackSort has no such column -- it
    // enumerates the table's sortable headers, and "track number" is not one.
    TrackQuery query;
    query.filter = artistId > 0 ? TrackFilter::AlbumArtist : TrackFilter::Album;
    query.album_id = albumId;
    query.artist_id = artistId;
    query.sort = TrackSort::Title;
    query.ascending = true;
    query.offset = 0;
    query.limit = 1000;
    query.only_present = true;

    std::vector<TrackInfo> rows;
    int total = 0;
    const Status status = impl_->library->query_tracks(query, rows, total);
    if (!status.ok()) {
        setLastError(tr("读取专辑曲目失败：%1").arg(QString::fromStdString(status.describe())));
        return out;
    }

    std::sort(rows.begin(), rows.end(), [](const TrackInfo& a, const TrackInfo& b) {
        if (a.disc_no != b.disc_no) return a.disc_no < b.disc_no;
        if (a.track_no != b.track_no) return a.track_no < b.track_no;
        return a.title < b.title;
    });

    out.reserve(static_cast<qsizetype>(rows.size()));
    for (const TrackInfo& track : rows) out.push_back(track_tree_row(track));
    return out;
}

QVariantList LibraryController::artistTracks(qint64 artistId)
{
    QVariantList out;
    if (!impl_->library || !impl_->library->is_open()) return out;
    if (artistId <= 0) return out;

    // The artist view lists their whole output at once, so the limit is sized
    // for a discography rather than a release.  Ordering is album, disc, track:
    // read as a shelf it makes sense, and reading one artist's songs is exactly
    // when that order is wanted.
    TrackQuery query;
    query.filter = TrackFilter::Artist;
    query.artist_id = artistId;
    query.sort = TrackSort::Title;
    query.ascending = true;
    query.offset = 0;
    query.limit = 5000;
    query.only_present = true;

    std::vector<TrackInfo> rows;
    int total = 0;
    const Status status = impl_->library->query_tracks(query, rows, total);
    if (!status.ok()) {
        setLastError(tr("读取艺术家曲目失败：%1").arg(QString::fromStdString(status.describe())));
        return out;
    }

    std::sort(rows.begin(), rows.end(), [](const TrackInfo& a, const TrackInfo& b) {
        if (a.album != b.album) return a.album < b.album;
        if (a.disc_no != b.disc_no) return a.disc_no < b.disc_no;
        if (a.track_no != b.track_no) return a.track_no < b.track_no;
        return a.title < b.title;
    });

    out.reserve(static_cast<qsizetype>(rows.size()));
    for (const TrackInfo& track : rows) out.push_back(track_tree_row(track));
    return out;
}

namespace {

/// One folder row: what the hierarchy screen paints.  `trackCount` and
/// `durationMs` cover the whole subtree, because the row is read as "how much
/// music is in here", not "how much is in this one directory".
QVariantMap folder_row(const LibraryFolderEntry& entry)
{
    QVariantMap map;
    map.insert(QStringLiteral("name"), QString::fromStdString(entry.name));
    map.insert(QStringLiteral("path"), QString::fromStdString(entry.path));
    map.insert(QStringLiteral("trackCount"), entry.track_count);
    map.insert(QStringLiteral("durationMs"), QVariant::fromValue<qint64>(entry.duration_ms));
    return map;
}

}  // namespace

QVariantList LibraryController::folderRoots()
{
    QVariantList out;
    if (!impl_->library || !impl_->library->is_open()) return out;

    std::vector<LibraryFolderEntry> roots;
    const Status status = impl_->library->load_folder_roots(roots);
    if (!status.ok()) {
        setLastError(tr("读取曲库文件夹失败：%1").arg(QString::fromStdString(status.describe())));
        return out;
    }

    out.reserve(static_cast<qsizetype>(roots.size()));
    for (const LibraryFolderEntry& root : roots) out.push_back(folder_row(root));
    return out;
}

QVariantList LibraryController::subfolders(const QString& path)
{
    QVariantList out;
    if (!impl_->library || !impl_->library->is_open()) return out;
    if (path.isEmpty()) return folderRoots();

    std::vector<LibraryFolderEntry> rows;
    const Status status =
        impl_->library->load_subfolders(path.toStdString(), rows);
    if (!status.ok()) {
        setLastError(tr("读取子文件夹失败：%1").arg(QString::fromStdString(status.describe())));
        return out;
    }

    out.reserve(static_cast<qsizetype>(rows.size()));
    for (const LibraryFolderEntry& row : rows) out.push_back(folder_row(row));
    return out;
}

QVariantList LibraryController::folderFiles(const QString& path)
{
    QVariantList out;
    if (!impl_->library || !impl_->library->is_open()) return out;
    if (path.isEmpty()) return out;

    // FolderOnly, not Folder: this list is one level, so a song one directory
    // down belongs to that directory's row and would be a second copy of it
    // here.  The limit is sized like an album's -- a directory holding a
    // thousand files is a badly organised library, not the common case -- and
    // ordering is left to the store so it matches every other list (pinyin).
    TrackQuery query;
    query.filter = TrackFilter::FolderOnly;
    query.folder = path.toStdString();
    query.sort = TrackSort::Title;
    query.ascending = true;
    query.offset = 0;
    query.limit = 2000;
    query.only_present = true;

    std::vector<TrackInfo> rows;
    int total = 0;
    const Status status = impl_->library->query_tracks(query, rows, total);
    if (!status.ok()) {
        setLastError(tr("读取文件夹曲目失败：%1").arg(QString::fromStdString(status.describe())));
        return out;
    }

    out.reserve(static_cast<qsizetype>(rows.size()));
    for (const TrackInfo& track : rows) out.push_back(track_tree_row(track));
    return out;
}

void LibraryController::cancelScan()
{
    if (!impl_->running.load()) return;
    impl_->cancel.store(true);
}

}  // namespace mp3
