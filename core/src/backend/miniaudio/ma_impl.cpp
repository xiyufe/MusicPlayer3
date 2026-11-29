// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- the one translation unit that compiles miniaudio's
// implementation.
//
// miniaudio is a single header library: including it normally gives you the
// declarations, and defining MINIAUDIO_IMPLEMENTATION in exactly one .cpp
// gives you the code.  Keeping that in its own file means every other TU can
// include ma_config.h cheaply and the (large) implementation is compiled once.
//
// MA_NO_* flags must match ma_config.h exactly, otherwise the struct layouts
// seen by different TUs disagree.  That is why the defines live in one header
// both files include rather than being repeated here.

#include "ma_defines.h"

#define MINIAUDIO_IMPLEMENTATION

// The implementation pulls in the platform headers itself; nothing to add.

#include "miniaudio.h"
