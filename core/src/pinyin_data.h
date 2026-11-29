// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- tables behind text_normalize.cpp (private header).
//
// Split out of text_normalize.cpp only because the generated table is 110 KB of
// source: keeping it in its own translation unit means a change to the
// normalisation logic recompiles 40 lines, not 3000.

#ifndef MP3_SRC_PINYIN_DATA_H_
#define MP3_SRC_PINYIN_DATA_H_

#include <cstdint>

namespace mp3::detail {

/// First code point covered by kPinyinIndex (U+4E00).
extern const std::uint32_t kPinyinBase;

/// Number of covered code points (20902, i.e. U+4E00..U+9FA5).
extern const std::uint32_t kPinyinCount;

/// Value in kPinyinIndex meaning "no reading known".
extern const std::uint16_t kNoSyllable;

/// UTF-8 bytes of every distinct syllable, concatenated.
extern const char kSyllablePool[];

/// Syllable i occupies [kSyllableOffsets[i], kSyllableOffsets[i + 1]).
/// There are one more offset than syllables, so the last entry is the pool size.
extern const std::uint16_t kSyllableOffsets[];

/// One syllable index per code point in U+4E00..U+9FA5, or kNoSyllable.
extern const std::uint16_t kPinyinIndex[];

}  // namespace mp3::detail

#endif  // MP3_SRC_PINYIN_DATA_H_
