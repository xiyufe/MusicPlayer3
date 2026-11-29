// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- file metadata (tags, audio properties, cover art).
//
// This reads what is stored *in the file*.  It does not talk to the media
// library, does not normalise names and does not decide whether two files are
// the same recording -- all three are the scanner's job (docs/DATA_MODEL.md).
// Keeping the reader dumb is what lets it stay a five-hundred-line file.
//
// Cost, measured on the two real files in test_music/ (Release build, 20 runs
// averaged): opening a tag and reading every property costs 0.06-0.07 ms for
// both a 9 MB MP3 and a 22.7 MB FLAC.  TagLib seeks instead of scanning, so
// file size does not matter.  That is fast enough to call from the UI thread
// while a list is scrolling, which is the whole reason this is a plain
// function and not a job queue.

#ifndef MP3_METADATA_H_
#define MP3_METADATA_H_

#include <cstdint>
#include <string>
#include <vector>

#include "mp3/core.h"

namespace mp3 {

/// Audio properties as reported by the container.
///
/// `duration_ms` comes from the container, not from decoding, so it can differ
/// from the number of frames the decoder actually produces: an MP3 carries
/// encoder delay and padding that TagLib counts but this player trims.  Use
/// this for display; use the decoder's own frame count for the seek bar.
struct AudioProperties {
    int sample_rate = 0;   ///< Hz, 0 when unknown
    int channels = 0;      ///< 0 when unknown
    int bitrate = 0;       ///< average bits per second, 0 when unknown
    int64_t duration_ms = 0;  ///< 0 when unknown
};

/// Tags as written in the file, verbatim.
///
/// Every field is the raw string found on disk (converted to UTF-8), empty when
/// absent.  No case folding, no "The" stripping, no whitespace collapsing --
/// those happen in the scanner and must never happen here, because the file's
/// own strings are also what we show the user and write back when editing.
///
/// Cover art is deliberately **not** a member.  Covers are 18-42 KB each on the
/// two files measured; keeping them in a per-track struct would add hundreds of
/// megabytes to a ten-thousand-file library view for data almost none of the
/// rows display.  Call read_cover() for the one track that is on screen.
struct TrackMetadata {
    std::string title;
    std::string artist;        ///< as stored, may be "A/B" or "A feat. B"
    std::string album;
    std::string album_artist;  ///< empty on most files; matters for compilations
    std::string genre;
    std::string comment;
    std::string date;          ///< raw date string: "1998", "2021-03-04"

    int year = 0;              ///< parsed from `date`, 0 when absent
    int track = 0;             ///< track number, 0 when absent
    int disc = 0;              ///< disc number, 0 when absent

    AudioProperties audio;

    /// True when at least one identifying field is present.  A file with no
    /// usable tags still "reads successfully" -- the caller shows the filename.
    [[nodiscard]] bool has_tags() const noexcept
    {
        return !title.empty() || !artist.empty() || !album.empty();
    }
};

/// One picture embedded in the file.
struct CoverArt {
    std::string mime_type;    ///< e.g. "image/jpeg"; may be empty or wrong
    std::string description;  ///< e.g. "artwork"; often empty
    std::vector<uint8_t> data;
    bool front = false;  ///< declared as the front cover

    [[nodiscard]] bool empty() const noexcept { return data.empty(); }
};

/// Read tags and audio properties.
///
/// Returns `Ok` with an all-empty `out` when the file opens but carries no
/// tags; that is a normal, common case (a bare WAV), not an error.  Returns a
/// failure when the file cannot be opened or is not a recognised format.
Status read_metadata(const std::string& path, TrackMetadata& out);

/// Read the first embedded picture, preferring one declared as the front cover.
///
/// Returns `Ok` with `out.empty()` when the file has no picture.  Reads the
/// whole picture into memory; callers that need a thumbnail should scale it
/// once and cache the result (T-B08), not re-read the file per frame.
Status read_cover(const std::string& path, CoverArt& out);

/// True when a metadata backend is compiled in.
[[nodiscard]] bool metadata_supported() noexcept;

}  // namespace mp3

#endif  // MP3_METADATA_H_
