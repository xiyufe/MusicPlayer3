// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- the MA_NO_* feature switches, and nothing else.
//
// NOTE: this header has NO include guard, on purpose.
//
// How a single-header library works:
//   - ma_output.cpp needs the *declarations*: include this file, then
//     miniaudio.h.
//   - ma_impl.cpp needs the *implementation*, which is emitted only when
//     MINIAUDIO_IMPLEMENTATION is defined before the first inclusion of
//     miniaudio.h in that translation unit.
//
// Both translation units must agree on the MA_NO_* set, because those switches
// change which members the public structs have; a mismatch across TUs is a
// silent ABI break.  Putting the switches in one header that both files include
// first is the standard way to guarantee agreement.  A guard would be harmless
// for that purpose, but leaving it out keeps the header usable when a future
// file needs to include it in a different configuration -- and duplicating
// #defines is caught by the compiler as a redefinition anyway.
//
// What is switched off and why:
//   - decoding / encoding   we decode with FFmpeg, never with miniaudio
//   - generation            we synthesise nothing
//   - node graph / engine   the high level mixer; ours is our own, and this is
//                           the single largest chunk of the library
//   - resource manager      only needed by the engine
//   - wav / mp3 / flac      format readers, useless to us
//
// What stays in: the low level device I/O layer (WASAPI, AAudio, OpenSL) and
// the resampler it needs internally for format conversion.

#ifndef MP3_MINIADUBO_DEFINES_H_
#define MP3_MINIADUBO_DEFINES_H_

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_WAV
#define MA_NO_MP3
#define MA_NO_FLAC

#endif  // MP3_MINIADUBO_DEFINES_H_
