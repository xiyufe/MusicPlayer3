// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- playback history and listening totals
// (docs/DATA_MODEL.md 2.10, 2.15, 2.15.1).
//
// Two tables with different jobs, deliberately not one:
//
//   * `play_history` is the detail -- when a track was played, for how long, and
//     how it ended.  It is the evidence.
//   * `play_stats` is the running total the statistics page reads.
//
// Keeping them apart is what lets history be pruned without the totals shrinking
// under the user's feet: the totals are accumulated at write time, so deleting
// detail rows afterwards changes nothing that has already been counted.
//
// Two decisions are frozen at write time and never recomputed:
//
//   * `counted` -- whether this play reached the "counts as a listen" threshold
//     (a setting, default 50%).  Recomputing it later would make the same history
//     show different numbers before and after a settings change, and it would
//     make two devices disagree about a merged row.
//   * `work_key` -- the artist+title normalisation used to group plays of the
//     same work across file formats.  Recomputing it at query time would let a
//     re-tag rewrite history.
//
// `stats_key` is the work key for a track with a title tag, and the content
// fingerprint for one without.  `identified` says which: an untitled file still
// contributes real listening time, but it must not appear on a "most played"
// list as "Track 01".

#ifndef MP3_PLAY_STATS_H_
#define MP3_PLAY_STATS_H_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "mp3/core.h"

namespace mp3 {

/// How a play ended.  Stored as text, so adding a case later is not a migration.
enum class PlayEndReason {
    Completed,  ///< reached the end of the track
    Skipped,    ///< the user moved on
    Stopped,    ///< the user stopped, or closed the player
    Error,      ///< playback failed
};

[[nodiscard]] std::string_view to_string(PlayEndReason reason) noexcept;

/// One play, as the player reports it when the track stops.
struct PlayRecord {
    /// Content fingerprint of the track.  Empty is rejected: without it the
    /// record could not be matched across devices.
    std::string track_fingerprint;

    /// Frozen aggregation key (docs/DATA_MODEL.md 4.6).  Empty means the file had
    /// no title tag, which makes the record "unidentified".
    std::string work_key;

    std::int64_t played_at_ms = 0;  ///< when playback started, Unix ms
    std::int64_t played_ms = 0;     ///< how long it actually played
    std::int64_t duration_ms = 0;   ///< the track's length, for the threshold

    std::string title;   ///< snapshot, for a device that lacks the file
    std::string artist;  ///< snapshot
    std::string source;  ///< 'album' | 'playlist' | 'search' | 'queue' | ...

    PlayEndReason end_reason = PlayEndReason::Stopped;
};

/// What record_play() decided.
struct RecordResult {
    std::string uid;        ///< the history row's id, for a later local delete
    bool counted = false;   ///< did this play reach the threshold
    int threshold = 50;     ///< the percentage used, for the UI to echo back
};

/// One row of the history list.
struct PlayHistoryRow {
    std::string uid;
    std::string track_fingerprint;
    std::string work_key;
    std::int64_t played_at_ms = 0;
    std::int64_t played_ms = 0;
    std::int64_t duration_ms = 0;
    PlayEndReason end_reason = PlayEndReason::Stopped;
    std::string title;
    std::string artist;
    std::string source;
    bool counted = false;
};

/// One day in the calendar view.  `day` is a local-day serial number (days since
/// the Unix epoch in the machine's current time zone), not a Unix timestamp.
struct PlayCalendarDay {
    std::int64_t day = 0;
    int plays = 0;
    std::int64_t played_ms = 0;
};

/// The three totals on the statistics page.  All of them include unidentified
/// files: real listening time is real whether or not the file has a title tag.
struct PlayTotals {
    std::int64_t played_ms = 0;
    std::int64_t play_count = 0;
    std::int64_t song_count = 0;
};

/// One row of the "most played" list.
struct PlayTopEntry {
    std::string stats_key;
    std::string title;   ///< snapshot from the most recent play
    std::string artist;  ///< snapshot
    std::int64_t play_count = 0;
    std::int64_t last_played_at_ms = 0;
};

/// The local-day serial number containing `epoch_ms`.
///
/// Exposed because the calendar query needs it registered into SQLite as
/// `local_day()` (see the class below) and the tests need to check that the
/// function agrees with a hand-computed value.
///
/// This is a real time-zone conversion, not `epoch_ms / 86400000`: a fixed offset
/// is wrong for any zone with daylight saving, and wrong by a whole day for every
/// record written just after midnight on the day the clocks move.
[[nodiscard]] std::int64_t local_day_of(std::int64_t epoch_ms) noexcept;

class MP3_API PlayStatsStore {
public:
    PlayStatsStore();
    ~PlayStatsStore();

    PlayStatsStore(const PlayStatsStore&) = delete;
    PlayStatsStore& operator=(const PlayStatsStore&) = delete;

    /// Open the database.  The schema is the shared library schema, so this
    /// store creates its tables on a fresh file just like the others do.
    Status open(const std::string& db_path);
    void close();
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] std::string db_path() const;

    /// This machine's device id, read from `meta.device_id`.
    ///
    /// Empty when the store is closed or when the database has never been opened
    /// by SettingsStore, which is what mints the id.  record_play() reports
    /// InvalidState in that case rather than inventing one: a wrong device id
    /// silently splits this machine's totals into two rows that never merge.
    [[nodiscard]] std::string device_id() const;

    /// Write one play.
    ///
    /// `threshold_percent` is the "counts as a listen" setting as it stands right
    /// now; the decision it produces is stored and never revisited.  The history
    /// row and the totals row are written in one transaction: a totals row that
    /// counted a play with no history row behind it cannot be explained later.
    Status record_play(const PlayRecord& record, int threshold_percent, RecordResult& out);

    /// History, newest first.  `total` receives the row count before paging.
    Status load_history(int offset, int limit, std::vector<PlayHistoryRow>& out,
                        int& total) const;

    /// Calendar buckets between two Unix-ms instants, ascending by day.
    ///
    /// Empty days are absent rather than zero-filled: the view draws the month
    /// grid itself and a missing day and an empty day look the same there.
    Status load_calendar(std::int64_t from_ms, std::int64_t to_ms,
                         std::vector<PlayCalendarDay>& out) const;

    /// The three totals, read through `v_stats` so hidden entries are excluded.
    Status totals(PlayTotals& out) const;

    /// The most played works, highest first.  Unidentified files are excluded --
    /// a list of "Track 01, 12 plays" tells the user nothing.
    Status top_played(int limit, std::vector<PlayTopEntry>& out) const;

    /// Remove one work from the totals on every device.
    ///
    /// Writes a `stats_hidden` marker rather than deleting rows: this machine only
    /// owns its own `play_stats` row, so a local DELETE would be undone by the
    /// next sync.  A work that is played again after this comes back with only the
    /// plays after the removal.
    Status hide_from_stats(const std::string& stats_key);

    /// Delete one history row on this machine only.  Totals are unaffected --
    /// they were accumulated when the play happened.
    Status delete_history_entry(const std::string& uid);

    /// Total history row count, for the settings page and the tests.
    Status history_count(std::int64_t& out) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mp3

#endif  // MP3_PLAY_STATS_H_
