// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilledIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.IconButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.media3.common.Player

/**
 * The home screen: what is playing, and the controls for it.
 *
 * This is the screen the app opens on and the one the back button returns to.
 * It is not a destination in the bottom bar -- the bar lists *places to go*, and
 * "where I am" is not one of them.  That is why nothing in the bar is ever
 * selected while this screen is showing.
 *
 * Laid out top to bottom as the sketch in `docs/AndroidUI.md` has it: artwork,
 * a rating row with the track's text on the other side, four secondary actions,
 * the transport, the scrubber, and a time row.  Gestures (swipe down for the
 * queue, up for lyrics, left and right for next and previous) are attached to
 * the artwork area rather than the whole screen, so that the slider and the
 * buttons keep their own touch behaviour.
 */
@Composable
fun HomeScreen(
    state: PlaybackUiState,
    vm: PlaybackViewModel,
    onRate: (Int) -> Unit,
    onOpenQueue: () -> Unit,
    onOpenLyrics: () -> Unit,
    modifier: Modifier = Modifier,
) {
    BoxWithConstraints(modifier = modifier.fillMaxSize()) {
        // Same rule as the player screen it replaces: what a phone lacks in
        // landscape is vertical room, so the shape is chosen by aspect ratio and
        // not by a dp breakpoint that a tablet would defeat.
        val landscape = maxWidth > maxHeight
        if (landscape) {
            Row(
                modifier = Modifier
                    .fillMaxSize()
                    .padding(horizontal = 24.dp, vertical = 12.dp),
                horizontalArrangement = Arrangement.spacedBy(24.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                ArtworkArea(
                    state = state,
                    onOpenQueue = onOpenQueue,
                    onOpenLyrics = onOpenLyrics,
                    onNext = vm::playNext,
                    onPrevious = vm::playPrevious,
                    modifier = Modifier.fillMaxHeight().aspectRatio(1f),
                )
                Column(
                    modifier = Modifier.weight(1f),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    TrackText(state)
                    RatingRow(state = state, onRate = onRate)
                    SecondaryActions(state = state, vm = vm)
                    Scrubber(state = state, onSeek = vm::seekToFraction)
                    Transport(state = state, vm = vm, buttonSize = 56)
                }
            }
        } else {
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .padding(horizontal = 24.dp, vertical = 16.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                Box(
                    modifier = Modifier.fillMaxWidth().weight(1f),
                    contentAlignment = Alignment.Center,
                ) {
                    ArtworkArea(
                        state = state,
                        onOpenQueue = onOpenQueue,
                        onOpenLyrics = onOpenLyrics,
                        onNext = vm::playNext,
                        onPrevious = vm::playPrevious,
                        modifier = Modifier.fillMaxHeight().aspectRatio(1f),
                    )
                }
                Spacer(Modifier.height(16.dp))
                TrackText(state)
                Spacer(Modifier.height(8.dp))
                RatingRow(state = state, onRate = onRate)
                Spacer(Modifier.height(8.dp))
                SecondaryActions(state = state, vm = vm)
                Spacer(Modifier.height(8.dp))
                Transport(state = state, vm = vm, buttonSize = 72)
                Spacer(Modifier.height(12.dp))
                Scrubber(state = state, onSeek = vm::seekToFraction)
                TimeRow(state)
                Spacer(Modifier.height(8.dp))
            }
        }
    }
}

/**
 * Artwork, with the gesture layer over it.
 *
 * Swipes are read here rather than on the whole screen because the screen also
 * contains a slider: a horizontal drag that started on the scrubber must scrub,
 * not skip the track.  The artwork is the one large area where a swipe cannot be
 * mistaken for anything else.
 */
@Composable
private fun ArtworkArea(
    state: PlaybackUiState,
    onOpenQueue: () -> Unit,
    onOpenLyrics: () -> Unit,
    onNext: () -> Unit,
    onPrevious: () -> Unit,
    modifier: Modifier = Modifier,
) {
    // A vertical drag of 64 dp or more opens the queue (down) or the lyrics (up);
    // a horizontal one of 96 dp skips.  The thresholds differ because vertical
    // swipes on a phone are usually scrolling intent and horizontal ones are
    // usually deliberate.
    val verticalThreshold = 64f
    val horizontalThreshold = 96f

    Box(
        modifier = modifier
            .clip(MaterialTheme.shapes.extraLarge)
            .background(MaterialTheme.colorScheme.surfaceContainerHigh)
            .pointerInput(Unit) {
                val thresholdPx = verticalThreshold * density
                var accumulated = 0f
                detectVerticalDragGestures(
                    onDragStart = { accumulated = 0f },
                    onDragEnd = {
                        if (accumulated <= -thresholdPx) onOpenLyrics()
                        if (accumulated >= thresholdPx) onOpenQueue()
                        accumulated = 0f
                    },
                    onDragCancel = { accumulated = 0f },
                ) { _, dragAmount -> accumulated += dragAmount }
            }
            .pointerInput(Unit) {
                val thresholdPx = horizontalThreshold * density
                var accumulated = 0f
                detectHorizontalDragGestures(
                    onDragStart = { accumulated = 0f },
                    onDragEnd = {
                        if (accumulated <= -thresholdPx) onNext()
                        if (accumulated >= thresholdPx) onPrevious()
                        accumulated = 0f
                    },
                    onDragCancel = { accumulated = 0f },
                ) { _, dragAmount -> accumulated += dragAmount }
            },
        contentAlignment = Alignment.Center,
    ) {
        Text(
            text = "\u266B",
            style = MaterialTheme.typography.displayMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        if (state.busy) {
            CircularProgressIndicator(
                modifier = Modifier.size(32.dp),
                strokeWidth = 2.dp,
                color = MaterialTheme.colorScheme.primary,
            )
        }
    }
}

/** Title and artist, centred, the way every player shows them. */
@Composable
private fun TrackText(state: PlaybackUiState) {
    Column(
        modifier = Modifier.fillMaxWidth(),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Text(
            text = state.title.ifBlank { "还没有播放" },
            style = MaterialTheme.typography.headlineSmall,
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
            textAlign = TextAlign.Center,
        )
    }
}

/**
 * The heart row.
 *
 * An unrated track shows one hollow heart, not five: five hollow hearts read as
 * "rated zero" and make the row look like a control that failed to load.  Once
 * rated, the hearts that were given are filled and the rest are drawn hollow, so
 * the count is visible without a number.
 *
 * Rating is a drag rather than five separate taps because the sketch asked for
 * dragging, and because a heart row is small enough that five 12 dp targets
 * would be an accessibility problem.
 */
@Composable
private fun RatingRow(state: PlaybackUiState, onRate: (Int) -> Unit) {
    val slots = 5
    val heartSize = 22.dp
    val gap = 6.dp
    val rating = state.rating.coerceIn(0, slots)

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .height(heartSize)
            .pointerInput(Unit) {
                // One drag gesture over the whole row instead of per-heart
                // MouseAreas: the value is decided by where the finger is, so a
                // drag that overshoots the fifth heart still means five.
                val slotWidth = (heartSize + gap).toPx()
                var dragValue = rating
                detectHorizontalDragGestures(
                    onDragStart = { offset: Offset ->
                        dragValue = slotFromX(offset.x, slotWidth, slots)
                        onRate(dragValue)
                    },
                ) { change, _ ->
                    val next = slotFromX(change.position.x, slotWidth, slots)
                    if (next != dragValue) {
                        dragValue = next
                        onRate(next)
                    }
                }
            },
        horizontalArrangement = Arrangement.spacedBy(gap),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        // Unrated: exactly one hollow heart.  Rated: `slots` hearts, the first
        // `rating` of them filled.
        val shown = if (rating == 0) 1 else slots
        repeat(shown) { index ->
            Icon(
                imageVector = if (index < rating) HeartGlyph else HeartOutlineGlyph,
                contentDescription = null,
                modifier = Modifier.size(heartSize),
                tint = if (index < rating) {
                    MaterialTheme.colorScheme.error
                } else {
                    MaterialTheme.colorScheme.outlineVariant
                },
            )
        }
    }
}

/**
 * Which heart a horizontal position means.
 *
 * x is the distance from the row's left edge; a drag past the last heart counts
 * as the last heart, and anything left of the first counts as one rather than
 * zero, because a user dragging across the row is giving a rating, not clearing
 * one.  Clearing is a tap on the heart that already matches.
 */
private fun slotFromX(x: Float, slotWidth: Float, slots: Int): Int {
    if (slotWidth <= 0f) return 1
    val index = (x / slotWidth).toInt()
    return (index + 1).coerceIn(1, slots)
}

/**
 * Shuffle, add-to-playlist, visualiser, sleep timer.
 *
 * Shuffle here is not a toggle: it opens a menu, because the sketch lists
 * "shuffle / in order / repeat" as one control with several answers.  The other
 * three are one-tap.
 */
@Composable
private fun SecondaryActions(state: PlaybackUiState, vm: PlaybackViewModel) {
    var shuffleMenu by remember { mutableStateOf(false) }
    var sleepMenu by remember { mutableStateOf(false) }
    var playlistMenu by remember { mutableStateOf(false) }

    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceEvenly,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box {
            IconButton(onClick = { shuffleMenu = true }) {
                Icon(
                    imageVector = ShuffleGlyph,
                    contentDescription = "播放方式",
                    tint = if (state.shuffle || state.repeatMode != Player.REPEAT_MODE_OFF) {
                        MaterialTheme.colorScheme.primary
                    } else {
                        MaterialTheme.colorScheme.onSurfaceVariant
                    },
                )
            }
            DropdownMenu(expanded = shuffleMenu, onDismissRequest = { shuffleMenu = false }) {
                PlayModeItem(
                    label = "顺序播放",
                    selected = !state.shuffle && state.repeatMode == Player.REPEAT_MODE_OFF,
                ) {
                    shuffleMenu = false
                    if (state.shuffle) vm.toggleShuffle()
                    if (state.repeatMode != Player.REPEAT_MODE_OFF) {
                        // cycleRepeatMode walks OFF -> ALL -> ONE, so from ALL or
                        // ONE it takes two presses to get back to OFF; calling it
                        // once per step keeps that walk in one place.
                        while (vm.state.value.repeatMode != Player.REPEAT_MODE_OFF) {
                            vm.cycleRepeatMode()
                        }
                    }
                }
                PlayModeItem(
                    label = "随机播放",
                    selected = state.shuffle && state.repeatMode == Player.REPEAT_MODE_ALL,
                ) {
                    shuffleMenu = false
                    if (!state.shuffle) vm.toggleShuffle()
                    while (vm.state.value.repeatMode != Player.REPEAT_MODE_ALL) {
                        vm.cycleRepeatMode()
                    }
                }
                PlayModeItem(
                    label = "单曲循环",
                    selected = state.repeatMode == Player.REPEAT_MODE_ONE,
                ) {
                    shuffleMenu = false
                    if (state.shuffle) vm.toggleShuffle()
                    while (vm.state.value.repeatMode != Player.REPEAT_MODE_ONE) {
                        vm.cycleRepeatMode()
                    }
                }
            }
        }

        Box {
            IconButton(onClick = { playlistMenu = true }) {
                Icon(
                    imageVector = PlaylistAddGlyph,
                    contentDescription = "添加到播放列表",
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            DropdownMenu(expanded = playlistMenu, onDismissRequest = { playlistMenu = false }) {
                DropdownMenuItem(
                    text = { Text("还没有播放列表") },
                    enabled = false,
                    onClick = { playlistMenu = false },
                )
            }
        }

        IconButton(onClick = {}) {
            Icon(
                imageVector = EqualizerGlyph,
                contentDescription = "可视化",
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }

        Box {
            IconButton(onClick = { sleepMenu = true }) {
                Icon(
                    imageVector = SleepTimerGlyph,
                    contentDescription = "睡眠定时",
                    tint = if (state.sleepSeconds > 0) {
                        MaterialTheme.colorScheme.primary
                    } else {
                        MaterialTheme.colorScheme.onSurfaceVariant
                    },
                )
            }
            DropdownMenu(expanded = sleepMenu, onDismissRequest = { sleepMenu = false }) {
                val options = listOf(0 to "关闭", 15 to "15 分钟", 30 to "30 分钟", 60 to "60 分钟")
                options.forEach { (minutes, label) ->
                    DropdownMenuItem(
                        text = { Text(label) },
                        onClick = {
                            sleepMenu = false
                            vm.setSleepTimer(minutes)
                        },
                    )
                }
            }
        }
    }
}

/** One row of the play-mode menu, with a check mark on the current answer. */
@Composable
private fun PlayModeItem(label: String, selected: Boolean, onClick: () -> Unit) {
    DropdownMenuItem(
        text = { Text(label) },
        trailingIcon = {
            if (selected) {
                Text(
                    text = "\u2713",
                    color = MaterialTheme.colorScheme.primary,
                    style = MaterialTheme.typography.bodyMedium,
                )
            }
        },
        onClick = onClick,
    )
}

/** Previous, play/pause, next. */
@Composable
private fun Transport(state: PlaybackUiState, vm: PlaybackViewModel, buttonSize: Int) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceEvenly,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        IconButton(
            onClick = vm::playPrevious,
            enabled = state.queueSize > 0,
            modifier = Modifier.size((buttonSize * 0.7f).dp),
        ) {
            Icon(
                imageVector = SkipPreviousGlyph,
                contentDescription = "上一首",
                modifier = Modifier.size((buttonSize * 0.45f).dp),
                tint = MaterialTheme.colorScheme.onSurface,
            )
        }

        FilledIconButton(
            onClick = vm::togglePlayPause,
            enabled = state.isOpen,
            modifier = Modifier.size(buttonSize.dp),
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
                modifier = Modifier.size((buttonSize * 4 / 9).dp),
            )
        }

        IconButton(
            onClick = vm::playNext,
            enabled = state.queueSize > 0,
            modifier = Modifier.size((buttonSize * 0.7f).dp),
        ) {
            Icon(
                imageVector = SkipNextGlyph,
                contentDescription = "下一首",
                modifier = Modifier.size((buttonSize * 0.45f).dp),
                tint = MaterialTheme.colorScheme.onSurface,
            )
        }
    }
}

/**
 * The scrubber.
 *
 * Seeks on release rather than during the drag: seeking every frame would make
 * the decoder stutter through a track the user is only trying to skip past.
 */
@Composable
private fun Scrubber(state: PlaybackUiState, onSeek: (Float) -> Unit) {
    var dragFraction by remember { mutableStateOf<Float?>(null) }
    val shown by animateFloatAsState(
        targetValue = dragFraction ?: state.progress,
        label = "scrub",
    )
    Slider(
        value = shown,
        onValueChange = { dragFraction = it },
        onValueChangeFinished = {
            dragFraction?.let(onSeek)
            dragFraction = null
        },
        enabled = state.isOpen && state.durationSeconds > 0.0,
        modifier = Modifier.fillMaxWidth(),
    )
}

/**
 * Elapsed time, queue position, duration.
 *
 * The queue position ("23 / 256") is the one number on this row that is not
 * about the current track: it is the answer to "how far into what I started am
 * I", which is why it sits in the middle rather than next to the duration.
 */
@Composable
private fun TimeRow(state: PlaybackUiState) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = formatClock(state.positionSeconds),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Text(
            text = if (state.queueSize > 0) {
                "${state.queueIndex + 1} / ${state.queueSize}"
            } else {
                ""
            },
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Text(
            text = formatClock(state.durationSeconds),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}
