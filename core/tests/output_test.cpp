// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Tests for the real audio output backend (miniaudio).
//
// These tests are deliberately written so that they pass on a machine with no
// sound card: everything that needs a device is skipped with a printed reason
// rather than failing.  What they do assert is the part that must hold anyway,
// and the part that is easy to get wrong:
//
//   * the "no silent conversion" contract -- Shared and BitPerfect either give
//     exactly the requested format or fail, never something else;
//   * Exclusive is allowed to fall back, but must still report a usable format;
//   * a render callback is actually pulled and frames are counted;
//   * flush() while running does not leave the device stopped;
//   * device ids round-trip through open();
//   * the device-change hook is wired without claiming capabilities the backend
//     does not have, and never fires while nothing is happening.
//
// The render callback writes silence, so running the suite does not make noise.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "mp3/audio_format.h"
#include "mp3/audio_output.h"
#include "mp3/core.h"

namespace {

int g_failures = 0;

void check(bool condition, const char* what)
{
    if (!condition) {
        std::printf("  FAIL  %s\n", what);
        ++g_failures;
    } else {
        std::printf("  ok    %s\n", what);
    }
}

void note(const std::string& text)
{
    std::printf("        %s\n", text.c_str());
}

/// Whether the suite is allowed to take the output device in exclusive mode.
///
/// BitPerfect and Exclusive both map to WASAPI exclusive mode in the miniaudio
/// backend, and taking exclusive mode silences whatever the user is listening
/// to in another player -- and leaves some of them unable to resume.  A test
/// suite must never do that behind the developer's back, so exclusive playback
/// is opt-in via MP3_TEST_EXCLUSIVE=1.
bool exclusive_allowed()
{
    const char* flag = std::getenv("MP3_TEST_EXCLUSIVE");
    return flag != nullptr && flag[0] != '\0' && std::strcmp(flag, "0") != 0;
}

/// The default playback device, or nullptr when the machine has none.
const mp3::DeviceInfo* pick_default(const std::vector<mp3::DeviceInfo>& devices)
{
    for (const auto& device : devices) {
        if (device.is_default) return &device;
    }
    return devices.empty() ? nullptr : &devices.front();
}

mp3::AudioFormat device_preferred(const mp3::DeviceInfo& device)
{
    mp3::AudioFormat format = device.preferred_format;
    if (format.sample_rate <= 0) format.sample_rate = 48000;
    if (format.channels == mp3::ChannelLayout::Unknown) {
        format.channels = mp3::ChannelLayout::Stereo;
    }
    if (format.sample_format == mp3::SampleFormat::Unknown) {
        format.sample_format = mp3::SampleFormat::F32;
    }
    return format;
}

/// This is the central invariant: whatever the backend says it opened, it must
/// be exactly what was asked for, or the open must have failed.
void check_no_silent_conversion(bool opened, const mp3::Status& status,
                                const mp3::AudioFormat& requested,
                                const mp3::AudioFormat& actual, const char* what)
{
    if (!opened) {
        const bool clean_failure = status.code() != mp3::ErrorCode::Ok;
        check(clean_failure, what);
        if (clean_failure) {
            note(std::string("refused with: ") + status.describe());
        }
        return;
    }

    const bool matches = actual.sample_rate == requested.sample_rate &&
                         actual.channels == requested.channels &&
                         actual.sample_format == requested.sample_format;
    check(matches, what);
    if (!matches) {
        note(std::string("requested ") + std::to_string(requested.sample_rate) + " Hz/" +
             std::to_string(requested.channel_count()) + "ch/" +
             std::string(mp3::to_string(requested.sample_format)) + ", got " +
             std::to_string(actual.sample_rate) + " Hz/" +
             std::to_string(actual.channel_count()) + "ch/" +
             std::string(mp3::to_string(actual.sample_format)));
    }
}

// ---------------------------------------------------------------------------

void test_enumerate()
{
    std::printf("[output: enumerate]\n");

    mp3::Status status;
    auto output = mp3::create_audio_output(mp3::OutputBackend::Auto, status);
    if (!output) {
        note(std::string("no audio backend: ") + status.describe());
        check(status.code() == mp3::ErrorCode::NotSupported ||
                  status.code() == mp3::ErrorCode::NotFound ||
                  status.code() == mp3::ErrorCode::DeviceError,
              "backend creation fails with a specific reason");
        return;
    }
    check(status.ok(), "Auto backend created");

    const auto devices = output->devices();
    note("playback devices: " + std::to_string(devices.size()));
    for (const auto& device : devices) {
        std::printf("        [%s] %s (%d ch, %d-%d Hz)\n", device.id.c_str(),
                    device.name.c_str(), device.max_channels, device.min_sample_rate,
                    device.max_sample_rate);
    }

    check(!devices.empty(), "at least one playback device is reported");
    for (const auto& device : devices) {
        check(!device.id.empty(), "every device has an opaque id");
        check(!device.name.empty(), "every device has a name");
        check(device.max_channels >= 1, "channel count is at least one");
    }

    int defaults = 0;
    for (const auto& device : devices) {
        if (device.is_default) ++defaults;
    }
    check(defaults == 1, "exactly one device is flagged as default");
}

void test_shared_honours_format()
{
    std::printf("[output: shared mode honours the format]\n");

    mp3::Status status;
    auto output = mp3::create_audio_output(mp3::OutputBackend::Auto, status);
    if (!output) {
        note("skipped, no audio backend");
        return;
    }
    const auto devices = output->devices();
    const auto* device = pick_default(devices);
    if (device == nullptr) {
        note("skipped, no playback device");
        return;
    }

    // The device's own preferred format is by definition available without
    // conversion, so this must open.
    const mp3::AudioFormat native = device_preferred(*device);
    status = output->open(device->id, native, mp3::OutputMode::Shared);
    check(status.ok(), "shared mode opens at the device native format");
    if (status.ok()) {
        check(output->is_open(), "is_open() agrees");
        check_no_silent_conversion(true, status, native, output->format(),
                                   "the opened format equals the requested format");
        check(output->buffer_frames() > 0, "buffer_frames() is positive");
        note("block size: " + std::to_string(output->buffer_frames()) + " frames");
        output->close();
        check(!output->is_open(), "close() clears is_open()");
    }

    // A deliberately awkward rate: whatever happens, it must not be silently
    // converted.
    mp3::AudioFormat odd = native;
    odd.sample_rate = (native.sample_rate == 22050) ? 24000 : 22050;
    status = output->open(device->id, odd, mp3::OutputMode::Shared);
    check_no_silent_conversion(status.ok(), status, odd,
                               status.ok() ? output->format() : mp3::AudioFormat{},
                               "shared mode never silently resamples");
    if (status.ok()) output->close();
}

void test_bitperfect_contract()
{
    std::printf("[output: bit perfect is honest]\n");

    if (!exclusive_allowed()) {
        note("skipped, exclusive mode is opt-in (set MP3_TEST_EXCLUSIVE=1) -- "
             "the backend maps BitPerfect to WASAPI exclusive, which would "
             "silence whatever the user is playing");
        return;
    }

    mp3::Status status;
    auto output = mp3::create_audio_output(mp3::OutputBackend::Auto, status);
    if (!output) {
        note("skipped, no audio backend");
        return;
    }
    const auto devices = output->devices();
    const auto* device = pick_default(devices);
    if (device == nullptr) {
        note("skipped, no playback device");
        return;
    }

    // Ask for the device's own format: this is the one case where bit perfect
    // can plausibly be granted.
    const mp3::AudioFormat native = device_preferred(*device);
    status = output->open(device->id, native, mp3::OutputMode::BitPerfect);
    check_no_silent_conversion(status.ok(), status, native,
                               status.ok() ? output->format() : mp3::AudioFormat{},
                               "bit perfect either matches exactly or refuses");
    if (status.ok()) {
        note("granted at the device native format");
        output->close();
    }

    // And a rate the device does not run at: bit perfect must refuse rather
    // than open a resampling stream.
    mp3::AudioFormat wrong = native;
    wrong.sample_rate = (native.sample_rate == 96000) ? 44100 : 96000;
    status = output->open(device->id, wrong, mp3::OutputMode::BitPerfect);
    if (!status.ok()) {
        check(true, "bit perfect refuses an unresampling-required rate");
        note(std::string("refused with: ") + status.describe());
    } else {
        check_no_silent_conversion(true, status, wrong, output->format(),
                                   "bit perfect granted only an exact match");
        output->close();
    }
}

void test_exclusive_contract()
{
    std::printf("[output: exclusive mode]\n");

    if (!exclusive_allowed()) {
        note("skipped, exclusive mode is opt-in (set MP3_TEST_EXCLUSIVE=1) -- "
             "opening the device exclusively would silence whatever the user "
             "is playing in another application");
        return;
    }

    mp3::Status status;
    auto output = mp3::create_audio_output(mp3::OutputBackend::Auto, status);
    if (!output) {
        note("skipped, no audio backend");
        return;
    }
    const auto devices = output->devices();
    const auto* device = pick_default(devices);
    if (device == nullptr) {
        note("skipped, no playback device");
        return;
    }

    // Exclusive is allowed to fall back to the device mix format, so the only
    // requirement is a clean answer either way.
    const mp3::AudioFormat native = device_preferred(*device);
    status = output->open(device->id, native, mp3::OutputMode::Exclusive);
    if (!status.ok()) {
        note(std::string("exclusive refused (another app may hold it): ") +
             status.describe());
        check(status.code() == mp3::ErrorCode::Busy ||
                  status.code() == mp3::ErrorCode::NotSupported ||
                  status.code() == mp3::ErrorCode::DeviceError,
              "exclusive refusal carries a meaningful error code");
        return;
    }
    check(status.ok(), "exclusive mode opened");
    check(output->format().sample_rate > 0, "exclusive reports a usable format");
    note("exclusive format: " + std::to_string(output->format().sample_rate) + " Hz/" +
         std::to_string(output->format().channel_count()) + "ch");
    output->close();
}

void test_render_and_flush()
{
    std::printf("[output: render, stop, flush]\n");

    mp3::Status status;
    auto output = mp3::create_audio_output(mp3::OutputBackend::Auto, status);
    if (!output) {
        note("skipped, no audio backend");
        return;
    }
    const auto devices = output->devices();
    const auto* device = pick_default(devices);
    if (device == nullptr) {
        note("skipped, no playback device");
        return;
    }

    const mp3::AudioFormat format = device_preferred(*device);
    status = output->open(device->id, format, mp3::OutputMode::Shared);
    if (!status.ok()) {
        note(std::string("skipped, cannot open the device: ") + status.describe());
        return;
    }

    std::atomic<int> callbacks{0};
    std::atomic<bool> wrong_size{false};

    // Silence only: the suite must not make noise on a developer machine.
    status = output->set_render_callback(
        [&callbacks, &wrong_size, format](uint8_t* dst, int frame_count,
                                          const mp3::AudioFormat& requested) {
            if (requested.sample_rate != format.sample_rate ||
                requested.channels != format.channels) {
                wrong_size.store(true);
            }
            const auto bytes = static_cast<std::size_t>(frame_count) *
                               static_cast<std::size_t>(requested.bytes_per_frame());
            std::memset(dst, 0, bytes);
            callbacks.fetch_add(1);
        });
    check(status.ok(), "set_render_callback() accepts a valid callback");

    status = output->start();
    check(status.ok(), "start() succeeds");
    std::this_thread::sleep_for(std::chrono::milliseconds(250));

    const auto first = output->stats();
    note("after 250 ms: callbacks=" + std::to_string(callbacks.load()) +
         " frames=" + std::to_string(first.frames_rendered));
    check(callbacks.load() > 0, "the device pulled audio at least once");
    check(first.frames_rendered > 0, "frames_rendered is counted");
    check(!wrong_size.load(), "the callback always saw the opened format");

    // flush() while running is stop -> start under the hood; the device must end
    // up running again, and the render callback must keep being called.
    status = output->flush();
    check(status.ok(), "flush() while running succeeds");
    const int before = callbacks.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    check(callbacks.load() > before, "the stream keeps running after flush()");

    output->stop();
    const auto after_stop = output->stats();
    const int settled = callbacks.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    check(callbacks.load() == settled, "stop() actually stops the callbacks");
    check(after_stop.frames_rendered >= first.frames_rendered,
          "frames continue to accumulate across a flush");

    output->close();
    check(!output->is_open(), "close() after rendering leaves the output closed");
}

void test_device_change_wiring()
{
    std::printf("[output: device change wiring]\n");

    mp3::Status status;
    auto output = mp3::create_audio_output(mp3::OutputBackend::Null, status);
    check(output != nullptr, "the null backend is always available");
    // The null backend has no OS notification of any kind, and pretending
    // otherwise would hide a real gap: a caller that trusts the flag to mean
    // "you will hear about unplugs" must get false here.
    check(!output->can_detect_device_changes(),
          "the null backend does not claim to detect device changes");
    output->set_device_changed_callback([]() {});
    check(true, "installing a callback on a backend without notifications is harmless");

    auto real = mp3::create_audio_output(mp3::OutputBackend::Auto, status);
    if (!real) {
        note("skipped the real backend, none available");
        return;
    }

    const auto devices = real->devices();
    const auto* device = pick_default(devices);
    if (device == nullptr) {
        note("skipped, no playback device");
        return;
    }

    // Before open() the backend may or may not have subscribed yet; what must
    // hold is that the answer is stable and that opening does not leave it
    // stuck at false when the platform does have notifications.
    const bool before_open = real->can_detect_device_changes();
    note(std::string("can_detect_device_changes before open: ") +
         (before_open ? "true" : "false"));

    const mp3::AudioFormat format = device_preferred(*device);
    status = real->open(device->id, format, mp3::OutputMode::Shared);
    if (!status.ok()) {
        note(std::string("skipped, cannot open the device: ") + status.describe());
        return;
    }

    std::atomic<int> changes{0};
    real->set_device_changed_callback([&changes]() { changes.fetch_add(1); });
    check(true, "installing a callback on an open device is accepted");

    // Give the platform a moment; no device change is expected, so the count
    // must stay at zero.  A callback that fires here would mean we rebuild the
    // stream for no reason on every track.
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    check(changes.load() == 0, "no spurious device-change callback while idle");

    // Clearing the callback must be safe while the platform thread may be
    // inside it; we cannot force a notification, so this only proves the
    // assignment itself does not misbehave.
    real->set_device_changed_callback({});
    check(true, "clearing the callback is accepted");

    real->close();
    check(!real->is_open(), "close() leaves the output closed");
}

void test_state_machine()
{
    std::printf("[output: state machine]\n");

    mp3::Status status;
    auto output = mp3::create_audio_output(mp3::OutputBackend::Null, status);
    check(output != nullptr, "the null backend is always available");

    // Everything below is backend independent and must be rejected up front.
    check(!output->start().ok(), "start() before open() is rejected");
    check(!output->flush().ok(), "flush() before open() is rejected");
    check(!output->set_render_callback({}).ok(), "an empty render callback is rejected");
    check(output->buffer_frames() == 0, "buffer_frames() is zero before open()");

    const mp3::AudioFormat bad = [] {
        mp3::AudioFormat f;
        f.sample_rate = 0;
        return f;
    }();
    check(!output->open("", bad, mp3::OutputMode::Shared).ok(),
          "a zero sample rate is rejected");

    mp3::AudioFormat planar;
    planar.sample_format = mp3::SampleFormat::F32P;
    check(!output->open("", planar, mp3::OutputMode::Shared).ok(),
          "planar formats are rejected before reaching the device");
}

}  // namespace

int main()
{
    std::printf("MusicPlayer3 audio output test (v%s)\n\n",
                mp3::version_string().data());

    test_state_machine();
    test_enumerate();
    test_shared_honours_format();
    test_bitperfect_contract();
    test_exclusive_contract();
    test_render_and_flush();
    test_device_change_wiring();

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
