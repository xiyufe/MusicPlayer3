// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.core.content.ContextCompat
import com.musicplayer3.ui.PlaybackScreen
import com.musicplayer3.ui.theme.MusicPlayerTheme

/**
 * The one activity of the app.
 *
 * A single activity hosting Compose is the shape the whole app is designed
 * around: navigation is a Compose concern (docs/ARCHITECTURE.md 9 puts the four
 * destinations in a Material 3 NavigationBar), and a second activity would mean
 * a second copy of the audio engine's lifecycle to keep in sync.
 *
 * [enableEdgeToEdge] is not optional decoration.  From targetSdk 35 on, Android
 * draws the app under the status and navigation bars whether it asks to or not;
 * calling it explicitly is what makes the insets available to Compose so the
 * Scaffold can pad for them instead of letting the first row hide behind the
 * clock.
 */
class MainActivity : ComponentActivity() {

    /**
     * Asks for the notification permission once, on first launch.
     *
     * From Android 13 the media notification is gated on this runtime grant.  It
     * is requested here rather than at playback time on purpose: a permission
     * dialog that appears the moment a user taps play steals the attention from
     * the thing they just asked for.  Saying no costs the notification and
     * nothing else -- the service still runs and the lock screen still shows the
     * controls, because the media session is system state, not a notification.
     */
    private val requestNotifications = registerForActivityResult(
        ActivityResultContracts.RequestPermission(),
    ) { /* Either answer is workable; playback does not depend on the result. */ }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        requestNotificationPermissionIfNeeded()
        setContent {
            MusicPlayerTheme {
                Surface(
                    modifier = Modifier.fillMaxSize(),
                    color = MaterialTheme.colorScheme.background,
                ) {
                    AppRoot()
                }
            }
        }
    }

    private fun requestNotificationPermissionIfNeeded() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) return
        val granted = ContextCompat.checkSelfPermission(
            this,
            Manifest.permission.POST_NOTIFICATIONS,
        ) == PackageManager.PERMISSION_GRANTED
        if (!granted) requestNotifications.launch(Manifest.permission.POST_NOTIFICATIONS)
    }
}

@Composable
private fun AppRoot() {
    // Scaffold is what turns the window insets into padding.  The padding is
    // applied to the content rather than to the Scaffold so that a future
    // NavigationBar can sit under the system bar and still be reachable.
    Scaffold { innerPadding ->
        PlaybackScreen(modifier = Modifier.padding(innerPadding))
    }
}
