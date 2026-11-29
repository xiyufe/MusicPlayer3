// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Metadata entry points.
//
// The real implementation lives in src/backend/taglib/ and is compiled in only
// when CMake found TagLib.  Without it these three functions still exist and
// report NotSupported, so callers never need their own #ifdef -- the same
// pattern as create_decoder() and create_audio_output().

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
    (void)path;
    out = CoverArt{};
    return make_error(ErrorCode::NotSupported,
                      "no metadata backend is compiled in "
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
