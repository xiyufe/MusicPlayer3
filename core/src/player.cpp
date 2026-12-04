// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Player implementation: one SPSC frame ring between a decode thread and the
// device's real-time callback.

#include "mp3/player.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "mp3/gain.h"

namespace mp3 {
namespace {

// A single-producer / single-consumer ring of interleaved frames.
//
// The producer is the decode thread, the consumer is the device callback.  A
// seek occasionally makes the decode thread a second consumer while it drains
// stale audio, so read() uses compare-exchange rather than a plain store: two
// consumers then still get disjoint frames instead of corrupting the index.
class FrameRing {
public:
    void reset(int frames_per_block, int bytes_per_frame)
    {
        bpf_ = static_cast<uint64_t>(bytes_per_frame);
        // Half a second of audio, but never smaller than a handful of device
        // periods: undersized rings underrun on the first scheduling hiccup.
        const uint64_t wanted = 24000;  // 0.5 s at 48 kHz
        const uint64_t floor_frames =
            std::max<uint64_t>(4096, static_cast<uint64_t>(frames_per_block) * 4);
        capacity_ = std::max(wanted, floor_frames);
        data_.assign(static_cast<size_t>(capacity_ * bpf_), 0);
        write_.store(0, std::memory_order_relaxed);
        read_.store(0, std::memory_order_relaxed);
    }

    [[nodiscard]] uint64_t capacity_frames() const noexcept { return capacity_; }

    [[nodiscard]] uint64_t available() const noexcept
    {
        const uint64_t w = write_.load(std::memory_order_acquire);
        const uint64_t r = read_.load(std::memory_order_acquire);
        return (w >= r) ? (w - r) : 0;
    }

    [[nodiscard]] uint64_t free_frames() const noexcept
    {
        const uint64_t avail = available();
        return (avail >= capacity_) ? 0 : (capacity_ - avail);
    }

    /// Producer side.  Returns the number of frames actually written.
    uint64_t write(const uint8_t* src, uint64_t frames)
    {
        const uint64_t w = write_.load(std::memory_order_relaxed);
        const uint64_t r = read_.load(std::memory_order_acquire);
        const uint64_t used = (w >= r) ? (w - r) : capacity_;
        const uint64_t space = (used >= capacity_) ? 0 : (capacity_ - used);
        const uint64_t n = std::min(frames, space);
        if (n == 0) return 0;

        uint64_t at = w % capacity_;
        uint64_t left = n;
        while (left > 0) {
            const uint64_t run = std::min(left, capacity_ - at);
            std::memcpy(data_.data() + static_cast<size_t>(at * bpf_),
                        src + static_cast<size_t>((n - left) * bpf_),
                        static_cast<size_t>(run * bpf_));
            left -= run;
            at = (at + run) % capacity_;
        }
        write_.store(w + n, std::memory_order_release);
        return n;
    }

    /// Consumer side.  Returns the number of frames actually read.
    uint64_t read(uint8_t* dst, uint64_t frames)
    {
        uint64_t r = read_.load(std::memory_order_relaxed);
        for (;;) {
            const uint64_t w = write_.load(std::memory_order_acquire);
            const uint64_t avail = (w >= r) ? (w - r) : 0;
            const uint64_t n = std::min(frames, avail);
            if (n == 0) return 0;
            if (read_.compare_exchange_weak(r, r + n, std::memory_order_acq_rel,
                                            std::memory_order_relaxed)) {
                uint64_t at = r % capacity_;
                uint64_t left = n;
                while (left > 0) {
                    const uint64_t run = std::min(left, capacity_ - at);
                    std::memcpy(dst + static_cast<size_t>((n - left) * bpf_),
                                data_.data() + static_cast<size_t>(at * bpf_),
                                static_cast<size_t>(run * bpf_));
                    left -= run;
                    at = (at + run) % capacity_;
                }
                return n;
            }
            // Lost the race to another consumer: r was reloaded, try again.
        }
    }

private:
    std::vector<uint8_t> data_;
    uint64_t capacity_ = 0;
    uint64_t bpf_ = 0;
    std::atomic<uint64_t> write_{0};
    std::atomic<uint64_t> read_{0};
};

}  // namespace

class Player::Impl {
public:
    Impl() = default;
    ~Impl() { close(); }

    Status open(const std::string& path);
    Status open_fd(int fd, const std::string& display_name);
    void close();
    Status play();
    void pause();
    Status seek(double seconds);
    void poll();

    [[nodiscard]] bool is_open() const noexcept { return open_.load(); }
    [[nodiscard]] bool is_playing() const noexcept { return playing_.load(); }
    [[nodiscard]] double position_seconds() const noexcept
    {
        const int rate = format_.sample_rate;
        if (rate <= 0) return 0.0;
        return static_cast<double>(playhead_.load(std::memory_order_relaxed)) /
               static_cast<double>(rate);
    }
    [[nodiscard]] double duration_seconds() const noexcept { return duration_; }
    [[nodiscard]] AudioFormat output_format() const { return format_; }
    [[nodiscard]] float volume() const noexcept
    {
        return volume_target_.load(std::memory_order_relaxed);
    }
    void set_volume(float value) noexcept
    {
        if (!(value > 0.0f)) value = 0.0f;   // also catches NaN
        if (value > 1.0f) value = 1.0f;
        // Store unconditionally: the callback compares against its own running
        // gain, so writing the same value again costs nothing and keeps this
        // function branch-free for a slider that fires on every pixel.
        volume_target_.store(value, std::memory_order_relaxed);
    }
    [[nodiscard]] std::string path() const
    {
        std::lock_guard<std::mutex> lock(path_mutex_);
        return path_;
    }
    [[nodiscard]] OutputStats stats() const noexcept
    {
        return output_ ? output_->stats() : OutputStats{};
    }
    [[nodiscard]] unsigned device_recoveries() const noexcept
    {
        return recoveries_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] bool can_detect_device_changes() const noexcept
    {
        return output_ && output_->can_detect_device_changes();
    }

private:
    /// The body of both open() and open_fd(): everything except how the bytes
    /// are reached is identical, and duplicating 90 lines to change one call
    /// would guarantee the two drift apart.  `fd < 0` means "open by path".
    Status open_with_source(const std::string& path, int fd,
                            const std::string& display_name);

    void decode_loop();
    void render(uint8_t* dst, int frame_count);
    void stop_thread();

    /// Bring the stream back after the device went away (headset unplugged,
    /// endpoint removed, another application grabbing it exclusively).
    ///
    /// Reopening is the only reliable recovery: the endpoint the old stream was
    /// bound to no longer exists, so start() fails forever with MA_UNAVAILABLE
    /// ("Resource unavailable") and no amount of poking revives it.  open()
    /// re-resolves the current default device, so pulling the headphones moves
    /// playback to the speakers rather than dying.
    ///
    /// Only ever called on the control thread: miniaudio documents that a
    /// device must not be restarted or uninitialized from its notification
    /// callback.
    bool recover_device(bool resume);

    /// Act on a device change raised by the backend.  Called from poll().
    void handle_device_change();

    /// Move whatever is left in the carry buffer into the ring.  Returns true
    /// once the carry is empty, false when the ring is still full.
    bool flush_carry();
    /// True when no decoded frame is waiting to reach the ring.  Used by poll()
    /// so end-of-file is only reported after the last frame has been handed to
    /// the device, not merely after the decoder ran out.
    [[nodiscard]] bool carry_empty() const noexcept
    {
        return carry_frames_.load(std::memory_order_acquire) == 0;
    }
    void fill_at_least(uint64_t frames);
    /// Same as fill_at_least(), but for the caller that owns the decoder before
    /// the decode thread exists.  Keeping the two separate is not cosmetic: a
    /// Decoder is single threaded by contract, so prefilling from the UI thread
    /// while the worker runs is a data race, and it crashed exactly that way.
    void prefill(uint64_t frames);
    bool read_once_into_ring();

    std::unique_ptr<AudioOutput> output_;
    std::unique_ptr<Decoder> decoder_;
    std::thread worker_;

    FrameRing ring_;
    AudioFormat format_{};
    double duration_ = 0.0;

    std::atomic<bool> open_{false};
    std::atomic<bool> running_{false};   // decode thread should keep going
    std::atomic<bool> playing_{false};   // device is started
    std::atomic<bool> eof_{false};
    std::atomic<bool> silent_{false};    // callback must output silence
    std::atomic<int64_t> playhead_{0};   // frames from file start, delivered

    std::atomic<bool> seek_pending_{false};
    std::atomic<int64_t> seek_target_{0};

    // Volume, and the gain the callback is currently ramping from.  Kept in
    // plain floats rather than atomics because only the callback touches them;
    // `volume_target_` is the only cross-thread half, and floats that small are
    // atomic on every target we build for in practice -- but the standard does
    // not promise that, so it is an atomic to keep the sanitizers quiet.
    std::atomic<float> volume_target_{1.0f};
    float volume_current_ = 1.0f;   // callback thread only

    mutable std::mutex path_mutex_;
    std::string path_;

    // Scratch buffer for the decode thread; only it touches this.
    std::vector<uint8_t> scratch_;

    // Frames the ring had no room for, kept here instead of being dropped.
    // FrameRing::write() is partial-write by design (a producer must not block
    // the audio callback), so the caller owns the remainder.  Ignoring it is a
    // silent, permanent loss of audio -- that bug played a 10 s file in 6.2 s
    // with a 30 ms period of phase discontinuity, heard as crackle plus a
    // pitch/speed wobble.  Only the decode thread touches these.
    std::vector<uint8_t> carry_;
    // Atomic because poll() runs on the app thread and must not report
    // end-of-file while frames are still stranded here.  The offset is only
    // touched by the decode thread.
    std::atomic<uint64_t> carry_frames_{0};
    uint64_t carry_offset_ = 0;   // frames already moved out of carry_

    // --- device loss detection -------------------------------------------
    // The backend reports "the endpoint moved" through a callback that runs on
    // the OS audio thread, where we are forbidden to restart the device.  So
    // the callback only raises a flag; poll() acts on it from the control
    // thread.
    std::atomic<uint64_t> device_changed_{0};

    // Set while recover_device() runs, so a recovery that itself trips the
    // notification callback cannot recurse.
    std::atomic<bool> recovering_{false};

    // Recoveries performed so far; see Player::device_recoveries().
    std::atomic<unsigned> recoveries_{0};
};

Status Player::Impl::open(const std::string& path)
{
    return open_with_source(path, -1, std::string());
}

Status Player::Impl::open_fd(int fd, const std::string& display_name)
{
    return open_with_source(std::string(), fd, display_name);
}

Status Player::Impl::open_with_source(const std::string& path, int fd,
                                      const std::string& display_name)
{
    close();

    Status status;
    auto output = create_audio_output(OutputBackend::Auto, status);
    if (!output) {
        return status;
    }

    const auto devices = output->devices();
    const DeviceInfo* device = nullptr;
    for (const auto& candidate : devices) {
        if (candidate.is_default) device = &candidate;
    }
    if (device == nullptr && !devices.empty()) device = &devices.front();
    if (device == nullptr) {
        return make_error(ErrorCode::DeviceError, "no playback device is available");
    }

    // Ask the decoder for exactly what the device runs at.  Resampling here
    // would be the second conversion in the chain, and there is no reason to
    // pay for two.
    AudioFormat wanted = device->preferred_format;
    if (wanted.sample_rate <= 0) wanted.sample_rate = 48000;
    if (wanted.channels == ChannelLayout::Unknown) wanted.channels = ChannelLayout::Stereo;
    if (wanted.sample_format == SampleFormat::Unknown ||
        is_planar(wanted.sample_format)) {
        wanted.sample_format = SampleFormat::F32;
    }

    DecoderOptions options;
    options.output_format = wanted;
    auto decoder = fd >= 0 ? create_decoder_fd(fd, display_name, options, status)
                           : create_decoder(path, options, status);
    if (!decoder) {
        return status;
    }

    // The decoder may not be able to produce the exact device format (an exotic
    // device format, for instance), so trust what it actually configured.
    const AudioFormat decoded_format = decoder->info().format;
    if (decoded_format.sample_rate <= 0) {
        return make_error(ErrorCode::DecodeError,
                          "the decoder reported no usable output format");
    }

    status = output->open(device->id, decoded_format, OutputMode::Shared);
    if (!status.ok()) {
        // The device refused the decoder's format.  Report both sides: this is
        // the one failure mode where the message is genuinely needed.
        return make_error(status.code(),
                          std::string("cannot open the audio device: ") +
                              status.message());
    }

    format_ = output->format();
    duration_ = decoder->info().duration_seconds;
    ring_.reset(output->buffer_frames(), format_.bytes_per_frame());
    carry_frames_.store(0, std::memory_order_relaxed);
    carry_offset_ = 0;

    output_ = std::move(output);
    decoder_ = std::move(decoder);

    // One block of scratch is enough: the decode loop reads no more than the
    // ring's free space per iteration.
    scratch_.assign(static_cast<size_t>(ring_.capacity_frames() *
                                        static_cast<uint64_t>(format_.bytes_per_frame())),
                    0);

    {
        std::lock_guard<std::mutex> lock(path_mutex_);
        // The path is what the UI shows and what the queue stores; a descriptor
        // has no path, so the display name stands in for it.  It is never
        // reopened by path, so this cannot be mistaken for a real location.
        path_ = fd >= 0 ? display_name : path;
    }

    playhead_.store(0, std::memory_order_relaxed);
    eof_.store(false, std::memory_order_relaxed);
    silent_.store(false, std::memory_order_relaxed);
    seek_pending_.store(false, std::memory_order_relaxed);
    playing_.store(false, std::memory_order_relaxed);
    volume_current_ = volume_target_.load(std::memory_order_relaxed);

    Status cb_status = output_->set_render_callback(
        [this](uint8_t* dst, int frame_count, const AudioFormat&) {
            render(dst, frame_count);
        });
    if (!cb_status.ok()) {
        decoder_->close();
        decoder_.reset();
        output_.reset();
        return cb_status;
    }

    // The backend may lose the endpoint at any time.  It cannot restart the
    // device itself (that must happen on this thread), so it just tells us and
    // we recover from poll()/play().
    device_changed_.store(0, std::memory_order_relaxed);
    output_->set_device_changed_callback([this]() {
        device_changed_.fetch_add(1, std::memory_order_release);
    });

    running_.store(true, std::memory_order_release);

    // Prefill on this thread, before the worker exists: the decoder must only
    // ever be touched by one thread, and that is the whole reason this is not
    // a call to the worker's fill helper.
    prefill(static_cast<uint64_t>(output_->buffer_frames()) * 2);

    worker_ = std::thread(&Impl::decode_loop, this);

    open_.store(true, std::memory_order_release);
    return Status::success();
}

void Player::Impl::close()
{
    if (!open_.load(std::memory_order_acquire) && !output_ && !decoder_) {
        return;
    }
    open_.store(false, std::memory_order_release);
    playing_.store(false, std::memory_order_release);

    if (output_) {
        output_->stop();
    }
    stop_thread();

    if (decoder_) {
        decoder_->close();
        decoder_.reset();
    }
    if (output_) {
        output_->close();
        output_.reset();
    }

    format_ = AudioFormat{};
    duration_ = 0.0;
    playhead_.store(0, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(path_mutex_);
        path_.clear();
    }
}

void Player::Impl::stop_thread()
{
    running_.store(false, std::memory_order_release);
    if (worker_.joinable()) {
        worker_.join();
    }
}

Status Player::Impl::play()
{
    if (!open_.load(std::memory_order_acquire)) {
        return make_error(ErrorCode::InvalidState, "play() before open()");
    }
    if (playing_.load(std::memory_order_acquire)) {
        return Status::success();
    }
    const Status status = output_->start();
    if (status.ok()) {
        playing_.store(true, std::memory_order_release);
        return Status::success();
    }

    // A failed start usually means the endpoint the stream was bound to is
    // gone (headphones unplugged, another app took it exclusively).  Retrying
    // the same stream can never work -- the device object still points at the
    // vanished endpoint -- so rebind to whatever the default device is now.
    // Reported once to the caller only if the rebind also fails; otherwise the
    // user's "play" simply works and there is nothing to apologise for.
    if (status.code() == ErrorCode::DeviceError ||
        status.code() == ErrorCode::DeviceDisconnected ||
        status.code() == ErrorCode::NotFound) {
        if (recover_device(true)) return Status::success();
    }
    return status;
}

void Player::Impl::pause()
{
    if (!open_.load(std::memory_order_acquire)) {
        return;
    }
    if (!playing_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    // stop() guarantees the callback is not running when it returns, so no
    // audio from this point can advance the playhead.
    output_->stop();
}

Status Player::Impl::seek(double seconds)
{
    if (!open_.load(std::memory_order_acquire)) {
        return make_error(ErrorCode::InvalidState, "seek() before open()");
    }
    const int rate = format_.sample_rate;
    if (rate <= 0) {
        return make_error(ErrorCode::InvalidState, "seek() with no stream open");
    }

    int64_t target = static_cast<int64_t>(seconds * static_cast<double>(rate));
    if (target < 0) target = 0;
    const int64_t total =
        static_cast<int64_t>(duration_ * static_cast<double>(rate));
    if (total > 0 && target > total) target = total;

    silent_.store(true, std::memory_order_release);
    seek_target_.store(target, std::memory_order_relaxed);
    seek_pending_.store(true, std::memory_order_release);

    // Wait for the decode thread to finish the move.  A seek is a user action,
    // so blocking the caller's thread for a few milliseconds is honest and far
    // simpler than a second state machine.  The bound keeps a wedged decoder
    // from hanging the UI forever.
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
    while (seek_pending_.load(std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() > deadline) {
            return make_error(ErrorCode::Internal, "the decoder did not seek in time");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return Status::success();
}

void Player::Impl::poll()
{
    if (!open_.load(std::memory_order_acquire)) return;

    // Before anything else: did the OS move the stream to another endpoint?  The
    // backend only raises a flag (it runs on the audio thread, where restarting
    // a device is forbidden); the rebuild happens here.
    handle_device_change();

    if (!open_.load(std::memory_order_acquire)) return;
    if (!eof_.load(std::memory_order_acquire)) return;
    if (ring_.available() != 0) return;
    // Frames held in the carry buffer have not reached the device yet; treating
    // them as finished playback would silently trim the tail of every track.
    if (!carry_empty()) return;
    // Everything decoded has been played: stop the device rather than letting a
    // silent stream run forever.
    if (playing_.load(std::memory_order_acquire)) {
        pause();
        playhead_.store(
            static_cast<int64_t>(duration_ * static_cast<double>(format_.sample_rate)),
            std::memory_order_relaxed);
    }
}

void Player::Impl::handle_device_change()
{
    if (!open_.load(std::memory_order_acquire)) return;
    if (recovering_.load(std::memory_order_acquire)) return;

    if (device_changed_.exchange(0, std::memory_order_acq_rel) == 0) return;

    // Nothing is being played, so nothing is at risk: the stream may be bound to
    // an endpoint that just vanished, but the user cannot hear that.  Rebuilding
    // here would be actively harmful -- unplugging the headphones while paused
    // would tear the player down (there may be no other endpoint to reopen), and
    // the position would be lost for no reason.  play() recovers on demand.
    if (!playing_.load(std::memory_order_acquire)) return;

    // The endpoint we were bound to moved (headphones unplugged or plugged in,
    // the default device changed in the sound control panel, a device was
    // disabled).  miniaudio does attempt its own re-route, but two things make
    // that insufficient on its own: when the re-route fails it logs a line and
    // returns without notifying anybody, and it does not re-resolve *which*
    // device is the default now.  The symptom is the one worth remembering --
    // pull the headphones, plug them back in, and playback keeps coming out of
    // the speakers because the old stream is still bound to the old endpoint.
    //
    // Rebuilding against the current default endpoint is the only way to be
    // sure.  It costs one short gap, and it happens only when the OS says the
    // device actually moved, so ordinary playback never pays for it.
    recover_device(true);
}

bool Player::Impl::recover_device(bool resume)
{
    bool expected = false;
    if (!recovering_.compare_exchange_strong(expected, true,
                                             std::memory_order_acq_rel)) {
        return false;   // already recovering; the outer call owns it
    }
    struct Guard {
        std::atomic<bool>& flag;
        ~Guard() { flag.store(false, std::memory_order_release); }
    } guard{recovering_};

    std::string saved_path;
    {
        std::lock_guard<std::mutex> lock(path_mutex_);
        saved_path = path_;
    }
    if (saved_path.empty()) return false;

    const double position = position_seconds();
    const bool was_playing = playing_.load(std::memory_order_acquire);
    const float saved_volume = volume_target_.load(std::memory_order_relaxed);

    // Full teardown, then a fresh bind to whatever the default endpoint is
    // now.  Reusing the old device object cannot work: it still refers to the
    // endpoint that vanished.
    close();

    const Status opened_again = open(saved_path);
    if (!opened_again.ok()) return false;
    recoveries_.fetch_add(1, std::memory_order_relaxed);

    // open() zeroes the playhead; put the listener back where they were.
    if (position > 0.0) {
        const Status sought = seek(position);
        if (!sought.ok()) {
            // Position is lost but audio still works -- keep the recovery.
        }
    }
    set_volume(saved_volume);

    if (!resume && !was_playing) return true;

    const Status started = output_->start();
    if (!started.ok()) return false;
    playing_.store(true, std::memory_order_release);
    return true;
}

bool Player::Impl::flush_carry()
{
    const uint64_t total = carry_frames_.load(std::memory_order_acquire);
    if (total == 0) return true;

    const size_t bpf = static_cast<size_t>(format_.bytes_per_frame());
    const uint64_t remaining = total - carry_offset_;
    const uint64_t written =
        ring_.write(carry_.data() + static_cast<size_t>(carry_offset_ * bpf),
                    remaining);
    carry_offset_ += written;
    if (carry_offset_ < total) return false;   // ring still full

    carry_frames_.store(0, std::memory_order_release);
    carry_offset_ = 0;
    return true;
}

bool Player::Impl::read_once_into_ring()
{
    // Anything held back from an earlier read has to reach the ring first, or
    // the frames would be reordered.  If it will not fit, this call cannot make
    // progress at all and the caller waits for the device.
    if (!flush_carry()) return false;
    if (ring_.free_frames() == 0) return false;

    AudioBuffer buffer;
    const Status status = decoder_->read(buffer);
    if (status.code() == ErrorCode::EndOfStream) {
        eof_.store(true, std::memory_order_release);
        return false;
    }
    if (!status.ok()) {
        // A decode error mid-file ends playback rather than looping on it.
        eof_.store(true, std::memory_order_release);
        return false;
    }
    if (buffer.empty()) return true;

    const uint64_t frames = static_cast<uint64_t>(buffer.frame_count);
    const uint64_t written = ring_.write(buffer.data, frames);
    if (written < frames) {
        // Keep the tail.  Dropping it here is what made playback run fast and
        // crackle: the decoder hands us ~1254 frame MP3 granules while the
        // device consumes 480 at a time, so the ring is nearly full most of the
        // time and a partial write was the common case, not the rare one.
        const size_t bpf = static_cast<size_t>(format_.bytes_per_frame());
        const size_t need = static_cast<size_t>(frames - written) * bpf;
        if (carry_.size() < need) carry_.resize(need);
        std::memcpy(carry_.data(), buffer.data + static_cast<size_t>(written * bpf), need);
        carry_offset_ = 0;
        // Publish last: flush_carry() and poll() read this as the "frames still
        // stranded" flag, and the payload must already be in place.
        carry_frames_.store(frames - written, std::memory_order_release);
    }
    return true;
}

void Player::Impl::prefill(uint64_t frames)
{
    while (ring_.available() < frames) {
        if (eof_.load(std::memory_order_acquire)) return;
        if (!read_once_into_ring()) {
            if (eof_.load(std::memory_order_acquire)) return;
            continue;
        }
    }
}

void Player::Impl::fill_at_least(uint64_t frames)
{
    while (running_.load(std::memory_order_acquire) &&
           ring_.available() < frames) {
        if (eof_.load(std::memory_order_acquire)) return;
        if (ring_.free_frames() == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        if (!read_once_into_ring()) {
            if (eof_.load(std::memory_order_acquire)) return;
        }
    }
}

void Player::Impl::decode_loop()
{
    while (running_.load(std::memory_order_acquire)) {
        if (seek_pending_.load(std::memory_order_acquire)) {
            const int64_t target = seek_target_.load(std::memory_order_relaxed);

            // Drop everything already queued: those frames belong to the old
            // position and playing them would be audible nonsense.
            while (ring_.available() > 0) {
                const uint64_t took =
                    ring_.read(scratch_.data(), ring_.available());
                if (took == 0) break;
            }
            // Same for frames that never made it into the ring: they belong to
            // the old position too, so they are discarded rather than replayed
            // after the jump.
            carry_frames_.store(0, std::memory_order_release);
            carry_offset_ = 0;

            FrameCount landed = 0;
            decoder_->seek(static_cast<FrameCount>(target), landed);

            playhead_.store(target, std::memory_order_relaxed);
            eof_.store(false, std::memory_order_release);

            // Refill before re-opening the gate so the first callback after a
            // seek does not fire an underrun.
            fill_at_least(static_cast<uint64_t>(output_->buffer_frames()) * 2);
            silent_.store(false, std::memory_order_release);
            seek_pending_.store(false, std::memory_order_release);
            continue;
        }

        if (eof_.load(std::memory_order_acquire)) {
            // The decoder may still be holding frames it could not hand over
            // when the ring was full; keep pushing them until they land, then
            // idle.  Reporting end-of-file while the carry is non-empty would
            // cut off the last fraction of a second.
            if (carry_empty() || !flush_carry()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            continue;
        }

        // read_once_into_ring() first drains whatever is held over from the
        // previous read, then takes exactly one decoder buffer.  Doing the
        // decoder read here as well (as this loop used to) is how the tail of a
        // partially written buffer got dropped on the floor.
        if (!read_once_into_ring()) {
            if (!eof_.load(std::memory_order_acquire)) {
                // The ring is full: wait for the device to consume a block.
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
    }
}

void Player::Impl::render(uint8_t* dst, int frame_count)
{
    if (frame_count <= 0) return;

    const float target = volume_target_.load(std::memory_order_relaxed);
    // Silence is cheaper than a gain of zero: memset beats multiplying zeros,
    // and the playhead must not advance either way.
    if (silent_.load(std::memory_order_acquire) || target <= 0.0f) {
        std::memset(dst, 0,
                    static_cast<size_t>(frame_count) *
                        static_cast<size_t>(format_.bytes_per_frame()));
        // Keep the ramp anchored at the target so that raising the volume off
        // zero fades in from silence instead of jumping to unity.
        volume_current_ = target;
        return;
    }

    const uint64_t got =
        ring_.read(dst, static_cast<uint64_t>(frame_count));
    if (got < static_cast<uint64_t>(frame_count)) {
        const uint64_t missing = static_cast<uint64_t>(frame_count) - got;
        std::memset(dst + static_cast<size_t>(got *
                                             static_cast<uint64_t>(format_.bytes_per_frame())),
                    0,
                    static_cast<size_t>(missing *
                                        static_cast<uint64_t>(format_.bytes_per_frame())));
    }
    if (got > 0) {
        // Ramp across the frames that actually carry audio, not across the
        // whole block: the tail of a short block is silence we just wrote, and
        // ramping over it would make the fade longer than one block.
        if (volume_current_ != target) {
            apply_gain_ramp(dst, static_cast<FrameCount>(got), format_,
                            volume_current_, target);
        } else if (volume_current_ != 1.0f) {
            apply_gain(dst, static_cast<FrameCount>(got), format_, volume_current_);
        }
        volume_current_ = target;
    }
    playhead_.fetch_add(static_cast<int64_t>(got), std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------

Player::Player() : impl_(std::make_unique<Impl>()) {}
Player::~Player() = default;

Status Player::open(const std::string& path) { return impl_->open(path); }
Status Player::open_fd(int fd, const std::string& display_name)
{
    return impl_->open_fd(fd, display_name);
}
void Player::close() { impl_->close(); }
bool Player::is_open() const noexcept { return impl_->is_open(); }
bool Player::is_playing() const noexcept { return impl_->is_playing(); }
Status Player::play() { return impl_->play(); }
void Player::pause() { impl_->pause(); }
Status Player::seek(double seconds) { return impl_->seek(seconds); }
double Player::position_seconds() const noexcept { return impl_->position_seconds(); }
double Player::duration_seconds() const noexcept { return impl_->duration_seconds(); }
AudioFormat Player::output_format() const { return impl_->output_format(); }
float Player::volume() const noexcept { return impl_->volume(); }
void Player::set_volume(float volume) noexcept { impl_->set_volume(volume); }
std::string Player::path() const { return impl_->path(); }
OutputStats Player::stats() const noexcept { return impl_->stats(); }
unsigned Player::device_recoveries() const noexcept
{
    return impl_->device_recoveries();
}
bool Player::can_detect_device_changes() const noexcept
{
    return impl_->can_detect_device_changes();
}
void Player::poll() { impl_->poll(); }

}  // namespace mp3
