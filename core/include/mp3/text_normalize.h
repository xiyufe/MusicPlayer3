// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- name normalisation and the derived sort/group keys.
//
// Everything here is pure text: no database, no files, no decoder.  It exists
// so that the same string always produces the same key on Windows and Android,
// which is the property the whole library design leans on (docs/DATA_MODEL.md
// sections 3 and 4.6).
//
// Three keys, three jobs:
//
//   normalize_name()   matching key for artists/albums/titles.  Folds the
//                      spellings a user considers "the same" (case, accents,
//                      spacing, a leading "The").  Stored in `name_norm` /
//                      `title_norm`.
//   make_work_key()    statistics aggregation key.  Survives a re-encoded copy
//                      of the same song, because it ignores punctuation and all
//                      whitespace.  Stored in `tracks.work_key`.
//   make_pinyin_key()  sort key for Chinese names.  Stored in `pinyin_key`.
//
// The pinyin table is generated data (core/src/pinyin_data.cpp); see
// docs/DATA_MODEL.md 3.2 for why it is a stored column rather than a collation.

#ifndef MP3_TEXT_NORMALIZE_H_
#define MP3_TEXT_NORMALIZE_H_

#include <string>
#include <string_view>

#include "mp3/core.h"

namespace mp3 {

/// Matching key for a name (docs/DATA_MODEL.md 3.1).
///
/// Five steps: NFC, case folding, strip diacritics, collapse whitespace runs to
/// one space and trim, drop a leading "the ".  Used for `artists.name_norm`,
/// `albums.title_norm` and `tracks.title_norm` -- the search query is folded
/// with the same function, so anything that normalises equal also matches.
///
/// Never used for display: `name` keeps the string exactly as tagged.
MP3_API std::string normalize_name(std::string_view text);

/// Statistics aggregation key (docs/DATA_MODEL.md 4.6).
///
/// `work_key = work_part(artist) + '\x1f' + work_part(title)`, where
/// `work_part` is NFKC + case folding with all whitespace and a fixed set of
/// punctuation removed.  The 0x1F unit separator is used instead of a space so
/// that an artist ending in whitespace and a title starting with whitespace
/// cannot produce the same key as a different (artist, title) pair.
///
/// Both arguments must already be the *resolved* values (the artist name from
/// `artists.name`, not the raw tag string): "A feat. B" and "A ft. B" normalise
/// differently, so taking the raw tag would split one song into two works.
MP3_API std::string make_work_key(std::string_view artist, std::string_view title);

/// Sort key for Chinese names (docs/DATA_MODEL.md 3.2).
///
/// One segment per code point, joined with '\x00': a Han character contributes
/// its toneless pinyin ("zhou"), anything else contributes its own folded UTF-8
/// bytes ("b" for 'B').  Per-segment comparison is what makes "李荣浩" (li/rong/
/// hao) sort before "林俊杰" (lin/jun/jie) -- concatenating the syllables first
/// would compare "lin" against "lir" and get it backwards.
///
/// Polyphones use the first reading only, and the 10 covered characters ICU has
/// no reading for fall back to their own bytes (i.e. code point order).
MP3_API std::string make_pinyin_key(std::string_view text);

/// True when `text` contains at least one character the pinyin table covers.
/// Callers use it to skip storing a key that would be identical to code point
/// order anyway (pure ASCII names need no pinyin column).
MP3_API bool has_han_characters(std::string_view text) noexcept;

}  // namespace mp3

#endif  // MP3_TEXT_NORMALIZE_H_
