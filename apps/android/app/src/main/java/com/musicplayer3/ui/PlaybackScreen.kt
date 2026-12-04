// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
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
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.FilledIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.musicplayer3.audio.NativePlayer

/**
 * The full player: artwork, title, scrubber, transport.
 *
 * This is the 播放 destination.  It keeps the file picker because until the SAF
 * library scan lands there is no other way to get audio into the app; once the
 * library exists the picker moves into it and this screen becomes reachable only
 * from the mini player or a track row.
 *
 * Two layouts, chosen by aspect rather than by width: portrait stacks artwork
 * over controls, landscape puts them side by side.  Width is the wrong question
 * here -- a 600 dp tablet in portrait has room for the stacked layout and a
 * 480 dp phone in landscape does not have the *height* for it.  What actually
 * runs out is vertical space, so that is what the branch tests.
 */
@Composable
fun PlayerScreen(
    state: PlaybackUiState,
    vm: PlaybackViewModel,
    modifier: Modifier = Modifier,
) {
    // OpenDocument rather than GetContent: it is the SAF contract that yields a
    // persistable read grant, which is what the library scan will need later.
    // For this milestone the two behave the same, and switching contracts later
    // would silently change what the picker offers.
    val pickFile = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) vm.openUri(uri)
    }

    BoxWithConstraints(modifier = modifier.fillMaxSize()) {
        val landscape = maxWidth > maxHeight

        if (landscape) {
            Row(
                modifier = Modifier
                    .fillMaxSize()
                    .padding(horizontal = 24.dp, vertical = 12.dp),
                horizontalArrangement = Arrangement.spacedBy(24.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Artwork(modifier = Modifier.fillMaxHeight().aspectRatio(1f))
                Column(
                    modifier = Modifier.weight(1f),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    TitleBlock(state)
                    Scrubber(state = state, onSeek = vm::seekToFraction)
                    Transport(
                        state = state,
                        onTogglePlayPause = vm::togglePlayPause,
                        buttonSize = 56,
                    )
                    Messages(state = state, onDismissError = vm::dismissError)
                    PickButton(state = state, onPick = { pickFile.launch(arrayOf("audio/*")) })
                }
            }
        } else {
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .padding(horizontal = 24.dp, vertical = 16.dp),
            ) {
                Text(
                    text = "正在播放",
                    style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )

                Spacer(modifier = Modifier.height(16.dp))

                TitleBlock(state)

                Spacer(modifier = Modifier.height(16.dp))

                // The artwork takes whatever is left after the fixed pieces, and
                // it is the *first* thing to shrink: on a short screen the
                // transport still has to be visible, and a square that has been
                // squeezed is less wrong than a play button that is off-screen.
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .weight(1f),
                    contentAlignment = Alignment.Center,
                ) {
                    Artwork(
                        modifier = Modifier
                            .fillMaxHeight()
                            .aspectRatio(1f),
                    )
                }

                Spacer(modifier = Modifier.height(16.dp))

                Scrubber(state = state, onSeek = vm::seekToFraction)

                Messages(state = state, onDismissError = vm::dismissError)

                Spacer(modifier = Modifier.height(8.dp))

                Transport(
                    state = state,
                    onTogglePlayPause = vm::togglePlayPause,
                    buttonSize = 72,
                )

                Spacer(modifier = Modifier.height(16.dp))

                PickButton(state = state, onPick = { pickFile.launch(arrayOf("audio/*")) })

                if (NativePlayer.supportedExtensions.isNotEmpty()) {
                    Spacer(modifier = Modifier.height(8.dp))
                    Text(
                        text = "支持 " + NativePlayer.supportedExtensions.joinToString("、"),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.fillMaxWidth(),
                    )
                }
            }
        }
    }
}

/**
 * The square where cover art goes.
 *
 * The engine has no cover extraction on Android yet, so there is nothing to
 * draw; the space is still reserved, because leaving it out makes the screen
 * look like a layout that fell apart, and the desktop answers the same question
 * the same way (a note glyph on the elevated background).
 *
 * Radius is M3's `extraLarge` rather than the spec's `radiusArtwork` (18 px): 18
 * is a desktop measurement for a 96 px thumbnail, and the same number on a
 * 300 dp square reads as almost no rounding at all.
 */
@Composable
private fun Artwork(modifier: Modifier = Modifier) {
    Box(
        modifier = modifier
            .clip(MaterialTheme.shapes.extraLarge)
            .background(MaterialTheme.colorScheme.surfaceContainerHigh),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            text = "♫",
            style = MaterialTheme.typography.displayMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

@Composable
private fun TitleBlock(state: PlaybackUiState) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        Text(
            text = state.title.ifEmpty { "没有选中的文件" },
            style = MaterialTheme.typography.headlineSmall,
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
            textAlign = TextAlign.Center,
            modifier = Modifier.fillMaxWidth(),
        )
        Text(
            text = "${formatClock(state.positionSeconds)} / "
                + formatClock(state.durationSeconds),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center,
            modifier = Modifier.fillMaxWidth(),
        )
    }
}

/**
 * The scrubber.
 *
 * Slider reports every intermediate value while dragging; seeking on each would
 * thrash the decoder.  `onValueChangeFinished` is the only place a seek is
 * issued, and the drag value is local so the thumb follows the finger instead of
 * the (stale) position from the service.
 */
@Composable
private fun Scrubber(state: PlaybackUiState, onSeek: (Float) -> Unit) {
    var dragFraction by remember { mutableStateOf<Float?>(null) }
    val shown = dragFraction ?: state.progress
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

@Composable
private fun Transport(
    state: PlaybackUiState,
    onTogglePlayPause: () -> Unit,
    buttonSize: Int,
) {
    Column(horizontalAlignment = Alignment.CenterHorizontally, modifier = Modifier.fillMaxWidth()) {
        FilledIconButton(
            onClick = onTogglePlayPause,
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

        if (state.busy) {
            Spacer(modifier = Modifier.height(8.dp))
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                CircularProgressIndicator(modifier = Modifier.size(16.dp), strokeWidth = 2.dp)
                Text(
                    text = "正在准备",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

@Composable
private fun Messages(state: PlaybackUiState, onDismissError: () -> Unit) {
    if (state.noDecoder) {
        // The engine compiles without any decoder when FFmpeg is absent, and the
        // only way to say that plainly is to say it: a play button that does
        // nothing is indistinguishable from a bug.
        Card(
            colors = CardDefaults.cardColors(
                containerColor = MaterialTheme.colorScheme.errorContainer,
            ),
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                text = "这个构建里没有任何解码器，所以什么都播不了。"
                    + "需要把 FFmpeg 交叉编译进来。",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onErrorContainer,
                modifier = Modifier.padding(16.dp),
            )
        }
    }

    state.error?.let { message ->
        Card(
            colors = CardDefaults.cardColors(
                containerColor = MaterialTheme.colorScheme.errorContainer,
            ),
            modifier = Modifier.fillMaxWidth(),
        ) {
            Column(modifier = Modifier.padding(start = 16.dp, top = 8.dp, end = 16.dp)) {
                Text(
                    text = message,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onErrorContainer,
                )
                TextButton(onClick = onDismissError) {
                    Text("知道了", color = MaterialTheme.colorScheme.onErrorContainer)
                }
            }
        }
    }
}

@Composable
private fun PickButton(state: PlaybackUiState, onPick: () -> Unit) {
    Button(
        onClick = onPick,
        modifier = Modifier.fillMaxWidth(),
        enabled = !state.busy,
    ) {
        Text(if (state.busy) "正在打开…" else "选择一个音频文件")
    }
}

/** `m:ss`, matching the desktop's NowPlayingBar so the two read alike. */
internal fun formatClock(seconds: Double): String {
    if (seconds <= 0.0) return "0:00"
    val total = seconds.toLong()
    val minutes = total / 60
    val rest = total % 60
    return "%d:%02d".format(minutes, rest)
}
