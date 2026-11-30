// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "player_controller.h"

#include "app_storage.h"
#include "cover_provider.h"
#include "mp3/decoder.h"
#include "mp3/metadata.h"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace mp3 {
namespace {

// 20 Hz is the compromise: fast enough that the slider tracks the audio without
// visible stepping, slow enough that the GUI thread is not doing work that would
// show up as jitter when the window is resized.
constexpr int kPollIntervalMs = 50;

// Treat "the playhead is within this much of the duration" as end of track.
// poll() runs at 20 Hz, so the last observation can be up to 50 ms early; a
// quarter second of slack is comfortably wider than that and still far too
// narrow to misfire while the song is actually playing.
constexpr double kEndOfTrackSlack = 0.25;

// Settings keys, in one place so a typo cannot silently lose the user's volume.
constexpr char kKeyVolume[] = "audio/volume";
constexpr char kKeyRepeat[] = "play/repeat";
constexpr char kKeyShuffle[] = "play/shuffle";

// The queue shares the playlist database: one file to open, one to back up.
constexpr char kQueueDatabaseName[] = "playlists.db";

// How much of a track has to play before the attempt is worth a history row.
// Skipping through a folder to find one song otherwise leaves a trail of
// sub-second plays that are all evidence of nothing.  One second is short enough
// that a genuinely short listen still lands, and the missed milliseconds do not
// matter to a total measured in hours.
constexpr std::int64_t kMinPlayedMsForHistory = 1000;

// Percent of a track that counts as "listened to it" (docs/DATA_MODEL.md 2.10).
// Frozen into each record at write time, so this default only affects new plays.
constexpr std::int64_t kDefaultPlayCountThreshold = 50;
constexpr char kKeyPlayCountThreshold[] = "library.play_count_threshold";

/// Build a queue entry for `path`, taking its identity and tags from the library.
///
/// The tags are not read here: the media library is the only place they live
/// (docs/DATA_MODEL.md 2.7.1), so an entry is created by asking the library to
/// register the file and then reading the row back.  That also means the entry
/// carries `track_id`, which is what lets the list join to the library instead of
/// caching a second copy of every title.
///
/// A file the library cannot register still gets an entry with `track_id == 0`:
/// the queue records intent, and a file that has gone missing is shown greyed out
/// rather than silently dropped.
QueueEntry make_queue_entry(PlayQueueStore* store, const QString& path, QueueOrigin origin)
{
    QueueEntry entry;
    entry.path = QFileInfo(path).absoluteFilePath().toStdString();
    entry.origin = origin;

    if (store != nullptr && store->is_open()) {
        // describe() fills track_id and the display fields, and clears them when
        // the file cannot be registered.  A failure means the database broke
        // mid-call; the entry still goes into the queue with no tags.
        (void)store->describe(entry);
    }
    return entry;
}

/// Expand one dropped/dropped-in URL into the audio files it stands for.
///
/// A folder is scanned one level deep, which is what "add this album" means; a
/// recursive walk would sweep in a whole music tree from one accidental drop and
/// produce a queue nobody can navigate.  Anything that is not a local, existing,
/// supported audio file yields nothing -- the caller decides whether that is
/// worth an error message.
QStringList expand_urls(const QUrl& url)
{
    if (!url.isLocalFile()) return {};

    const QFileInfo info(url.toLocalFile());
    if (!info.exists()) return {};

    if (info.isDir()) {
        QStringList filters;
        for (const std::string_view extension : supported_extensions()) {
            filters << QStringLiteral("*.") + QString::fromUtf8(extension.data(),
                                                               static_cast<int>(extension.size()));
        }
        QFileInfoList entries = QDir(info.absoluteFilePath())
                                    .entryInfoList(filters, QDir::Files | QDir::Readable);
        QStringList paths;
        paths.reserve(entries.size());
        for (const QFileInfo& entry : entries) paths << entry.absoluteFilePath();

        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        std::sort(paths.begin(), paths.end(),
                  [&collator](const QString& left, const QString& right) {
                      return collator.compare(left, right) < 0;
                  });
        return paths;
    }

    const QString suffix = info.suffix().toLower();
    for (const std::string_view extension : supported_extensions()) {
        if (suffix == QString::fromUtf8(extension.data(), static_cast<int>(extension.size()))) {
            return {info.absoluteFilePath()};
        }
    }
    return {};
}

/// "3:07" for a duration.  Same shape as the track table's duration column so a
/// history row and a library row of the same track read alike.
QString formatClock(std::int64_t ms)
{
    const std::int64_t seconds = ms / 1000;
    return QStringLiteral("%1:%2")
        .arg(seconds / 60)
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

/// Listening time in words, at the precision a person would say it.  A total of
/// "2 小时 14 分钟" is useful; "2:14:03" invites arithmetic nobody asked for.
QString formatPlayed(std::int64_t ms)
{
    const std::int64_t total_minutes = ms / 60000;
    if (total_minutes < 1) return QStringLiteral("不到 1 分钟");
    const std::int64_t hours = total_minutes / 60;
    const std::int64_t minutes = total_minutes % 60;
    if (hours == 0) return QStringLiteral("%1 分钟").arg(minutes);
    if (minutes == 0) return QStringLiteral("%1 小时").arg(hours);
    return QStringLiteral("%1 小时 %2 分钟").arg(hours).arg(minutes);
}

QStringList playable_siblings(const QString& local)
{
    // "The folder this file lives in, scanned the same way a dropped folder is."
    // Reusing the one scanner keeps the sort order and the extension filter from
    // drifting apart between the two entry points.
    return expand_urls(QUrl::fromLocalFile(QFileInfo(local).absolutePath()));
}

}  // namespace

PlayerController::PlayerController(QObject* parent) : QObject(parent)
{
    loadSettings();

    // The queue is restored before the poll timer starts, so the sidebar never
    // shows an empty list that fills itself a moment later.  Opening the store
    // can fail (no SQLite, or a directory that cannot be created); that only
    // costs persistence, so it is not an error the user needs to see.
    queue_db_path_ = resolve_storage_path(QString::fromLatin1(kQueueDatabaseName), nullptr);
    if (queue_store_.open(queue_db_path_.toStdString()).ok()) {
        queue_store_ready_ = true;
        loadQueueFromStore();
    }

    // Play history lives on the same file.  Settings first: it is the only thing
    // that mints meta.device_id, and a play record without a device id cannot be
    // written.  Both are optional -- losing the history is not a reason to refuse
    // to play music, so neither failure is surfaced.
    if (!queue_db_path_.isEmpty()) {
        const std::string db_path = queue_db_path_.toStdString();
        auto settings = std::make_unique<SettingsStore>();
        if (settings->open(db_path).ok()) {
            auto stats = std::make_unique<PlayStatsStore>();
            if (stats->open(db_path).ok()) {
                play_stats_ = std::move(stats);
            }
            settings_store_ = std::move(settings);
        }
    }

    poll_timer_.setInterval(kPollIntervalMs);
    poll_timer_.setTimerType(Qt::CoarseTimer);
    connect(&poll_timer_, &QTimer::timeout, this, &PlayerController::poll);
    poll_timer_.start();
}

PlayerController::~PlayerController()
{
    poll_timer_.stop();
    // Closing the window is a stop, not a skip: the user did not decide to move
    // on, the session just ended.  Written before the player closes so the last
    // fraction of a second is still counted.
    finishPlaySession(PlayEndReason::Stopped);
    player_.close();
}

bool PlayerController::isOpen() const
{
    return player_.is_open();
}

bool PlayerController::isPlaying() const
{
    return player_.is_playing();
}

QString PlayerController::title() const
{
    return title_;
}

QString PlayerController::artist() const
{
    return artist_;
}

QString PlayerController::album() const
{
    return album_;
}

QString PlayerController::path() const
{
    return QString::fromStdString(player_.path());
}

int PlayerController::coverRevision() const
{
    return cover_revision_;
}

bool PlayerController::hasCover() const
{
    return has_cover_;
}

void PlayerController::setCoverProvider(CoverProvider* provider)
{
    cover_provider_ = provider;

    // The queue is restored from the database in the constructor, which runs
    // before the image provider exists.  Re-reading the current entry here gets
    // the cover back; without it a restored queue shows the title but an empty
    // artwork square until the next track change.
    if (cover_provider_ != nullptr && !metadata_path_.isEmpty()) {
        loadMetadata(metadata_path_);
    }
}

double PlayerController::position() const
{
    return player_.position_seconds();
}

double PlayerController::duration() const
{
    return player_.duration_seconds();
}

QString PlayerController::formatText() const
{
    return format_text_;
}

QString PlayerController::errorText() const
{
    return error_text_;
}

double PlayerController::volume() const
{
    return static_cast<double>(player_.volume());
}

int PlayerController::repeatMode() const
{
    return static_cast<int>(queue_.repeat());
}

bool PlayerController::shuffle() const
{
    return queue_.shuffle();
}

int PlayerController::queueSize() const
{
    return static_cast<int>(queue_.size());
}

int PlayerController::queueIndex() const
{
    const std::int64_t index = queue_.current();
    return index < 0 ? -1 : static_cast<int>(index);
}

QObject* PlayerController::queueModel()
{
    return &queue_model_;
}

bool PlayerController::openFile(const QUrl& url)
{
    if (!url.isLocalFile()) {
        setError(tr("Only local files can be played."));
        return false;
    }
    const QString local = url.toLocalFile();

    // Opening a file means "play this and let its folder be the queue", which is
    // what every player does when you double-click a track in a folder.  The
    // queue is rebuilt per open so a stale folder never leaks into this one.
    loadQueue(local);
    return playQueueIndex(queueIndex());
}

bool PlayerController::playWithQueue(const QStringList& paths, int index)
{
    if (index < 0 || index >= paths.size()) return false;

    std::vector<QueueEntry> entries;
    entries.reserve(static_cast<std::size_t>(paths.size()));
    for (const QString& path : paths) entries.push_back(make_queue_entry(queue_store_ptr(), path, QueueOrigin::User));

    queue_.set_entries(std::move(entries));
    queue_.set_current(index);
    refreshQueue();
    return playQueueIndex(index);
}

QVariantMap PlayerController::playHistory(int offset, int limit) const
{
    QVariantList out;
    int total = 0;
    if (!play_stats_) {
        QVariantMap empty;
        empty.insert(QStringLiteral("rows"), out);
        empty.insert(QStringLiteral("total"), 0);
        return empty;
    }

    std::vector<PlayHistoryRow> rows;
    const Status status = play_stats_->load_history(offset, limit, rows, total);
    if (!status.ok()) total = 0;

    out.reserve(static_cast<int>(rows.size()));
    for (const PlayHistoryRow& row : rows) {
        QVariantMap map;
        map.insert(QStringLiteral("uid"), QString::fromStdString(row.uid));
        map.insert(QStringLiteral("title"), QString::fromStdString(row.title));
        map.insert(QStringLiteral("artist"), QString::fromStdString(row.artist));
        map.insert(QStringLiteral("playedAt"), static_cast<qlonglong>(row.played_at_ms));
        map.insert(QStringLiteral("playedText"), formatPlayed(row.played_ms));
        map.insert(QStringLiteral("durationText"), formatClock(row.duration_ms));
        map.insert(QStringLiteral("endReason"),
                   QString::fromUtf8(to_string(row.end_reason).data(),
                                     static_cast<int>(to_string(row.end_reason).size())));
        map.insert(QStringLiteral("counted"), row.counted);
        out.push_back(map);
    }

    QVariantMap page;
    page.insert(QStringLiteral("rows"), out);
    page.insert(QStringLiteral("total"), total);
    return page;
}

QVariantList PlayerController::playCalendar(qint64 fromMs, qint64 toMs) const
{
    QVariantList out;
    if (!play_stats_) return out;

    std::vector<PlayCalendarDay> days;
    if (!play_stats_->load_calendar(fromMs, toMs, days).ok()) return out;

    out.reserve(static_cast<int>(days.size()));
    for (const PlayCalendarDay& day : days) {
        QVariantMap map;
        map.insert(QStringLiteral("day"), static_cast<qlonglong>(day.day));
        map.insert(QStringLiteral("plays"), day.plays);
        map.insert(QStringLiteral("playedText"), formatPlayed(day.played_ms));
        out.push_back(map);
    }
    return out;
}

QVariantMap PlayerController::playTotals() const
{
    QVariantMap map;
    map.insert(QStringLiteral("playedText"), QStringLiteral("0 分钟"));
    map.insert(QStringLiteral("playCount"), 0);
    map.insert(QStringLiteral("songCount"), 0);
    if (!play_stats_) return map;

    PlayTotals totals;
    if (!play_stats_->totals(totals).ok()) return map;

    map.insert(QStringLiteral("playedText"), formatPlayed(totals.played_ms));
    map.insert(QStringLiteral("playCount"), static_cast<qlonglong>(totals.play_count));
    map.insert(QStringLiteral("songCount"), static_cast<qlonglong>(totals.song_count));
    return map;
}

QVariantList PlayerController::topPlayed(int limit) const
{
    QVariantList out;
    if (!play_stats_) return out;

    std::vector<PlayTopEntry> entries;
    if (!play_stats_->top_played(limit, entries).ok()) return out;

    out.reserve(static_cast<int>(entries.size()));
    for (const PlayTopEntry& entry : entries) {
        QVariantMap map;
        map.insert(QStringLiteral("statsKey"), QString::fromStdString(entry.stats_key));
        map.insert(QStringLiteral("title"), QString::fromStdString(entry.title));
        map.insert(QStringLiteral("artist"), QString::fromStdString(entry.artist));
        map.insert(QStringLiteral("playCount"), static_cast<qlonglong>(entry.play_count));
        out.push_back(map);
    }
    return out;
}

bool PlayerController::deleteHistoryEntry(const QString& uid)
{
    if (!play_stats_) return false;
    if (!play_stats_->delete_history_entry(uid.toStdString()).ok()) return false;
    emit playHistoryChanged();
    return true;
}

bool PlayerController::hideFromStats(const QString& statsKey)
{
    if (!play_stats_) return false;
    if (!play_stats_->hide_from_stats(statsKey.toStdString()).ok()) return false;
    emit playHistoryChanged();
    return true;
}

void PlayerController::startPlaySession(const QueueEntry& entry)
{
    session_active_ = false;
    session_played_ms_ = 0;
    session_duration_ms_ = entry.duration_ms;

    if (!play_stats_) return;
    if (entry.fingerprint.empty()) return;

    session_active_ = true;
    session_started_at_ms_ = QDateTime::currentMSecsSinceEpoch();
    session_fingerprint_ = entry.fingerprint;
    session_work_key_ = entry.work_key;
    session_title_ = entry.title;
    session_artist_ = entry.artist;
    session_last_tick_ = std::chrono::steady_clock::now();
}

void PlayerController::finishPlaySession(PlayEndReason reason)
{
    if (!session_active_) return;

    // Bank the time between the last poll tick and now before deciding anything.
    // Without this the final fraction of a second of every track is lost, and a
    // track stopped by hand would lose up to one poll interval of it.
    const auto now = std::chrono::steady_clock::now();
    if (player_.is_playing()) {
        session_played_ms_ +=
            std::chrono::duration_cast<std::chrono::milliseconds>(now - session_last_tick_).count();
    }
    session_last_tick_ = now;
    session_active_ = false;

    if (!play_stats_) return;
    if (session_played_ms_ < kMinPlayedMsForHistory) return;

    PlayRecord record;
    record.track_fingerprint = session_fingerprint_;
    record.work_key = session_work_key_;
    record.played_at_ms = session_started_at_ms_;
    record.played_ms = session_played_ms_;
    record.duration_ms = session_duration_ms_;
    record.title = session_title_;
    record.artist = session_artist_;
    record.source = "queue";
    record.end_reason = reason;

    std::int64_t threshold = kDefaultPlayCountThreshold;
    if (settings_store_) {
        std::int64_t stored = kDefaultPlayCountThreshold;
        if (settings_store_->get_int(kKeyPlayCountThreshold, kDefaultPlayCountThreshold, stored).ok()) {
            threshold = stored;
        }
    }

    RecordResult result;
    const Status status = play_stats_->record_play(record, static_cast<int>(threshold), result);
    if (!status.ok()) {
        // Losing a history row must not break playback, and it is not something
        // the user can act on, so it stays out of the error banner.
        return;
    }
    emit playHistoryChanged();
}

bool PlayerController::playQueueIndex(int index)
{
    if (index < 0 || index >= queueSize()) return false;

    // Whatever was playing ends here.  A track that reached its end was already
    // written as Completed by poll(), so this call is a no-op in that case.
    finishPlaySession(PlayEndReason::Skipped);

    const QString local = QString::fromStdString(queue_.at(static_cast<std::size_t>(index)));
    const QueueEntry entry = queue_.entry_at(static_cast<std::size_t>(index));
    queue_.set_current(index);

    player_.close();
    last_position_ = -1.0;
    last_duration_ = -1.0;
    last_playing_ = false;
    awaiting_advance_ = false;

    const Status status = player_.open(local.toStdString());
    if (!status.ok()) {
        title_.clear();
        artist_.clear();
        album_.clear();
        format_text_.clear();
        if (cover_provider_ != nullptr) {
            cover_provider_->clear();
            has_cover_ = false;
            ++cover_revision_;
            emit coverChanged();
        }
        setError(QString::fromStdString(status.describe()));
        emit fileChanged();
        emit stateChanged();
        refreshQueue();
        return false;
    }

    loadMetadata(local);

    const AudioFormat format = player_.output_format();
    format_text_ = QStringLiteral("%1 Hz · %2 ch · %3")
                       .arg(format.sample_rate)
                       .arg(format.channel_count())
                       .arg(QString::fromUtf8(to_string(format.sample_format).data()));

    error_text_.clear();
    emit errorTextChanged();
    emit fileChanged();
    emit durationChanged();
    refreshQueue();

    const Status play_status = player_.play();
    if (!play_status.ok()) {
        setError(QString::fromStdString(play_status.describe()));
    }
    awaiting_advance_ = true;
    startPlaySession(entry);
    emit stateChanged();
    return true;
}

void PlayerController::loadQueue(const QString& local)
{
    const QStringList siblings = playable_siblings(local);
    const QString absolute = QFileInfo(local).absoluteFilePath();

    std::vector<QueueEntry> entries;
    entries.reserve(static_cast<std::size_t>(siblings.size()) + 1);
    int index = -1;
    for (int i = 0; i < siblings.size(); ++i) {
        entries.push_back(make_queue_entry(queue_store_ptr(), siblings.at(i), QueueOrigin::User));
        if (siblings.at(i) == absolute) index = i;
    }

    // The opened file can be missing from the scan: its extension may be outside
    // supported_extensions() even though the decoder accepts it, or the filter
    // may have missed it.  Appending keeps the user's file playable instead of
    // silently jumping to a neighbour.
    if (index < 0) {
        entries.push_back(make_queue_entry(queue_store_ptr(), absolute, QueueOrigin::User));
        index = static_cast<int>(entries.size()) - 1;
    }

    queue_.set_entries(std::move(entries));
    queue_.set_current(index);
    refreshQueue();
}

void PlayerController::refreshQueue()
{
    queue_model_.reset(queue_.entries(), static_cast<int>(queue_.current()));
    emit queueChanged();
    saveQueue();
}

bool PlayerController::playNextUrl(const QUrl& url)
{
    if (!url.isLocalFile()) {
        setError(tr("Only local files can be played."));
        return false;
    }
    const QString local = url.toLocalFile();
    if (!QFileInfo::exists(local)) {
        setError(tr("File not found: %1").arg(local));
        return false;
    }

    QueueEntry entry = make_queue_entry(queue_store_ptr(), local, QueueOrigin::PlayNext);
    const std::int64_t row = queue_.insert_after_current(std::move(entry));
    refreshQueue();

    // Starting it immediately is what "play next" means when nothing is playing;
    // when something is, the insertion above already made it the next track and
    // interrupting the current song would be the opposite of what was asked.
    if (!player_.is_open() && row >= 0) return playQueueIndex(static_cast<int>(row));
    return row >= 0;
}

bool PlayerController::appendUrls(const QVariantList& urls)
{
    int added = 0;
    for (const QVariant& value : urls) {
        const QStringList expanded = expand_urls(value.toUrl());
        for (const QString& path : expanded) {
            queue_.append(make_queue_entry(queue_store_ptr(), path, QueueOrigin::User));
            ++added;
        }
    }
    if (added > 0) refreshQueue();
    return added > 0;
}

int PlayerController::appendPaths(const QStringList& paths)
{
    int added = 0;
    for (const QString& path : paths) {
        if (path.isEmpty()) continue;
        // Same expansion as appendUrls: a directory becomes its playable files.
        const QStringList expanded = expand_urls(QUrl::fromLocalFile(path));
        for (const QString& file : expanded) {
            queue_.append(make_queue_entry(queue_store_ptr(), file, QueueOrigin::User));
            ++added;
        }
    }
    if (added > 0) refreshQueue();
    return added;
}

bool PlayerController::playQueueRow(int row)
{
    if (row < 0 || row >= queueSize()) return false;
    return playQueueIndex(row);
}

void PlayerController::removeQueueEntry(int row)
{
    if (row < 0 || row >= queueSize()) return;

    const bool was_current = row == queueIndex();
    queue_.remove_at(static_cast<std::size_t>(row));

    if (was_current) {
        // Nothing is current any more, so nothing keeps playing: carrying on from
        // a row the user just deleted would be inventing an answer.  Closing the
        // player also makes the play button fall back to "start the queue over".
        finishPlaySession(PlayEndReason::Stopped);
        player_.close();
        last_position_ = -1.0;
        last_duration_ = -1.0;
        last_playing_ = false;
        awaiting_advance_ = false;
        emit stateChanged();
        emit positionChanged();
    }
    refreshQueue();
}

void PlayerController::removeQueueEntries(const QVariantList& rows)
{
    if (rows.isEmpty()) return;

    const int current = queueIndex();

    // Sorted descending and de-duplicated.  Ascending order would shift every
    // row above the removal, so row 5 would land on whatever used to be row 6
    // and the second removal would hit the wrong entry.
    std::vector<int> sorted;
    sorted.reserve(static_cast<std::size_t>(rows.size()));
    for (const QVariant& value : rows) {
        const int row = value.toInt();
        if (row >= 0 && row < queueSize()) sorted.push_back(row);
    }
    if (sorted.empty()) return;
    std::sort(sorted.begin(), sorted.end(), std::greater<int>());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());

    bool removed_current = false;
    for (const int row : sorted) {
        if (row == current) removed_current = true;
        queue_.remove_at(static_cast<std::size_t>(row));
    }

    if (removed_current) {
        // Same reasoning as the single-row case: the entry that was playing is
        // gone, and continuing from a row that no longer exists would be
        // inventing an answer.
        finishPlaySession(PlayEndReason::Stopped);
        player_.close();
        last_position_ = -1.0;
        last_duration_ = -1.0;
        last_playing_ = false;
        awaiting_advance_ = false;
        emit stateChanged();
        emit positionChanged();
    }
    refreshQueue();
}

void PlayerController::clearQueue()
{
    finishPlaySession(PlayEndReason::Stopped);
    player_.close();
    queue_.clear();
    last_position_ = -1.0;
    last_duration_ = -1.0;
    last_playing_ = false;
    awaiting_advance_ = false;
    title_.clear();
    artist_.clear();
    album_.clear();
    format_text_.clear();
    if (cover_provider_ != nullptr) {
        cover_provider_->clear();
        has_cover_ = false;
        ++cover_revision_;
        emit coverChanged();
    }
    emit fileChanged();
    emit stateChanged();
    emit positionChanged();
    emit durationChanged();
    refreshQueue();
}

QVariantList PlayerController::queueEntries(const QVariantList& rows) const
{
    QVariantList out;
    for (const QVariant& value : rows) {
        const int row = value.toInt();
        if (row < 0 || row >= queueSize()) continue;
        const QueueEntry& entry = queue_.entry_at(static_cast<std::size_t>(row));
        QVariantMap map;
        map.insert(QStringLiteral("path"), QString::fromStdString(entry.path));
        map.insert(QStringLiteral("title"), QString::fromStdString(entry.title));
        map.insert(QStringLiteral("artist"), QString::fromStdString(entry.artist));
        map.insert(QStringLiteral("album"), QString::fromStdString(entry.album));
        map.insert(QStringLiteral("durationMs"),
                   static_cast<qlonglong>(entry.duration_ms));
        out.push_back(map);
    }
    return out;
}

void PlayerController::togglePlayPause()
{
    if (!player_.is_open()) {
        // The core can end up closed without the user asking: a device recovery
        // that failed (headphones unplugged and no other output available, or
        // another application holding the device) tears the stream down and
        // cannot bring it back.  Returning silently here would leave the button
        // doing nothing at all, with no way back except picking another track,
        // so retry the current one instead -- reopening re-resolves the default
        // device, which is exactly what changes when they plug the headphones
        // back in.
        if (queueIndex() >= 0) playQueueIndex(queueIndex());
        return;
    }
    if (player_.is_playing()) {
        player_.pause();
        // A deliberate pause is not "the track ended": arm nothing, so resuming
        // near the end does not get auto-advanced on the next tick.
        awaiting_advance_ = false;
        // Bank the time listened so far and stop the clock.  The session stays
        // open: pausing for a phone call and coming back is one listen, not two.
        if (session_active_) {
            const auto tick = std::chrono::steady_clock::now();
            session_played_ms_ +=
                std::chrono::duration_cast<std::chrono::milliseconds>(tick - session_last_tick_).count();
            session_last_tick_ = tick;
        }
    } else {
        const Status status = player_.play();
        if (!status.ok()) {
            setError(QString::fromStdString(status.describe()));
        }
        awaiting_advance_ = true;
    }
    emit stateChanged();
}

void PlayerController::seekTo(double seconds)
{
    if (!player_.is_open()) return;
    const Status status = player_.seek(seconds);
    if (!status.ok()) {
        setError(QString::fromStdString(status.describe()));
    }
    // Push the new position out immediately so the slider does not snap back to
    // where it was before the seek lands.
    last_position_ = player_.position_seconds();
    emit positionChanged();
}

void PlayerController::clearError()
{
    if (error_text_.isEmpty()) return;
    error_text_.clear();
    emit errorTextChanged();
}

void PlayerController::setVolume(double value)
{
    player_.set_volume(static_cast<float>(value));
    emit volumeChanged();
    saveSettings();
}

void PlayerController::setRepeatMode(int mode)
{
    if (mode < 0 || mode > 2) return;
    queue_.set_repeat(static_cast<RepeatMode>(mode));
    emit playModeChanged();
    saveSettings();
}

void PlayerController::setShuffle(bool enabled)
{
    queue_.set_shuffle(enabled);
    emit playModeChanged();
    emit queueChanged();
    saveSettings();
}

void PlayerController::nextTrack()
{
    const std::int64_t index = queue_.next(true);
    if (index >= 0) {
        playQueueIndex(static_cast<int>(index));
    }
    // -1 means "end of the queue with repeat off".  Stopping is what the list
    // says will happen, so pressing next there is simply a no-op.
}

void PlayerController::previousTrack()
{
    const std::int64_t index = queue_.previous();
    if (index >= 0) {
        playQueueIndex(static_cast<int>(index));
        return;
    }
    // At the top of the queue.  Every player worth using restarts the current
    // track rather than doing nothing, and it is what the user means by "back".
    if (player_.is_open()) seekTo(0.0);
}

void PlayerController::cycleRepeat()
{
    const int next = (repeatMode() + 1) % 3;
    setRepeatMode(next);
}

void PlayerController::toggleShuffle()
{
    setShuffle(!shuffle());
}

void PlayerController::poll()
{
    // Reap end-of-stream.  Recording whether it was playing *before* the core
    // polls is what lets us tell "the track ended" (the core stopped it) apart
    // from "the user pressed pause" (nobody here stopped it).
    const bool was_playing = player_.is_playing();
    player_.poll();

    if (!player_.is_open()) return;

    const bool now_playing = player_.is_playing();
    if (awaiting_advance_ && was_playing && !now_playing) {
        const double if_duration = player_.duration_seconds();
        const double if_position = player_.position_seconds();
        const bool ended = if_duration > 0.0 && if_position >= if_duration - kEndOfTrackSlack;
        if (ended) {
            awaiting_advance_ = false;
            // Written before the next track starts, so a track that ended is
            // never recorded as a skip just because the queue had a successor.
            finishPlaySession(PlayEndReason::Completed);
            const std::int64_t next = queue_.next(false);
            if (next >= 0) {
                playQueueIndex(static_cast<int>(next));
                return;
            }
        }
    }

    // Bank listening time.  Wall clock while the player reports playing, not the
    // playhead: dragging the slider past a verse does not mean it was heard, and
    // a seek backwards should not subtract time that was already spent listening.
    if (session_active_) {
        const auto tick = std::chrono::steady_clock::now();
        if (now_playing) {
            session_played_ms_ +=
                std::chrono::duration_cast<std::chrono::milliseconds>(tick - session_last_tick_).count();
        }
        session_last_tick_ = tick;
    }

    const double position = player_.position_seconds();
    if (std::abs(position - last_position_) > 0.001) {
        last_position_ = position;
        emit positionChanged();
    }

    const double duration = player_.duration_seconds();
    if (std::abs(duration - last_duration_) > 0.001) {
        last_duration_ = duration;
        emit durationChanged();
    }

    if (now_playing != last_playing_) {
        last_playing_ = now_playing;
        emit stateChanged();
    }
}

void PlayerController::loadMetadata(const QString& local)
{
    // Tags are read on the GUI thread on purpose.  Measured cost on the sample
    // files: 0.06-0.07 ms for tags plus properties, and the same for pulling a
    // 42 KB cover out of the file.  A track change happens once per song, so a
    // worker thread here would buy nothing and cost a lifetime problem.
    const std::string utf8_path = local.toStdString();
    metadata_path_ = local;

    TrackMetadata meta;
    const Status status = read_metadata(utf8_path, meta);

    if (!status.ok() || !meta.has_tags()) {
        // Untagged file: the file name is the honest label.  This is a normal
        // case (a bare WAV, a downloaded clip), not an error, so it does not
        // touch error_text_.
        title_ = QFileInfo(local).completeBaseName();
        artist_.clear();
        album_.clear();
    } else {
        title_ = QString::fromStdString(meta.title);
        if (title_.isEmpty()) title_ = QFileInfo(local).completeBaseName();
        artist_ = QString::fromStdString(meta.artist);
        album_ = QString::fromStdString(meta.album);
    }

    if (cover_provider_ != nullptr) {
        CoverArt cover;
        if (read_cover(utf8_path, cover).ok() && !cover.empty()) {
            cover_provider_->setCover(
                QByteArray(reinterpret_cast<const char*>(cover.data.data()),
                           static_cast<qsizetype>(cover.data.size())));
            has_cover_ = true;
        } else {
            cover_provider_->clear();
            has_cover_ = false;
        }
        ++cover_revision_;
        emit coverChanged();
    }
}

PlayQueueStore* PlayerController::queue_store_ptr()
{
    return queue_store_ready_ ? &queue_store_ : nullptr;
}

void PlayerController::saveQueue()
{
    if (!queue_store_ready_) return;

    // The current entry is stored by uid, not by index: an index is meaningless
    // the moment the queue has been edited, whereas the uid survives every
    // rewrite.  Nothing is reported when the write fails -- the in-memory queue
    // still works, and a lost queue is not worth interrupting playback for.
    std::string current_uid;
    const std::int64_t index = queue_.current();
    if (index >= 0) current_uid = queue_.entry_at(static_cast<std::size_t>(index)).uid;

    const Status status = queue_store_.save(queue_.entries(), current_uid);
    if (!status.ok()) {
        // Keep working; just stop pretending the queue is durable.  Retrying on
        // every subsequent change would spam the same failure a thousand times.
        queue_store_ready_ = false;
    }
}

void PlayerController::loadQueueFromStore()
{
    if (!queue_store_ready_) return;

    std::vector<QueueEntry> entries;
    std::string current_uid;
    if (!queue_store_.load(entries, &current_uid).ok() || entries.empty()) return;

    queue_.set_entries(std::move(entries));

    // Restore the position but not playback: reopening a player and blasting
    // sound at the user because the app started is not a favour.
    if (!current_uid.empty()) {
        for (std::size_t i = 0; i < queue_.size(); ++i) {
            if (queue_.entry_at(i).uid == current_uid) {
                queue_.set_current(static_cast<std::int64_t>(i));
                break;
            }
        }
    }

    // Show what is selected before it is playing.  Without this the window opens
    // with a highlighted row in the sidebar and "no file open" in the middle,
    // which reads as a bug.  Only the labels change: the player stays closed, so
    // the transport bar still shows a stopped position.
    const std::int64_t index = queue_.current();
    if (index >= 0) {
        const QueueEntry& entry = queue_.entry_at(static_cast<std::size_t>(index));
        const QString local = QString::fromStdString(entry.path);
        if (QFileInfo::exists(local)) {
            loadMetadata(local);
            emit fileChanged();
        }
    }

    queue_model_.reset(queue_.entries(), static_cast<int>(queue_.current()));
}

void PlayerController::saveSettings() const
{
    // QSettings failing is not fatal and must not be reported as a playback
    // error: a locked-down machine (or a read-only profile) simply loses the
    // preference, while playback keeps working.  Nothing here inspects
    // status(), because a failed write already leaves the previous file intact.
    QSettings settings;
    settings.setValue(QLatin1String(kKeyVolume), volume());
    settings.setValue(QLatin1String(kKeyRepeat), repeatMode());
    settings.setValue(QLatin1String(kKeyShuffle), shuffle());
}

void PlayerController::loadSettings()
{
    QSettings settings;
    const double saved_volume = settings.value(QLatin1String(kKeyVolume), 1.0).toDouble();
    player_.set_volume(static_cast<float>(
        std::isfinite(saved_volume) ? std::clamp(saved_volume, 0.0, 1.0) : 1.0));

    const int saved_repeat = settings.value(QLatin1String(kKeyRepeat), 0).toInt();
    queue_.set_repeat(static_cast<RepeatMode>(std::clamp(saved_repeat, 0, 2)));

    queue_.set_shuffle(settings.value(QLatin1String(kKeyShuffle), false).toBool());
}

void PlayerController::setError(const QString& text)
{
    error_text_ = text;
    emit errorTextChanged();
}

}  // namespace mp3
