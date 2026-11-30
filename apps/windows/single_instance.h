// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// One instance per user session.
//
// Two copies of the player would fight over the same SQLite file and the same
// WASAPI endpoint, and the second one would silently start with an empty queue
// while the first one is playing.  Neither is a useful state, so the second
// launch hands its foreground rights to the running copy, asks it to come
// forward, and exits.

#ifndef MP3_APP_SINGLE_INSTANCE_H_
#define MP3_APP_SINGLE_INSTANCE_H_

namespace mp3 {

/// Claims the single-instance slot for the current user session.
///
/// Returns true when this process may run.  When another instance already holds
/// the slot, that instance is asked to restore and raise its window, and false
/// comes back -- the caller must then exit without creating an application
/// object.
///
/// Call this before QGuiApplication: there is no point loading Qt for a process
/// that is about to quit.
bool claim_single_instance();

/// Tells the guard which window to raise when another launch asks for it.
///
/// `native_handle` is the platform window handle (HWND on Windows).  Called
/// once the main window exists; the guard has no idea what a QWindow is.
void register_main_window(void* native_handle);

}  // namespace mp3

#endif  // MP3_APP_SINGLE_INSTANCE_H_
