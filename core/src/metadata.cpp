// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Metadata entry points.
//
// The real implementation lives in src/backend/taglib/ and is compiled in only
// when CMake found the library.  Without it these three functions still exist
// and report NotSupported, so callers never need their own #ifdef -- the same
// pattern as create_decoder() and create_audio_output().
//
// Both front ends link the same parser.  Android used to read tags through
// FFmpeg's AVDictionary, which cost a second set of parsing rules that could
// disagree with TagLib's and could never write tags back.

#include "mp3/metadata.h"

#if defined(MP3_HAVE_TAGLIB) && MP3_HAVE_TAGLIB
#include "backend/taglib/taglib_metadata.h"
#endif

namespace mp3 {

Status read_metadata(const std::string& path, TrackMetadata& out)
{
#if defined(MP3_HAVE_TAGLIB) && MP3_HAVE_TAGLIB
    return detail::taglib_read_metadata(path, out);
#else
    (void)path;
    out = TrackMetadata{};
    return make_error(ErrorCode::NotSupported,
                      "no metadata backend is compiled in "
                      "(build with TagLib to read tags)");
#endif
}

Status read_cover(const std::string& path, CoverArt& out)
{
#if defined(MP3_HAVE_TAGLIB) && MP3_HAVE_TAGLIB
    return detail::taglib_read_cover(path, out);
#else
    // Attached pictures are a video stream in FFmpeg's model, so reading one
    // costs a full packet decode per file, and the caller here wants one image
    // for the row that is playing, not a thumbnail cache.  Left unimplemented
    // rather than half-done: the UI falls back to the note glyph, which is what
    // it already does for files without a cover.
    (void)path;
    out = CoverArt{};
    return make_error(ErrorCode::NotSupported,
                      "no cover backend is compiled in "
                      "(build with TagLib to read cover art)");
#endif
}

bool metadata_supported() noexcept
{
#if defined(MP3_HAVE_TAGLIB) && MP3_HAVE_TAGLIB
    return true;
#else
    return false;
#endif
}

}  // namespace mp3
