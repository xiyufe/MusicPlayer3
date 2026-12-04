// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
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
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel

/**
 * The app shell: four destinations behind a bottom NavigationBar, with a mini
 * player that rides above it.
 *
 * Why the player is not just one of the four screens: the desktop puts a
 * persistent NowPlayingBar under the track table, and the phone equivalent of
 * "always know what is playing and be one tap from pausing it" is a bar above
 * the navigation.  The 播放 destination is then the *full* view -- artwork,
 * scrubber, the things that do not fit in a 64 dp strip.
 *
 * The mini player only exists when something is open, and it slides rather than
 * appears, because a bar that pops in and out of existence moves the content
 * under the user's eye.
 */
@Composable
fun AppShell(
    modifier: Modifier = Modifier,
    vm: PlaybackViewModel = viewModel(),
) {
    val state by vm.state.collectAsState()
    var destination by rememberSaveable { mutableStateOf(Destination.Library) }

    Scaffold(
        modifier = modifier,
        bottomBar = {
            Column {
                // Hidden on the 播放 destination: that screen is the same
                // information at full size, and a strip repeating the title you
                // are already looking at is noise.  Every other destination keeps
                // it, which is the point of a mini player.
                MiniPlayer(
                    state = state,
                    visible = state.isOpen && destination != Destination.Player,
                    onTogglePlayPause = vm::togglePlayPause,
                    onOpenPlayer = { destination = Destination.Player },
                )
                NavigationBar {
                    Destination.entries.forEach { entry ->
                        NavigationBarItem(
                            selected = destination == entry,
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
            when (destination) {
                Destination.Library -> LibraryScreen()
                Destination.Player -> PlayerScreen(state = state, vm = vm)
                Destination.Search -> SearchScreen()
                Destination.Settings -> SettingsScreen()
            }
        }
    }
}

/**
 * The strip above the navigation bar.
 *
 * Three pieces: title and time, a progress line, and one play/pause button.  No
 * scrubber -- a seek target narrower than a fingertip on a bar that also has to
 * be tappable is a control that misfires; the full screen has the real slider.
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
                    )
                }
            }

            // A 2 dp line, not a Slider: it reports progress and does not accept
            // input, which is what this strip can honestly offer at this height.
            LinearProgressIndicator(
                progress = { state.progress },
                modifier = Modifier
                    .fillMaxWidth()
                    .height(2.dp),
                color = MaterialTheme.colorScheme.primary,
                trackColor = MaterialTheme.colorScheme.surfaceVariant,
            )
        }
    }
}

/** Placeholder for the library, which arrives with the SAF scan. */
@Composable
private fun LibraryScreen() {
    EmptyDestination(
        title = "曲库",
        body = "还没有扫描过任何文件夹。\n曲库扫描在下一个里程碑接入，"
            + "届时这里会按艺术家、专辑和文件夹列出曲目。",
    )
}

/** Placeholder for search. */
@Composable
private fun SearchScreen() {
    EmptyDestination(
        title = "搜索",
        body = "搜索会查曲库里的标题、艺术家和专辑。\n曲库还是空的时候，"
            + "先在上面「库」里扫描文件夹。",
    )
}

/** Placeholder for settings. */
@Composable
private fun SettingsScreen() {
    EmptyDestination(
        title = "设置",
        body = "播放设置、曲库维护与动态取色会出现在这里。\n"
            + "现在这一版只验证了播放链路与后台播放。",
    )
}

/**
 * A destination that exists in the navigation but has nothing to show yet.
 *
 * Saying so plainly is better than an empty screen: an empty screen looks like a
 * bug, and the four destinations are already fixed by the spec, so pretending
 * they are not there would be worse.
 */
@Composable
private fun EmptyDestination(title: String, body: String) {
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
        Spacer(modifier = Modifier.size(8.dp))
        Text(
            text = body,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}
