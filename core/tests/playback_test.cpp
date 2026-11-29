// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// End-to-end playback timing: a one second file must take one second to play.
//
// This exists because of a bug that no unit test caught.  FrameRing::write() is
// a partial write by design, and both call sites ignored the return value, so
// whenever the ring was nearly full the tail of a decoder buffer was dropped on
// the floor.  The decoder hands out ~1254 frame granules while the device takes
// 480 at a time, so a partial write was the common case: a 10 s file finished in
// 6.2 s, with a 30 ms period of phase discontinuity heard as crackle plus a
// pitch wobble.  Every unit test still passed, because none of them measured
// wall clock against content length.
//
// The assertions are deliberately loose (+/-10%).  The point is to catch a
// missing or duplicated fraction of the stream, not to police a millisecond of
// driver latency.  The test is skipped with a printed reason when the machine
// has no playback device, so it stays green on a bare builder.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

#include "mp3/player.h"
#include "test_file.h"
#include "test_wav.h"

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool condition, const std::string& what)
{
    ++g_checks;
    if (condition) {
        std::printf("  ok    %s\n", what.c_str());
    } else {
        std::printf("  FAIL  %s\n", what.c_str());
        ++g_failures;
    }
}

/// Play `path` from start to finish and report how long the wall clock took.
/// Returns false when there is nothing to measure (no device, or a file that
/// will not open).
bool measure_playback(const std::string& path, double& wall_seconds,
                      double& reported_duration)
{
    mp3::Player player;
    const mp3::Status status = player.open(path);
    if (!status.ok()) {
        std::printf("  skip  cannot open a device: %s\n", status.describe().c_str());
        return false;
    }

    reported_duration = player.duration_seconds();
    if (reported_duration <= 0.0) {
        std::printf("  skip  the decoder reported no duration\n");
        return false;
    }

    // Audible content at a level nobody would call pleasant in a test run, but
    // not zero either: a gain of exactly zero takes the silent path in
    // render(), which skips the playhead and would never reach end of file.
    player.set_volume(0.001f);

    const auto started = std::chrono::steady_clock::now();
    const mp3::Status play_status = player.play();
    if (!play_status.ok()) {
        std::printf("  skip  cannot start playback: %s\n",
                    play_status.describe().c_str());
        return false;
    }

    const auto deadline = started + std::chrono::seconds(30);
    while (player.is_playing()) {
        player.poll();
        if (std::chrono::steady_clock::now() > deadline) {
            std::printf("  FAIL  playback did not finish within 30 s\n");
            ++g_failures;
            player.close();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const auto finished = std::chrono::steady_clock::now();
    player.close();

    wall_seconds =
        std::chrono::duration<double>(finished - started).count();
    return true;
}

void test_one_second_plays_in_one_second()
{
    std::printf("test_one_second_plays_in_one_second\n");

    const std::string path = "playback_1s.wav";
    // 1.000 s at 44.1 kHz, resampled by the decoder to the device rate.
    if (!mp3::test::write_test_wav(path, 44100, 44100)) {
        std::printf("  skip  could not write the fixture\n");
        return;
    }

    double wall = 0.0;
    double reported = 0.0;
    if (!measure_playback(path, wall, reported)) {
        std::remove(path.c_str());
        return;
    }

    std::printf("  info  content %.3f s, wall clock %.3f s, ratio %.4f\n",
                reported, wall, wall / reported);

    // A dropped-tail bug shows up as wall clock *shorter* than the content; a
    // stall or an underrun shows up as longer.  Both are failures.
    const double ratio = wall / reported;
    check(ratio >= 0.90 && ratio <= 1.10,
          "one second of audio takes one second to play (ratio " +
              std::to_string(ratio) + ")");

    std::remove(path.c_str());
}

void test_no_spurious_device_recovery()
{
    std::printf("test_no_spurious_device_recovery\n");

    // Three seconds of audio, played while polling hard (every millisecond) so
    // that poll() calls land between device callbacks.  Device recovery is
    // expensive -- it tears down and reopens the stream, which is audible -- so
    // a heartbeat that fires on ordinary playback would be worse than the
    // problem it solves.  Against a 10 ms device period, polling this fast
    // leaves gaps where the rendered-frame counter legitimately has not moved.
    // Three seconds of audio at 44.1 kHz.  Note the argument order: frames
    // first, then the rate.
    const std::string path = "playback_stall.wav";
    if (!mp3::test::write_test_wav(path, 44100 * 3, 44100)) {
        std::printf("  skip  could not write the fixture\n");
        return;
    }

    mp3::Player player;
    const mp3::Status opened = player.open(path);
    if (!opened.ok()) {
        std::printf("  skip  cannot open a device: %s\n", opened.describe().c_str());
        std::remove(path.c_str());
        return;
    }
    player.set_volume(0.001f);
    if (!player.play().ok()) {
        std::printf("  skip  cannot start playback\n");
        std::remove(path.c_str());
        return;
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
    while (std::chrono::steady_clock::now() < deadline) {
        player.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const bool still_playing = player.is_playing();
    const double position = player.position_seconds();
    const unsigned recoveries = player.device_recoveries();
    player.close();

    std::printf("  info  after 2.5 s: playing=%d position=%.3f s recoveries=%u\n",
                still_playing ? 1 : 0, position, recoveries);

    check(recoveries == 0,
          "polling faster than the device period does not fake a dead device");
    check(still_playing, "playback survives 2.5 s of 1 ms polling");
    check(position > 1.5,
          "the playhead advanced instead of stalling (position " +
              std::to_string(position) + " s)");

    std::remove(path.c_str());
}

}  // namespace

int main()
{
    std::printf("mp3 playback test\n");
    test_one_second_plays_in_one_second();
    test_no_spurious_device_recovery();
    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
