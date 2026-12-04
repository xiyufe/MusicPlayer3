// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Player: decoder + audio output, wired together.
//
// This is the smallest thing that can actually play a file.  It owns a decode
// thread that keeps a bounded ring buffer full, and hands frames to the device
// from the real-time callback.  Nothing here knows about Qt, files dialogs or
// progress bars -- the UI polls position() and calls play()/pause()/seek().
//
// Threading, spelled out because it is the whole difficulty:
//
//   * one decode thread, started by open(), stopped by close();
//   * one real-time callback on the device thread, which only reads the ring
//     buffer and atomics -- no allocation, no locks, no decoder access;
//   * the app thread calls play/pause/seek/position, all of which are safe at
//     any time and never block for long.
//
// Deliberately not here yet: gapless, crossfade, EQ.  Each of those is a feature
// with its own design, not something to bolt on silently.

#ifndef MP3_PLAYER_H_
#define MP3_PLAYER_H_

#include <cstdint>
#include <memory>
#include <string>

#include "mp3/audio_format.h"
#include "mp3/audio_output.h"
#include "mp3/core.h"
#include "mp3/decoder.h"

namespace mp3 {

class MP3_API Player {
public:
    Player();
    ~Player();

    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    /// Open a file and prepare it for playback.  Does not start playing.
    ///
    /// The device is opened in `Shared` at the device's own native format, and
    /// the decoder is asked to produce exactly that format, so no stream is ever
    /// resampled twice.  Choosing a different device format is a later feature
    /// (see `OutputMode` and the sample-rate policy in the design docs).
    Status open(const std::string& path);

    /// Open a file by descriptor, for sources that have no path.
    ///
    /// Android's Storage Access Framework hands out `content://` URIs, which
    /// only a content resolver can turn into bytes.  The descriptor is
    /// duplicated, so the caller may close its own copy immediately.
    /// `display_name` is used in error messages only.
    ///
    /// Everything else -- device format negotiation, the decode thread, the
    /// position/duration reporting -- is identical to open().
    Status open_fd(int fd, const std::string& display_name);

    /// Stop everything and release the device.  Safe to call when not open.
    void close();

    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] bool is_playing() const noexcept;

    Status play();
    void pause();

    /// Seek to `seconds` from the start.  Clamped to the file's duration.
    Status seek(double seconds);

    /// Current playback position in seconds.  Safe from any thread.
    [[nodiscard]] double position_seconds() const noexcept;

    /// Total duration in seconds, or 0 when nothing is open.
    [[nodiscard]] double duration_seconds() const noexcept;

    /// Format handed to the device -- the one the ring buffer holds.
    [[nodiscard]] AudioFormat output_format() const;

    /// Playback gain, linear amplitude in [0, 1].  1.0 is unity, 0.0 is silence.
    ///
    /// Applied in the real-time callback on the samples after they leave the
    /// ring buffer, so it costs one multiply per sample and never touches the
    /// decoder.  Changes are ramped across one device block (~10 ms) to avoid a
    /// click; asking for a value the current gain already has is a no-op, so a
    /// slider can call this on every pixel without producing a stream of ramps.
    ///
    /// Safe from any thread.  Out-of-range values are clamped, not rejected:
    /// a UI that temporarily computes 1.02 should not stop playback.
    [[nodiscard]] float volume() const noexcept;
    void set_volume(float volume) noexcept;

    /// Path of the open file, empty when closed.
    [[nodiscard]] std::string path() const;

    [[nodiscard]] OutputStats stats() const noexcept;

    /// How many times the player has rebuilt its output stream because the
    /// device went away (headphones unplugged, endpoint removed, another
    /// application took it exclusively).
    ///
    /// Exposed for diagnostics and for tests: a recovery is expensive (it tears
    /// down and reopens the device), so "this number stays zero during ordinary
    /// playback" is a property worth pinning down -- a false positive here
    /// would rebuild the device under every track.
    [[nodiscard]] unsigned device_recoveries() const noexcept;

    /// Whether the current backend can report device changes while playing.
    ///
    /// False means the only way to notice a vanished endpoint is a failed
    /// start(), so pulling the headphones while a track plays will be handled
    /// when the user presses play again rather than immediately.
    [[nodiscard]] bool can_detect_device_changes() const noexcept;

    /// Called by the UI on a timer.  Reaps the end-of-stream state: when the
    /// last frame has been played this stops the device, so a finished track
    /// does not leave a silent stream running.  Cheap and non-blocking.
    void poll();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mp3

#endif  // MP3_PLAYER_H_
