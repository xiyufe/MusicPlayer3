// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "queue_model.h"

#include <QFileInfo>
#include <QStringList>

#include <utility>

namespace mp3 {
namespace {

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

QueueListModel::QueueListModel(QObject* parent) : QAbstractListModel(parent) {}

int QueueListModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(rows_.size());
}

QVariant QueueListModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(rows_.size())) {
        return {};
    }
    const Row& row = rows_[static_cast<std::size_t>(index.row())];
    const QueueEntry& entry = row.entry;

    switch (role) {
    case TitleRole: {
        // The cached title may be empty (an entry added before its tags could be
        // read, or one restored from an older build).  The file name is the
        // honest fallback, exactly as the playlist panel does.
        if (!entry.title.empty()) return QString::fromStdString(entry.title);
        return QFileInfo(QString::fromStdString(entry.path)).completeBaseName();
    }
    case SubtitleRole: {
        QStringList parts;
        if (!entry.artist.empty()) parts << QString::fromStdString(entry.artist);
        // Album, not just artist: the queue is where songs get picked from, and
        // "which album is this version from" is the question that decides it.
        if (!entry.album.empty()) parts << QString::fromStdString(entry.album);
        // "Missing" belongs in the subtitle rather than in a separate line: the
        // row is 44 px tall and one dim line is all that fits.
        if (row.missing) parts << QStringLiteral("文件不存在");
        return parts.join(QStringLiteral(" · "));
    }
    case DurationRole:
        return entry.duration_ms;
    case DurationTextRole:
        return format_duration(entry.duration_ms);
    case PathRole:
        return QString::fromStdString(entry.path);
    case UidRole:
        return QString::fromStdString(entry.uid);
    case OriginRole:
        return QString::fromLatin1(origin_name(entry.origin));
    case MissingRole:
        return row.missing;
    case CurrentRole:
        return index.row() == current_;
    case Qt::DisplayRole: {
        if (!entry.title.empty()) return QString::fromStdString(entry.title);
        return QFileInfo(QString::fromStdString(entry.path)).completeBaseName();
    }
    default:
        return {};
    }
}

QHash<int, QByteArray> QueueListModel::roleNames() const
{
    return {
        {TitleRole, "title"},
        {SubtitleRole, "subtitle"},
        {DurationRole, "durationMs"},
        {DurationTextRole, "durationText"},
        {PathRole, "path"},
        {UidRole, "uid"},
        {OriginRole, "origin"},
        {MissingRole, "missing"},
        {CurrentRole, "current"},
    };
}

void QueueListModel::reset(std::vector<QueueEntry> entries, int current)
{
    beginResetModel();
    rows_.clear();
    rows_.reserve(entries.size());
    for (QueueEntry& entry : entries) {
        Row row;
        row.entry = std::move(entry);
        // stat() once per rebuild.  A thousand-entry queue costs a few
        // milliseconds, and the alternative -- asking on every paint -- would
        // hit the disk while the list is being scrolled.
        //
        // `track_id == 0` means the library could not register the file, so the
        // entry has no tags and cannot be played; that is "missing" whether or not
        // the bytes are still on disk.  Checking the id first keeps the common
        // case off the filesystem entirely.
        row.missing = row.entry.track_id == 0
                      || !QFileInfo::exists(QString::fromStdString(row.entry.path));
        rows_.push_back(std::move(row));
    }
    current_ = current;
    endResetModel();
}

}  // namespace mp3
