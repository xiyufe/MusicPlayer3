// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.audio

import android.app.PendingIntent
import android.content.Intent
import androidx.media3.session.MediaSession
import androidx.media3.session.MediaSessionService
import com.musicplayer3.MainActivity

/**
 * The service that owns playback.
 *
 * Everything about this class exists to answer one question: why is playback
 * owned by a service rather than by the ViewModel?
 *
 * Because a ViewModel dies with its screen.  Put the player there and the music
 * stops the moment the user switches apps or turns the screen off, which is the
 * one thing a music player must never do.  A `MediaSessionService` lives until
 * the system or the user ends it, and Media3 promotes it to a foreground service
 * the moment playback starts -- that is what keeps the process alive with the
 * screen off, and what puts the media notification in the shade.
 *
 * The session is the only route to the player.  The UI does not touch
 * [CorePlayer] directly; it connects a `MediaController` (see
 * `ui/PlaybackConnection`) and sends play/pause/seek commands through it.  That
 * indirection is not ceremony: a controller can be created and destroyed with
 * each screen, while the session and the engine behind it keep running.
 */
class PlaybackService : MediaSessionService() {

    private var session: MediaSession? = null

    override fun onCreate() {
        super.onCreate()

        val player = CorePlayer(this)
        // Volume is controlled by the system stream here rather than in the
        // engine: on a phone, the hardware keys are expected to move the media
        // volume, and handling them in the app would make them stop working the
        // moment the screen is off.  No AudioAttributes means Media3 does not
        // touch the audio focus or the stream itself -- the engine has already
        // opened AAudio by the time audio exists.
        session = MediaSession.Builder(this, player)
            .setSessionActivity(openAppIntent())
            .build()
    }

    override fun onGetSession(controllerInfo: MediaSession.ControllerInfo): MediaSession? = session

    /**
     * Called when the user swipes the notification away or the system stops the
     * service.  Pausing here rather than letting the session be dropped is what
     * makes "dismiss the notification" mean "stop playing" instead of "keep
     * playing with no way to stop it".
     */
    override fun onTaskRemoved(rootIntent: Intent?) {
        val player = session?.player
        if (player != null && (player.playWhenReady || player.mediaItemCount > 0)) {
            player.pause()
        }
        stopSelf()
        super.onTaskRemoved(rootIntent)
    }

    override fun onDestroy() {
        session?.run {
            player.release()
            release()
        }
        session = null
        super.onDestroy()
    }

    /** Tapping the notification opens the app, rather than starting a new task. */
    private fun openAppIntent(): PendingIntent {
        val launch = Intent(this, MainActivity::class.java)
        launch.addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP)
        return PendingIntent.getActivity(
            this,
            0,
            launch,
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
    }
}
