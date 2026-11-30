// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlayerController: the one object QML sees.  It owns mp3::Player, exposes
// state as bindable properties, and does the polling that turns the core's
// pull-based model into Qt's notify-based one.
//
// The rule followed throughout: the core is polled from the GUI thread at a
// fixed low rate (20 Hz) and never called from the render callback.  Position
// updates are therefore at most 50 ms stale, which is invisible on a slider but
// keeps the real-time thread free of Qt.

#ifndef MP3_PLAYER_CONTROLLER_H_
#define MP3_PLAYER_CONTROLLER_H_

#include <QAbstractItemModel>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include <chrono>
#include <memory>

#include "mp3/metadata.h"
#include "mp3/play_queue.h"
#include "mp3/play_queue_store.h"
#include "mp3/play_stats.h"
#include "mp3/player.h"
#include "mp3/settings.h"
#include "queue_model.h"

namespace mp3 {

class CoverProvider;

class PlayerController : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool open READ isOpen NOTIFY stateChanged)
    Q_PROPERTY(bool playing READ isPlaying NOTIFY stateChanged)
    Q_PROPERTY(QString title READ title NOTIFY fileChanged)
    Q_PROPERTY(QString artist READ artist NOTIFY fileChanged)
    Q_PROPERTY(QString album READ album NOTIFY fileChanged)
    Q_PROPERTY(QString path READ path NOTIFY fileChanged)
    /// Bumped whenever the cover changes, so QML can force the image provider to
    /// be re-read without comparing bytes.
    // coverRevision changes whenever a new cover (or none) has been loaded;
    // QML appends it to the image URL so the provider is re-read.  hasCover
    // exists so QML can skip the request entirely for files without artwork
    // -- asking for a missing image makes Qt log a provider failure on every
    // frame the URL is re-evaluated, which is pure noise for a normal case.
    Q_PROPERTY(int coverRevision READ coverRevision NOTIFY coverChanged)
    Q_PROPERTY(bool hasCover READ hasCover NOTIFY coverChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(QString formatText READ formatText NOTIFY fileChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)
    /// 0.0 .. 1.0, linear amplitude.  Persisted, so the next launch starts at the
    /// level the user left it at.
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    /// 0 = off, 1 = all, 2 = one.  Kept as an int rather than an enum because QML
    /// is happiest with plain numbers and the values are stable on purpose.
    Q_PROPERTY(int repeatMode READ repeatMode WRITE setRepeatMode NOTIFY playModeChanged)
    Q_PROPERTY(bool shuffle READ shuffle WRITE setShuffle NOTIFY playModeChanged)
    /// Number of tracks in the folder that was opened, and which one is playing.
    /// Both are here so the UI can show "3 / 12" without scanning anything.
    Q_PROPERTY(int queueSize READ queueSize NOTIFY queueChanged)
    Q_PROPERTY(int queueIndex READ queueIndex NOTIFY queueChanged)
    /// The queue as a list for the sidebar.  Not owned by QML; the model lives
    /// here because the controller is the only thing allowed to reorder it.
    Q_PROPERTY(QObject* queueModel READ queueModel CONSTANT)

public:
    explicit PlayerController(QObject* parent = nullptr);
    ~PlayerController() override;

    [[nodiscard]] bool isOpen() const;
    [[nodiscard]] bool isPlaying() const;
    [[nodiscard]] QString title() const;
    [[nodiscard]] QString artist() const;
    [[nodiscard]] QString album() const;
    [[nodiscard]] QString path() const;
    [[nodiscard]] int coverRevision() const;
    [[nodiscard]] bool hasCover() const;
    [[nodiscard]] double position() const;
    [[nodiscard]] double duration() const;
    [[nodiscard]] QString formatText() const;
    [[nodiscard]] QString errorText() const;
    [[nodiscard]] double volume() const;
    [[nodiscard]] int repeatMode() const;
    [[nodiscard]] bool shuffle() const;
    [[nodiscard]] int queueSize() const;
    [[nodiscard]] int queueIndex() const;
    [[nodiscard]] QObject* queueModel();

    /// Open and start playing.  Used by the file picker and by drag and drop.
    /// The image provider that serves the currently open track's cover.  Set
    /// once from main() before the QML engine loads; null means "no cover
    /// support", which is how the controller stays usable in tests.
    void setCoverProvider(CoverProvider* provider);

    Q_INVOKABLE bool openFile(const QUrl& url);
    /// Play `paths[index]` with `paths` as the whole queue.
    ///
    /// openFile() lets the folder be the queue, which is right for a file
    /// manager double-click but wrong when the user picked a row from a
    /// playlist: next/previous must follow the playlist they are looking at, not
    /// sweep up the rest of the directory.  `index` out of range is rejected
    /// rather than clamped, because it means the caller's list went stale.
    Q_INVOKABLE bool playWithQueue(const QStringList& paths, int index);
    Q_INVOKABLE void togglePlayPause();
    Q_INVOKABLE void seekTo(double seconds);
    Q_INVOKABLE void clearError();
    Q_INVOKABLE void setVolume(double volume);
    Q_INVOKABLE void setRepeatMode(int mode);
    Q_INVOKABLE void setShuffle(bool enabled);
    /// Skip forward / back within the folder that was opened.  Both are no-ops
    /// when there is nothing to move to, which is the honest behaviour: the
    /// buttons do nothing rather than wrapping somewhere unrelated.
    Q_INVOKABLE void nextTrack();
    Q_INVOKABLE void previousTrack();
    /// Cycle off -> all -> one -> off, which is what a single button can express.
    Q_INVOKABLE void cycleRepeat();
    Q_INVOKABLE void toggleShuffle();

    /// Play `url` right after the current track, without disturbing the rest of
    /// the queue.  This is the "play next" of every player: the entry is a
    /// one-shot and disappears once it has been played.
    Q_INVOKABLE bool playNextUrl(const QUrl& url);
    /// Append `urls` to the end of the queue.  A directory expands to its
    /// playable files the same way adding to a playlist does.
    Q_INVOKABLE bool appendUrls(const QVariantList& urls);
    /// Append absolute local paths to the end of the queue.  The library's
    /// context menu has files, not URLs, and converting them to file:// URLs in
    /// QML only to convert them back is a round trip that can lose characters.
    Q_INVOKABLE int appendPaths(const QStringList& paths);
    /// Play queue row `row` (the sidebar list) and make it current.
    Q_INVOKABLE bool playQueueRow(int row);
    /// Drop row `row` from the queue.  Removing the playing entry stops playback
    /// and leaves nothing current, because carrying on from a row that no longer
    /// exists would be inventing an answer.
    Q_INVOKABLE void removeQueueEntry(int row);
    /// Drop several queue rows at once.  Descending order matters: removing row
    /// 3 first would move everything above it and the rest of the list would
    /// point at the wrong entries.  One refresh at the end rather than one per
    /// row, because the model rebuild is the expensive part.
    Q_INVOKABLE void removeQueueEntries(const QVariantList& rows);
    Q_INVOKABLE void clearQueue();

    /// Entries of the queue at `rows` (sidebar row numbers), each as a map with
    /// keys `path`, `title`, `artist`, `durationMs`.  Exists so the playlist
    /// panel can copy queue rows into a playlist without reaching into the
    /// queue's storage: the queue owns its entries, and a second reader of
    /// play_queue would be a second source of truth for what is queued.
    Q_INVOKABLE QVariantList queueEntries(const QVariantList& rows) const;

    // --- play history and listening statistics (docs/DATA_MODEL.md 2.15) -----
    // Read-only views over the store this object already holds.  They live here
    // rather than on a controller of their own because opening a second
    // connection to the same file just to read rows buys nothing: the history is
    // written here, so it can be read here.

    /// One page of plays, newest first, as
    /// `{rows: [{uid, title, artist, playedAt, playedText, durationText,
    /// endReason, counted}], total: N}`.
    ///
    /// The total comes back inside the map rather than through an out-parameter:
    /// QML cannot call a method that takes `int&`.
    Q_INVOKABLE QVariantMap playHistory(int offset, int limit) const;
    /// Plays per local calendar day in `[fromMs, toMs)`, as
    /// `[{day, plays, playedText}]`.  Days come from the SQLite `local_day()`
    /// function registered by the store, so a DST shift does not move plays to
    /// the wrong date.
    Q_INVOKABLE QVariantList playCalendar(qint64 fromMs, qint64 toMs) const;
    /// `{playedText, playCount, songCount}` over the whole history.
    Q_INVOKABLE QVariantMap playTotals() const;
    /// Most-played works, as `[{statsKey, title, artist, playCount}]`.  Files with
    /// no title tag are counted in the totals but never listed here.
    Q_INVOKABLE QVariantList topPlayed(int limit) const;
    /// Remove one play from this device's history.  Totals are untouched by
    /// design: they were accumulated at write time, and the statistics page is
    /// not the place to make numbers go down.
    Q_INVOKABLE bool deleteHistoryEntry(const QString& uid);
    /// Hide one work from the statistics page.  The counts stay in the database;
    /// a later play after the hide brings the work back with only the plays that
    /// happened after it.
    Q_INVOKABLE bool hideFromStats(const QString& statsKey);

signals:
    void stateChanged();
    void fileChanged();
    void coverChanged();
    void positionChanged();
    void durationChanged();
    void errorTextChanged();
    void volumeChanged();
    void playModeChanged();
    void queueChanged();
    /// A play record was written (or the history was pruned).  The history and
    /// statistics pages listen to this instead of polling the database.
    void playHistoryChanged();

private slots:
    void poll();

private:
    void setError(const QString& text);
    /// Read tags for `local` and push them into the exposed properties.
    void loadMetadata(const QString& local);
    /// Fill the queue with the playable siblings of `local`, and point the queue
    /// at `local` itself.
    void loadQueue(const QString& local);
    /// Open `index` from the queue and start playing.  Shared by openFile(),
    /// nextTrack(), and the end-of-track handler so all three agree.
    bool playQueueIndex(int index);
    /// Rebuild queue_model_ from queue_ and tell QML the size/index changed.
    /// Called after every structural change, including an entry being consumed.
    void refreshQueue();
    /// Write the queue to the database.  Failure is not fatal: the in-memory
    /// queue keeps working, and the user loses at most the memory of it.
    void saveQueue();
    /// Read the queue back from the database at startup.  Deliberately does not
    /// check that the files still exist -- see queue_model.h.
    void loadQueueFromStore();
    /// The open queue store, or null when it failed to open.
    ///
    /// Entry construction asks the store to resolve a path into a library row; with
    /// no store there is no library either, so the caller gets an entry with no
    /// tags rather than an error.  A missing database costs tags, not playback.
    mp3::PlayQueueStore* queue_store_ptr();
    void saveSettings() const;
    void loadSettings();

    /// Begin recording the play that just started, from the queue entry behind
    /// `index`.  An entry with no library row has no fingerprint, and a play that
    /// cannot be keyed cannot be counted, so such a session is not started at all.
    void startPlaySession(const mp3::QueueEntry& entry);
    /// Write out the play in progress, if any, and stop counting.  Called when a
    /// track ends, the user moves on, or the player closes.
    void finishPlaySession(mp3::PlayEndReason reason);

    mp3::Player player_;
    mp3::PlayQueue queue_;
    mp3::PlayQueueStore queue_store_;
    QueueListModel queue_model_;
    QString queue_db_path_;
    /// Set once the store is open.  When it is not (no SQLite, or the file cannot
    /// be created) the queue still works, it just does not survive a restart.
    bool queue_store_ready_ = false;
    CoverProvider* cover_provider_ = nullptr;
    QTimer poll_timer_;
    QString title_;
    /// Path whose tags are currently in title_/artist_/album_.  Kept so the cover
    /// can be re-read once the image provider shows up (the queue restore in the
    /// constructor runs before it exists).
    QString metadata_path_;
    QString artist_;
    QString album_;
    QString format_text_;
    int cover_revision_ = 0;
    bool has_cover_ = false;
    QString error_text_;
    double last_position_ = -1.0;
    double last_duration_ = -1.0;
    bool last_playing_ = false;
    /// True between "a track started" and "we handled its end", so the end of a
    /// track is auto-advanced exactly once rather than on every poll tick.
    bool awaiting_advance_ = false;

    /// Play history (docs/DATA_MODEL.md 2.10, 2.15), on the same database file as
    /// the queue.  The settings store is opened first because it is the only
    /// thing that mints `meta.device_id`, and a play record needs one.
    ///
    /// Neither is required for playback: if the file cannot be opened the queue
    /// still works and only the history is missing, so failures here are not
    /// reported to the user.
    std::unique_ptr<mp3::SettingsStore> settings_store_;
    std::unique_ptr<mp3::PlayStatsStore> play_stats_;

    /// The play in progress.  `played_ms` is accumulated from wall clock while
    /// the player reports playing, not from the playhead: seeking forward does
    /// not mean the user listened to the skipped part.
    bool session_active_ = false;
    std::int64_t session_started_at_ms_ = 0;
    std::int64_t session_played_ms_ = 0;
    std::int64_t session_duration_ms_ = 0;
    std::string session_fingerprint_;
    std::string session_work_key_;
    std::string session_title_;
    std::string session_artist_;
    std::chrono::steady_clock::time_point session_last_tick_{};
};

}  // namespace mp3

#endif  // MP3_PLAYER_CONTROLLER_H_
