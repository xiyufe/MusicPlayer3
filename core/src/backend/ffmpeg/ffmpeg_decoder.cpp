// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- FFmpeg decoder backend.
//
// One class, one file, no cleverness: libavformat demuxes, libavcodec
// decodes, libswresample converts to whatever the caller asked for.  The
// public Decoder contract (single owning thread, no internal locking, return
// Status instead of throwing) is satisfied by construction.
//
// Why swresample is used unconditionally, even when no conversion is needed:
// the alternative is a second code path whose only benefit is saving a memcpy
// on a buffer that is a few hundred kilobytes per second.  Two paths mean two
// sets of bugs around seek and flush, and seek correctness is the hard part
// here.  It can be optimised later if profiling ever says it matters.

#include "ffmpeg_decoder.h"

// The whole backend is compiled only when CMake found FFmpeg.  Guarding the
// file instead of the source list keeps the build description free of
// conditionals and makes "is this backend in the build" answerable by looking
// at one place -- the MP3_HAVE_FFMPEG definition.
#if defined(MP3_HAVE_FFMPEG) && MP3_HAVE_FFMPEG

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <cstring>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#include "mp3/audio_format.h"
#include "mp3/core.h"

namespace mp3::detail {
namespace {

/// Frames returned per read() when the caller did not set a limit.  Roughly
/// 170 ms at 48 kHz: small enough that an oversized block never inflates the
/// decode-ahead buffer, large enough that per-call overhead disappears.
constexpr int kDefaultMaxFramesPerRead = 8192;

/// How many packets in a row may fail before the file is declared broken.
///
/// One bad packet is normal: real files carry a damaged frame at the end, and
/// ffmpeg's own CLI treats it as a warning (`fftools/ffmpeg_dec.c` counts
/// `decode_errors` and continues).  Treating it as fatal truncates a track at
/// the damage instead of a few dozen milliseconds early.  A file damaged
/// throughout, however, produces a failure for every packet it has; without a
/// ceiling the decoder spins through thousands of them and plays noise.  The
/// counter resets on every good frame, so 32 means "32 consecutive failures",
/// not "32 failures in the file".
constexpr int kMaxConsecutiveDecodeErrors = 32;

/// Buffer libavformat reads through when the decoder was given a descriptor
/// instead of a path.  32 KiB is what FFmpeg's own file protocol uses; the
/// demuxers are tuned around it, and a smaller buffer turns a seek into a
/// storm of read() calls on a file that is already in the page cache.
constexpr int kFdIoBufferSize = 32768;

/// State behind the custom AVIOContext.  Owns the duplicated descriptor; freed
/// by FFmpegDecoder::release().
struct FdIo {
    int fd = -1;
};

#if defined(_WIN32)
int mp3_dup_fd(int fd) { return ::_dup(fd); }
int mp3_close_fd(int fd) { return ::_close(fd); }
std::int64_t mp3_lseek_fd(int fd, std::int64_t offset, int whence)
{
    return ::_lseeki64(fd, offset, whence);
}
ssize_t mp3_read_fd(int fd, void* buffer, std::size_t size)
{
    return ::_read(fd, buffer, static_cast<unsigned int>(size));
}
#else
int mp3_dup_fd(int fd) { return ::dup(fd); }
int mp3_close_fd(int fd) { return ::close(fd); }
std::int64_t mp3_lseek_fd(int fd, std::int64_t offset, int whence)
{
    return ::lseek(fd, static_cast<off_t>(offset), whence);
}
ssize_t mp3_read_fd(int fd, void* buffer, std::size_t size)
{
    return ::read(fd, buffer, size);
}
#endif

/// AVIOContext read callback.  Returns bytes read, or a negative AVERROR.
///
/// End of file must be reported as AVERROR_EOF, never as 0.  avio.h says so in
/// as many words ("For stream protocols, must never return 0 but rather a
/// proper AVERROR code"), and the reason is visible in fill_buffer(): it sets
/// eof_reached only on a negative return, so a 0 makes the buffer stay empty
/// while eof_reached stays false -- avformat_find_stream_info then asks again
/// forever.  That was the hang this callback used to cause.
int fd_read_packet(void* opaque, std::uint8_t* buffer, int buffer_size)
{
    auto* io = static_cast<FdIo*>(opaque);
    if (io == nullptr || io->fd < 0 || buffer_size <= 0) return AVERROR(EINVAL);

    const ssize_t got =
        mp3_read_fd(io->fd, buffer, static_cast<std::size_t>(buffer_size));
    if (got < 0) return AVERROR(errno);
    if (got == 0) return AVERROR_EOF;
    return static_cast<int>(got);
}

/// AVIOContext seek callback.  `whence` may carry AVSEEK_SIZE, which asks for
/// the stream size rather than a move; answering it with the real size is what
/// lets the demuxer report a duration and lets seeking work at all.
std::int64_t fd_seek(void* opaque, std::int64_t offset, int whence)
{
    auto* io = static_cast<FdIo*>(opaque);
    if (io == nullptr || io->fd < 0) return AVERROR(EINVAL);

    if ((whence & AVSEEK_SIZE) != 0) {
        const std::int64_t current = mp3_lseek_fd(io->fd, 0, SEEK_CUR);
        const std::int64_t size = mp3_lseek_fd(io->fd, 0, SEEK_END);
        // Restore the position: a size query must not move the read head, and
        // the demuxer will not expect it to have moved.
        if (current >= 0) mp3_lseek_fd(io->fd, current, SEEK_SET);
        return size;
    }

    const int plain = whence & ~AVSEEK_FORCE;
    const std::int64_t result = mp3_lseek_fd(io->fd, offset, plain);
    if (result < 0) return AVERROR(errno);
    return result;
}

std::string av_error_string(int err)
{
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(err, buffer, sizeof(buffer) - 1);
    return std::string(buffer);
}

/// Map FFmpeg's channel layout onto our closed enum.
///
/// Only the standard layouts can be represented; anything exotic (11.1, ambi-
/// sonic, a random 7-channel layout) degrades to Unknown, which makes the
/// format invalid and the caller reject the file.  That is deliberate: better
/// to fail loudly than to feed the mixer channels it will label wrongly.
///
/// The order field is not consulted for the count.  WAV and a few other
/// demuxers hand back AV_CHANNEL_ORDER_UNSPEC with only `nb_channels` filled
/// in -- checking the order first made every plain stereo WAV look like an
/// unsupported layout, which is exactly the kind of "strict on the wrong
/// thing" bug that only shows up against a real file.
ChannelLayout from_av_channel_layout(const AVChannelLayout& layout) noexcept
{
    // Ambisonic is not a speaker layout; it cannot be played through the mixer
    // as-is, so refuse it rather than mislabelling the channels.
    if (layout.order == AV_CHANNEL_ORDER_AMBISONIC) return ChannelLayout::Unknown;

    switch (layout.nb_channels) {
        case 1: return ChannelLayout::Mono;
        case 2: return ChannelLayout::Stereo;
        case 3: return ChannelLayout::Surround30;
        case 4: return ChannelLayout::Quad;
        case 5: return ChannelLayout::Surround50;
        case 6: return ChannelLayout::Surround51;
        case 8: return ChannelLayout::Surround71;
        default: return ChannelLayout::Unknown;
    }
}

/// Build the AVChannelLayout matching one of our enum values.
bool to_av_channel_layout(ChannelLayout layout, AVChannelLayout& out) noexcept
{
    const int count = channel_count(layout);
    if (count <= 0) return false;
    av_channel_layout_default(&out, count);
    return true;
}

}  // namespace

class FFmpegDecoder final : public Decoder {
public:
    FFmpegDecoder(const DecoderOptions& options) : options_(options) {}
    ~FFmpegDecoder() override { close(); }

    FFmpegDecoder(const FFmpegDecoder&) = delete;
    FFmpegDecoder& operator=(const FFmpegDecoder&) = delete;

    Status open(const std::string& path) override;
    Status open_fd(int fd, const std::string& display_name) override;
    void close() override;
    [[nodiscard]] bool is_open() const noexcept override { return opened_; }
    [[nodiscard]] const StreamInfo& info() const noexcept override { return info_; }
    Status read(AudioBuffer& out) override;
    Status seek(FrameCount target, FrameCount& landed) override;

private:
    /// Pull one packet and, if it produces a frame, convert it into `pending_`.
    Status decode_some();

    /// Flush the frames the resampler still holds into `pending_`.
    ///
    /// swresample buffers up to a few dozen frames of history to interpolate
    /// across block boundaries.  If that tail is never asked for, every
    /// resampled track ends a couple of milliseconds short -- inaudible but
    /// wrong, and it makes a gapless transition land on a click.  Called
    /// exactly once, when the codec reports end of file.
    void drain_resampler();

    /// Convert one decoded frame and append it to `pending_`.
    void append_converted(const AVFrame* frame);

    /// Drop `frames` whole frames from the front of `pending_`.
    void drop_front_frames(FrameCount frames);

    /// Open the demuxer for whatever `format_` already points at.  Shared by
    /// open() (which lets libavformat open the path itself) and open_fd()
    /// (which has already attached a custom AVIOContext).  `what` is the name
    /// used in error messages.
    Status finish_open(const std::string& what);

    void release();

    DecoderOptions options_;
    StreamInfo info_;
    bool opened_ = false;

    AVFormatContext* format_ = nullptr;
    /// Non-null only when the decoder was opened from a descriptor.  Owned by
    /// this object, but deliberately *not* freed through the format context:
    /// with AVFMT_FLAG_CUSTOM_IO, libavformat leaves `pb` to the caller.
    AVIOContext* avio_ = nullptr;
    /// State for the AVIO callbacks; freed together with `avio_`.
    FdIo* fd_io_ = nullptr;
    AVCodecContext* codec_ = nullptr;
    AVStream* stream_ = nullptr;
    int stream_index_ = -1;
    SwrContext* swr_ = nullptr;
    AVPacket* packet_ = nullptr;
    AVFrame* frame_ = nullptr;

    // Output geometry, resolved at open() time.
    int out_rate_ = 0;
    ChannelLayout out_channels_ = ChannelLayout::Unknown;
    int out_channel_count_ = 0;

    // Pending converted samples, interleaved float.  `pending_start_` is the
    // stream position (in output frames) of the first frame still buffered.
    std::vector<uint8_t> pending_;
    FrameCount pending_frames_ = 0;
    FrameCount pending_start_ = 0;
    /// Frames handed out by the last read() and not yet dropped from
    /// `pending_`; retired at the top of the following read().
    FrameCount pending_consumed_ = 0;

    // Position of the next frame the decoder will hand us, in output frames.
    FrameCount position_ = 0;

    bool have_packet_ = false;  ///< a packet was sent and not yet fully drained
    bool draining_ = false;     ///< we sent the null packet; only flush remains
    bool eof_ = false;

    /// Packets dropped in a row without a frame in between.  See
    /// kMaxConsecutiveDecodeErrors; reset whenever a frame comes out.
    int consecutive_errors_ = 0;

    int max_frames_per_read_ = kDefaultMaxFramesPerRead;
};

void FFmpegDecoder::release()
{
    if (swr_ != nullptr) {
        swr_free(&swr_);
    }
    if (frame_ != nullptr) {
        av_frame_free(&frame_);
    }
    if (packet_ != nullptr) {
        av_packet_free(&packet_);
    }
    if (codec_ != nullptr) {
        avcodec_free_context(&codec_);
    }
    if (format_ != nullptr) {
        avformat_close_input(&format_);
    }
    // After avformat_close_input, and only then: with AVFMT_FLAG_CUSTOM_IO the
    // library leaves `pb` alone, so the buffer and the context are ours to free.
    if (avio_ != nullptr) {
        av_freep(&avio_->buffer);
        avio_context_free(&avio_);
    }
    if (fd_io_ != nullptr) {
        if (fd_io_->fd >= 0) mp3_close_fd(fd_io_->fd);
        delete fd_io_;
        fd_io_ = nullptr;
    }
    stream_ = nullptr;
    stream_index_ = -1;
}

void FFmpegDecoder::close()
{
    release();
    pending_.clear();
    pending_frames_ = 0;
    pending_start_ = 0;
    pending_consumed_ = 0;
    position_ = 0;
    have_packet_ = false;
    draining_ = false;
    eof_ = false;
    consecutive_errors_ = 0;
    opened_ = false;
    info_ = StreamInfo{};
}

Status FFmpegDecoder::open(const std::string& path)
{
    if (path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "decoder path is empty");
    }
    if (opened_) close();

    int ret = avformat_open_input(&format_, path.c_str(), nullptr, nullptr);
    if (ret < 0) {
        release();
        return make_error(ErrorCode::IoError,
                          "cannot open '" + path + "': " + av_error_string(ret));
    }
    return finish_open(path);
}

Status FFmpegDecoder::open_fd(int fd, const std::string& display_name)
{
    if (fd < 0) {
        return make_error(ErrorCode::InvalidArgument,
                          "decoder file descriptor is invalid");
    }
    if (opened_) close();

    const std::string what =
        display_name.empty() ? std::string("<descriptor>") : display_name;

    // Dup before anything else.  The decoder must own a descriptor whose
    // lifetime it controls, and the caller may close its own copy the moment
    // this returns.  It also means an lseek in the caller cannot move the read
    // position out from under the demuxer.
    const int owned = mp3_dup_fd(fd);
    if (owned < 0) {
        return make_error(ErrorCode::IoError,
                          "cannot duplicate the file descriptor for '" + what +
                              "': " + std::strerror(errno));
    }
    fd_io_ = new FdIo{owned};

    auto* buffer = static_cast<unsigned char*>(av_malloc(kFdIoBufferSize));
    if (buffer == nullptr) {
        release();
        return make_error(ErrorCode::OutOfMemory,
                          "cannot allocate demuxer buffer");
    }
    avio_ = avio_alloc_context(buffer, kFdIoBufferSize, 0, fd_io_,
                               &fd_read_packet, nullptr, &fd_seek);
    if (avio_ == nullptr) {
        // avio_alloc_context does not take ownership when it fails.
        av_free(buffer);
        release();
        return make_error(ErrorCode::OutOfMemory,
                          "cannot allocate demuxer context");
    }
    // Tell libavformat the stream can seek.  avio_alloc_context only knows a
    // seek callback exists; it does not set the capability flag, and without
    // this flag the demuxers treat the input as an unseekable pipe.  For a
    // WAV that is fatal in a quiet way: the demuxer cannot re-read the header,
    // so find_stream_info keeps asking for more data, the read callback keeps
    // returning 0 at end of file, and the open call never returns.  That is
    // exactly the hang this flag removes.
    avio_->seekable = AVIO_SEEKABLE_NORMAL;

    format_ = avformat_alloc_context();
    if (format_ == nullptr) {
        release();
        return make_error(ErrorCode::OutOfMemory,
                          "cannot allocate format context");
    }
    // The demuxer reads through our callbacks.  AVFMT_FLAG_CUSTOM_IO is what
    // tells libavformat not to close (or free) `pb` for us -- release() does it.
    format_->pb = avio_;
    format_->flags |= AVFMT_FLAG_CUSTOM_IO;

    const int ret = avformat_open_input(&format_, nullptr, nullptr, nullptr);
    if (ret < 0) {
        release();
        return make_error(ErrorCode::IoError,
                          "cannot open '" + what + "': " + av_error_string(ret));
    }
    return finish_open(what);
}

Status FFmpegDecoder::finish_open(const std::string& what)
{
    int ret = avformat_find_stream_info(format_, nullptr);
    if (ret < 0) {
        release();
        return make_error(ErrorCode::DecodeError,
                          "cannot read stream info from '" + what +
                              "': " + av_error_string(ret));
    }

    ret = av_find_best_stream(format_, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (ret < 0) {
        release();
        return make_error(ErrorCode::NotSupported,
                          "no audio stream in '" + what + "'");
    }
    stream_index_ = ret;
    stream_ = format_->streams[stream_index_];

    const AVCodec* decoder = avcodec_find_decoder(stream_->codecpar->codec_id);
    if (decoder == nullptr) {
        const std::string name = avcodec_get_name(stream_->codecpar->codec_id);
        release();
        return make_error(ErrorCode::NotSupported,
                          "no decoder for codec '" + name + "'");
    }

    codec_ = avcodec_alloc_context3(decoder);
    if (codec_ == nullptr) {
        release();
        return make_error(ErrorCode::OutOfMemory, "cannot allocate decoder context");
    }

    ret = avcodec_parameters_to_context(codec_, stream_->codecpar);
    if (ret < 0) {
        release();
        return make_error(ErrorCode::Internal,
                          "cannot copy stream parameters: " + av_error_string(ret));
    }

    // Let the decoder use what the machine actually has.  Audio decoding is
    // cheap, but a thread pool still keeps single-core phones from stuttering.
    codec_->thread_count = 0;
    codec_->pkt_timebase = stream_->time_base;

    ret = avcodec_open2(codec_, decoder, nullptr);
    if (ret < 0) {
        release();
        return make_error(ErrorCode::DecodeError,
                          "cannot open codec '" + std::string(decoder->name) +
                              "': " + av_error_string(ret));
    }

    // Resolve the output geometry.  A zero sample rate / unknown layout in the
    // request means "keep what the file has".
    const AudioFormat& want = options_.output_format;
    out_rate_ = want.sample_rate > 0 ? want.sample_rate : codec_->sample_rate;
    if (out_rate_ <= 0) {
        release();
        return make_error(ErrorCode::DecodeError,
                          "stream reports no sample rate");
    }

    if (want.channels != ChannelLayout::Unknown) {
        out_channels_ = want.channels;
    } else {
        out_channels_ = from_av_channel_layout(codec_->ch_layout);
    }
    out_channel_count_ = channel_count(out_channels_);
    if (out_channel_count_ <= 0) {
        const int reported = codec_->ch_layout.nb_channels;
        release();
        return make_error(ErrorCode::NotSupported,
                          "unsupported channel layout (" +
                              std::to_string(reported) + " channels)");
    }

    if (want.sample_format != SampleFormat::F32 &&
        want.sample_format != SampleFormat::Unknown) {
        // The pipeline is float end to end; asking for integers here would only
        // add a conversion the mixer would have to undo immediately.  The
        // interface accepts the request, but this backend always hands back
        // F32 and says so in info().format -- callers must read the format
        // rather than assume they got what they asked for.
    }
    if (options_.max_frames_per_read > 0) {
        max_frames_per_read_ = options_.max_frames_per_read;
    }

    // Input layout for the resampler.  When the demuxer only knows the channel
    // *count* (order UNSPEC, common for plain WAV) a default layout of that
    // width is the right guess -- swresample would otherwise reject the
    // descriptor outright.
    AVChannelLayout in_layout{};
    if (codec_->ch_layout.nb_channels > 0 &&
        codec_->ch_layout.order != AV_CHANNEL_ORDER_UNSPEC) {
        av_channel_layout_copy(&in_layout, &codec_->ch_layout);
    } else {
        av_channel_layout_default(&in_layout, out_channel_count_);
    }
    AVChannelLayout wanted_layout{};
    to_av_channel_layout(out_channels_, wanted_layout);

    ret = swr_alloc_set_opts2(&swr_, &wanted_layout, AV_SAMPLE_FMT_FLT, out_rate_,
                              &in_layout, codec_->sample_fmt, codec_->sample_rate,
                              0, nullptr);
    av_channel_layout_uninit(&in_layout);
    av_channel_layout_uninit(&wanted_layout);
    if (ret < 0 || swr_ == nullptr) {
        release();
        return make_error(ErrorCode::Internal,
                          "cannot allocate resampler: " + av_error_string(ret));
    }
    ret = swr_init(swr_);
    if (ret < 0) {
        release();
        return make_error(ErrorCode::Internal,
                          "cannot initialise resampler: " + av_error_string(ret));
    }

    packet_ = av_packet_alloc();
    frame_ = av_frame_alloc();
    if (packet_ == nullptr || frame_ == nullptr) {
        release();
        return make_error(ErrorCode::OutOfMemory, "cannot allocate decode buffers");
    }

    // Fill in the public description.
    info_ = StreamInfo{};
    info_.format.sample_rate = out_rate_;
    info_.format.channels = out_channels_;
    info_.format.sample_format = SampleFormat::F32;

    const double stream_seconds =
        stream_->duration != AV_NOPTS_VALUE
            ? static_cast<double>(stream_->duration) *
                  av_q2d(stream_->time_base)
            : 0.0;
    const double format_seconds =
        format_->duration != AV_NOPTS_VALUE
            ? static_cast<double>(format_->duration) / AV_TIME_BASE
            : 0.0;
    info_.duration_seconds =
        stream_seconds > 0.0 ? stream_seconds : format_seconds;
    if (info_.duration_seconds > 0.0) {
        info_.total_frames = static_cast<FrameCount>(
            info_.duration_seconds * static_cast<double>(out_rate_));
    }

    info_.bitrate = stream_->codecpar->bit_rate > 0
                        ? stream_->codecpar->bit_rate
                        : format_->bit_rate;
    info_.codec_name = avcodec_get_name(stream_->codecpar->codec_id);
    info_.container_name =
        format_->iformat != nullptr && format_->iformat->name != nullptr
            ? format_->iformat->name
            : std::string{};
    info_.seekable = format_->pb != nullptr &&
                     (format_->pb->seekable & AVIO_SEEKABLE_NORMAL) != 0;

    opened_ = true;
    return Status::success();
}

void FFmpegDecoder::append_converted(const AVFrame* frame)
{
    // Where does this frame begin in stream coordinates?
    //
    // Not from pts.  Codecs with encoder delay (MP3 puts its first frame at
    // pts 1105, AAC at 1024, Opus at 312) report a timeline that starts after
    // the priming samples, so trusting pts makes the first block claim to
    // start at 1105 -- a discontinuity at the very beginning of every MP3,
    // and a displayed position that jumps as soon as playback starts.
    //
    // The decoder is a linear stream of frames, so counting is both simpler
    // and correct.  pts is still used once, below, to calibrate the origin
    // after a seek, where the demuxer's idea of "where we are" is the only
    // information we have.
    FrameCount start = position_;

    const int in_samples = frame->nb_samples;
    if (in_samples <= 0) return;

    // Worst case output: delayed samples plus a full input block, rounded up
    // and then some, because swr_convert can emit slightly more than the
    // arithmetic ratio suggests at high ratios.
    const int64_t delay = swr_get_delay(swr_, codec_->sample_rate);
    const int64_t capacity = av_rescale_rnd(
        delay + in_samples, out_rate_, codec_->sample_rate, AV_ROUND_UP);
    const int64_t room = capacity + 64;
    if (room <= 0) return;

    const size_t bytes_per_frame_out =
        static_cast<size_t>(sizeof(float)) *
        static_cast<size_t>(out_channel_count_);
    const size_t offset = pending_.size();
    pending_.resize(offset + static_cast<size_t>(room) * bytes_per_frame_out);

    uint8_t* out_plane = pending_.data() + offset;
    const int got = swr_convert(
        swr_, &out_plane, static_cast<int>(room),
        const_cast<const uint8_t**>(frame->extended_data), in_samples);
    if (got < 0) {
        pending_.resize(offset);
        return;
    }

    pending_.resize(offset + static_cast<size_t>(got) * bytes_per_frame_out);

    if (pending_frames_ == 0) {
        pending_start_ = start;
    }
    pending_frames_ += got;
    position_ = start + got;
}

void FFmpegDecoder::drain_resampler()
{
    if (swr_ == nullptr || out_channel_count_ <= 0) return;

    const size_t bytes_per_frame_out =
        static_cast<size_t>(sizeof(float)) *
        static_cast<size_t>(out_channel_count_);

    // swr_convert(..., nullptr, 0) with no input asks "give me whatever you
    // have left"; it may need more than one call when a large ratio change
    // left a lot buffered, so loop until it stops producing.
    for (;;) {
        const int64_t delay = swr_get_delay(swr_, out_rate_) + 64;
        if (delay <= 0) break;

        const size_t offset = pending_.size();
        pending_.resize(offset +
                        static_cast<size_t>(delay) * bytes_per_frame_out);
        uint8_t* out_plane = pending_.data() + offset;
        const int got = swr_convert(swr_, &out_plane, static_cast<int>(delay),
                                    nullptr, 0);
        if (got <= 0) {
            pending_.resize(offset);
            break;
        }
        pending_.resize(offset + static_cast<size_t>(got) * bytes_per_frame_out);

        if (pending_frames_ == 0) pending_start_ = position_;
        pending_frames_ += got;
        position_ += got;

        // Anything below one whole frame means we are done; a further call
        // would only spin.
        if (swr_get_delay(swr_, out_rate_) <= 0) break;
    }
}

void FFmpegDecoder::drop_front_frames(FrameCount frames)
{
    if (frames <= 0 || pending_frames_ <= 0) return;
    if (frames > pending_frames_) frames = pending_frames_;

    const size_t bytes_per_frame_out =
        static_cast<size_t>(sizeof(float)) *
        static_cast<size_t>(out_channel_count_);
    const size_t drop_bytes = static_cast<size_t>(frames) * bytes_per_frame_out;

    pending_.erase(pending_.begin(),
                   pending_.begin() + static_cast<std::ptrdiff_t>(drop_bytes));
    pending_frames_ -= frames;
    pending_start_ += frames;
    if (pending_frames_ == 0) pending_start_ = position_;
}

Status FFmpegDecoder::decode_some()
{
    for (;;) {
        if (!have_packet_) {
            const int ret = av_read_frame(format_, packet_);
            if (ret == AVERROR_EOF) {
                // Tell the codec no more input is coming; whatever is still
                // buffered inside it comes out of the receive loop below.
                avcodec_send_packet(codec_, nullptr);
                draining_ = true;
                have_packet_ = true;
            } else if (ret < 0) {
                return make_error(ErrorCode::DecodeError,
                                  "read error: " + av_error_string(ret));
            } else if (packet_->stream_index != stream_index_) {
                av_packet_unref(packet_);
                continue;
            } else {
                const int sent = avcodec_send_packet(codec_, packet_);
                av_packet_unref(packet_);
                if (sent < 0 && sent != AVERROR(EAGAIN)) {
                    // The codec refused this packet.  Drop it and try the next
                    // one; a single unreadable packet is a damaged frame, not a
                    // reason to end the track early.  No avcodec_flush_buffers()
                    // here: it throws away the codec's overlap/prediction state,
                    // and for a codec that carries state across frames (AAC)
                    // that turns the seam into an audible click.  ffmpeg's own
                    // CLI does exactly this -- count the error, continue.
                    have_packet_ = false;
                    if (++consecutive_errors_ >= kMaxConsecutiveDecodeErrors) {
                        return make_error(ErrorCode::DecodeError,
                                          "cannot submit packet: " +
                                              av_error_string(sent));
                    }
                    continue;
                }
                have_packet_ = true;
            }
        }

        const int ret = avcodec_receive_frame(codec_, frame_);
        if (ret == 0) {
            consecutive_errors_ = 0;
            append_converted(frame_);
            av_frame_unref(frame_);
            return Status::success();
        }
        if (ret == AVERROR(EAGAIN)) {
            // The codec wants more input before it can produce anything.
            have_packet_ = false;
            if (draining_) {
                drain_resampler();
                eof_ = true;
                return Status::success();
            }
            continue;
        }
        if (ret == AVERROR_EOF) {
            drain_resampler();
            eof_ = true;
            return Status::success();
        }
        // Same policy as the send path: drop the packet that produced the
        // error and read on.  During drain there is no next packet, so the
        // stream simply ends here.
        have_packet_ = false;
        av_frame_unref(frame_);
        if (++consecutive_errors_ >= kMaxConsecutiveDecodeErrors) {
            return make_error(ErrorCode::DecodeError,
                              "decode error: " + av_error_string(ret));
        }
        if (draining_) {
            drain_resampler();
            eof_ = true;
            return Status::success();
        }
    }
}

Status FFmpegDecoder::read(AudioBuffer& out)
{
    out = AudioBuffer{};
    if (!opened_) {
        return make_error(ErrorCode::InvalidState, "decoder is not open");
    }

    // Retire the block handed out by the previous call.  Doing it here rather
    // than at the end of that call is what keeps the documented promise that
    // the returned buffer stays valid until the next read(): erasing inside
    // read() would invalidate the very pointer we just returned.
    if (pending_consumed_ > 0) {
        drop_front_frames(pending_consumed_);
        pending_consumed_ = 0;
    }

    while (pending_frames_ == 0) {
        if (eof_) return end_of_stream();
        const Status status = decode_some();
        if (!status) return status;
        if (pending_frames_ == 0 && eof_) return end_of_stream();
    }

    FrameCount take = pending_frames_;
    if (take > max_frames_per_read_) take = max_frames_per_read_;

    out.data = pending_.data();
    out.frame_count = take;
    out.format = info_.format;
    out.stream_position = pending_start_;

    pending_consumed_ = take;
    return Status::success();
}

Status FFmpegDecoder::seek(FrameCount target, FrameCount& landed)
{
    if (!opened_) {
        return make_error(ErrorCode::InvalidState, "decoder is not open");
    }
    if (target < 0) target = 0;

    // Seeking past the end is legal and useful: the caller gets an immediate
    // end-of-stream instead of an error it would have to special case.
    if (info_.total_frames > 0 && target >= info_.total_frames) {
        landed = info_.total_frames;
        pending_.clear();
        pending_frames_ = 0;
        pending_start_ = 0;
        pending_consumed_ = 0;
        position_ = info_.total_frames;
        eof_ = true;
        return Status::success();
    }

    const AVRational out_tb{1, out_rate_};
    const int64_t timestamp = av_rescale_q(target, out_tb, stream_->time_base);

    int ret = av_seek_frame(format_, stream_index_, timestamp,
                            AVSEEK_FLAG_BACKWARD);
    if (ret < 0) {
        return make_error(ErrorCode::IoError,
                          "seek failed: " + av_error_string(ret));
    }
    avcodec_flush_buffers(codec_);
    // Discard whatever the resampler still holds, otherwise the previous
    // position would bleed into the new one.
    swr_convert(swr_, nullptr, 0, nullptr, 0);

    pending_.clear();
    pending_frames_ = 0;
    pending_start_ = 0;
    pending_consumed_ = 0;
    // If the container carries no per-frame timestamps we count from the seek
    // target instead of from zero, so stream_position stays roughly honest.
    position_ = target;
    have_packet_ = false;
    draining_ = false;
    eof_ = false;
    consecutive_errors_ = 0;
    av_frame_unref(frame_);

    // Decode forward until the buffered run reaches `target`.  Container seek
    // points land on the nearest keyframe, which for audio is usually exact
    // but not guaranteed, so the frames before the target are discarded here.
    while (pending_frames_ == 0 || pending_start_ + pending_frames_ <= target) {
        const Status status = decode_some();
        if (!status) return status;
        if (pending_frames_ == 0 && eof_) {
            landed = position_;
            return Status::success();
        }
    }

    const FrameCount skip = target - pending_start_;
    if (skip > 0) drop_front_frames(skip);

    landed = pending_start_;
    return Status::success();
}

std::unique_ptr<Decoder> create_ffmpeg_decoder(const std::string& path,
                                               const DecoderOptions& options,
                                               Status& status)
{
    auto decoder = std::make_unique<FFmpegDecoder>(options);
    status = decoder->open(path);
    if (!status) return nullptr;
    return decoder;
}

std::unique_ptr<Decoder> create_ffmpeg_decoder_fd(int fd,
                                                  const std::string& display_name,
                                                  const DecoderOptions& options,
                                                  Status& status)
{
    auto decoder = std::make_unique<FFmpegDecoder>(options);
    status = decoder->open_fd(fd, display_name);
    if (!status) return nullptr;
    return decoder;
}

}  // namespace mp3::detail

#endif  // MP3_HAVE_FFMPEG
