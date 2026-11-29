// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// QueueListModel: the play queue as a list for the sidebar.
//
// Read-only on purpose.  Every mutation goes through PlayerController, which
// owns the queue -- a model that could be edited directly would be a second
// source of truth for the play order, and the two would drift the first time an
// entry was consumed by reaching the end of the track.
//
// What the model adds over the raw entries is the one thing the data cannot
// carry: whether the file is still there.  The queue is deliberately loaded
// without checking (a queue full of moved files must still load, so the user can
// see what they had), which means the check happens here, once per rebuild,
// rather than on every paint.

#ifndef MP3_QUEUE_MODEL_H_
#define MP3_QUEUE_MODEL_H_

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QVector>

#include <vector>

#include "mp3/play_queue.h"

namespace mp3 {

class QueueListModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        TitleRole = Qt::UserRole + 1,
        SubtitleRole,
        DurationRole,
        DurationTextRole,
        PathRole,
        UidRole,
        OriginRole,
        MissingRole,
        CurrentRole,
    };

    explicit QueueListModel(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    /// Rebuild from `entries`, marking entry `current` as the playing one.
    /// Files are stat()ed once here, not per paint.
    void reset(std::vector<QueueEntry> entries, int current);

private:
    struct Row {
        QueueEntry entry;
        bool missing = false;
    };

    std::vector<Row> rows_;
    int current_ = -1;
};

}  // namespace mp3

#endif  // MP3_QUEUE_MODEL_H_
