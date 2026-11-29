// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Metadata reader -- TagLib backend.
//
// All the TagLib types stay in this file.  <mp3/metadata.h> must stay usable by
// code that links against a build without TagLib, so nothing here may appear in
// it.

#ifndef MP3_BACKEND_TAGLIB_TAGLIB_METADATA_H_
#define MP3_BACKEND_TAGLIB_TAGLIB_METADATA_H_

#include "mp3/metadata.h"

namespace mp3::detail {

/// Read tags and audio properties through TagLib.
Status taglib_read_metadata(const std::string& path, TrackMetadata& out);

/// Read the first embedded picture through TagLib.
Status taglib_read_cover(const std::string& path, CoverArt& out);

}  // namespace mp3::detail

#endif  // MP3_BACKEND_TAGLIB_TAGLIB_METADATA_H_
