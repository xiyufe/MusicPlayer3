// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material3.FilledIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButtonDefaults
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.musicplayer3.audio.LibraryTrack

/**
 * The app shell: a home screen, five destinations behind a bottom bar, and a
 * mini player that rides above it.
 *
 * The home screen is the app's front door rather than a sixth tab.  That is a
 * deliberate difference from the usual "player is one of the tabs" layout: on a
 * music player the thing you open the app to do is press play on what is
 * already loaded, so the screen that does that is what should be there at
 * launch.  Everything else is a place you go and come back from.
 *
 * Two consequences follow, and both are implemented here rather than left to
 * chance:
 *
 * - The bottom bar has no selected item while the home screen is showing.  A bar
 *   with one entry always lit would claim the user is "in" a destination they
 *   are not in.
 * - The back button returns to the home screen from any destination, and only
 *   leaves the app from the home screen.  Without the handler, back from the
 *   library would close the app, because Compose has no notion that the home
 *   screen is the root.
 *
 * The mini player is shown on the five destinations and hidden on the home
 * screen: home *is* the full player, and a strip repeating the title already
 * filling the screen is noise.
 */
@Composable
fun AppShell(
    modifier: Modifier = Modifier,
    vm: PlaybackViewModel = viewModel(),
    libraryVm: LibraryViewModel = viewModel(),
) {
    // A track row hands back a filesystem path, not a content:// URI: the library
    // stores real paths because that is what the scanner can stat.  Handing it to
    // the same openUri() the file picker uses would fail, since the resolver
    // cannot open a bare path -- so the path becomes a file:// Uri, and CorePlayer
    // opens that branch directly.
    val onPlayQueue: (List<LibraryTrack>, Int) -> Unit = { tracks, index ->
        if (tracks.isNotEmpty() && tracks[index].path.isNotBlank()) {
            vm.playQueue(tracks, index)
        }
    }
    val onPlayUri: (android.net.Uri) -> Unit = { uri -> vm.openUri(uri) }
    val state by vm.state.collectAsState()

    // null means the home screen.  Not a Destination, because the home screen is
    // not a destination -- see the class comment.
    var destination by rememberSaveable { mutableStateOf<Destination?>(null) }

    // Back from a destination returns home; back from home leaves the app.  The
    // handler is only enabled when there is somewhere to go back to, so the
    // system's default behaviour (finish the activity) is left alone otherwise.
    BackHandler(enabled = destination != null) { destination = null }

    Scaffold(
        modifier = modifier,
        bottomBar = {
            Column {
                MiniPlayer(
                    state = state,
                    visible = state.isOpen && destination != null,
                    onTogglePlayPause = vm::togglePlayPause,
                    onOpenPlayer = { destination = null },
                )
                NavigationBar {
                    Destination.entries.forEach { entry ->
                        NavigationBarItem(
                            // Never "selected": the bar is a set of doors, and the
                            // room behind none of them is lit when you are home.
                            selected = false,
                            onClick = { destination = entry },
                            icon = { Icon(entry.icon, contentDescription = entry.label) },
                            label = { Text(entry.label) },
                            colors = NavigationBarItemDefaults.colors(
                                selectedIconColor = MaterialTheme.colorScheme.onSecondaryContainer,
                                selectedTextColor = MaterialTheme.colorScheme.onSurface,
                                indicatorColor = MaterialTheme.colorScheme.secondaryContainer,
                            ),
                        )
                    }
                }
            }
        },
    ) { innerPadding ->
        Box(modifier = Modifier.padding(innerPadding)) {
            val current = destination
            if (current == null) {
                HomeScreen(
                    state = state,
                    vm = vm,
                    // The heart is written to the library, not just shown: the
                    // session only carries the rating it started with, so the
                    // screen updates itself and the table is updated here.
                    onRate = { rating ->
                        vm.setRating(rating)
                        libraryVm.setRatingById(state.trackId, rating)
                    },
                    // The queue and the lyrics are not built yet; the gestures
                    // exist so the shape of the screen is settled, and both land
                    // on the library until there is something to show.  Better a
                    // visible no-op than a gesture that silently does nothing.
                    onOpenQueue = { destination = Destination.Library },
                    onOpenLyrics = { destination = Destination.Library },
                )
            } else {
                when (current) {
                    Destination.Library -> LibraryScreen(
                        vm = libraryVm,
                        onPlayQueue = onPlayQueue,
                        onPlayUri = onPlayUri,
                    )
                    Destination.Playlist -> PlaceholderScreen(
                        title = "播放列表",
                        body = "播放列表还没有接上曲库。\n桌面版已经有这个功能，这里等曲库查询接口补齐后照做。",
                    )
                    Destination.Equalizer -> PlaceholderScreen(
                        title = "均衡器与混响",
                        body = "音频处理属于 v0.5 里程碑。\n这一页现在只是占位，参数会写进设置并在解码后应用。",
                    )
                    Destination.History -> PlaceholderScreen(
                        title = "播放历史",
                        body = "播放统计已经在记录，但还没有界面。\n这一页会按最近播放列出曲目。",
                    )
                    Destination.Settings -> SettingsScreen()
                }
            }
        }
    }
}

/**
 * The strip above the navigation bar.
 *
 * Three pieces: title and time, a progress line, and one play/pause button.  No
 * scrubber -- a seek target narrower than a fingertip on a bar that also has to
 * be tappable is a control that misfires; the home screen has the real slider.
 */
@Composable
private fun MiniPlayer(
    state: PlaybackUiState,
    visible: Boolean,
    onTogglePlayPause: () -> Unit,
    onOpenPlayer: () -> Unit,
) {
    // Hidden until there is something to show: an empty strip that says "nothing
    // is playing" is a permanent reminder of a state the user can already see.
    AnimatedVisibility(
        visible = visible,
        enter = slideInVertically { it },
        exit = slideOutVertically { it },
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .background(MaterialTheme.colorScheme.surfaceContainer)
                .clickable(onClick = onOpenPlayer),
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(start = 16.dp, end = 8.dp, top = 8.dp, bottom = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = state.title.ifEmpty { "未知曲目" },
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        text = "${formatClock(state.positionSeconds)} / "
                            + formatClock(state.durationSeconds),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }

                FilledIconButton(
                    onClick = onTogglePlayPause,
                    modifier = Modifier.size(40.dp),
                    colors = IconButtonDefaults.filledIconButtonColors(
                        containerColor = MaterialTheme.colorScheme.primary,
                        contentColor = MaterialTheme.colorScheme.onPrimary,
                    ),
                ) {
                    Icon(
                        imageVector = when {
                            state.isPlaying -> PauseGlyph
                            state.ended -> ReplayGlyph
                            else -> PlayGlyph
                        },
                        contentDescription = if (state.isPlaying) "暂停" else "播放",
                        modifier = Modifier.size(20.dp),
                    )
                }
            }

            LinearProgressIndicator(
                progress = { state.progress },
                modifier = Modifier.fillMaxWidth(),
                color = MaterialTheme.colorScheme.primary,
                trackColor = MaterialTheme.colorScheme.surfaceVariant,
            )
        }
    }
}

/** A destination that exists in the information architecture but not in code yet. */
@Composable
private fun PlaceholderScreen(title: String, body: String) {
    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(horizontal = 24.dp),
        verticalArrangement = Arrangement.Center,
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Text(
            text = title,
            style = MaterialTheme.typography.titleLarge,
            color = MaterialTheme.colorScheme.onSurface,
        )
        Text(
            text = body,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

/** The settings destination, still a placeholder. */
@Composable
private fun SettingsScreen() {
    PlaceholderScreen(
        title = "设置",
        body = "曲库扫描、播放与后台播放都已经接上。\n这一页之后会放缓存、音质与关于。",
    )
}
