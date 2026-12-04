// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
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
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.musicplayer3.audio.NativePlayer

/**
 * The only screen for now: pick one file, play it.
 *
 * This exists to prove the audio path end to end -- Compose -> ViewModel -> JNI
 * -> mp3::Player -> miniaudio -> the speaker.  The real navigation (a Material 3
 * NavigationBar with 库/播放/搜索/设置) replaces it once there is a library to
 * navigate; building that now would mean building screens with nothing to show.
 */
@Composable
fun PlaybackScreen(
    modifier: Modifier = Modifier,
    // Named `vm`, not `viewModel`: a parameter of that name shadows the imported
    // viewModel() factory in the default expression itself, and the compiler then
    // reports "cannot infer type for VM" instead of anything useful.
    vm: PlaybackViewModel = viewModel(),
) {
    val state by vm.state.collectAsState()

    // OpenDocument rather than GetContent: it is the SAF contract that yields a
    // persistable read grant, which is what the library scan will need later.
    // For this milestone the two behave the same, and switching contracts later
    // would silently change what the picker offers.
    val pickFile = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) vm.openUri(uri)
    }

    Column(
        modifier = modifier
            .fillMaxSize()
            .padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Text(
            text = "MusicPlayer3",
            style = MaterialTheme.typography.headlineSmall,
            color = MaterialTheme.colorScheme.onBackground,
        )

        NowPlayingCard(state, vm)

        if (state.noDecoder) {
            // The engine compiles without any decoder when FFmpeg is absent, and
            // the only way to say that plainly is to say it: a play button that
            // does nothing is indistinguishable from a bug.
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

        Button(
            onClick = { pickFile.launch(arrayOf("audio/*")) },
            modifier = Modifier.fillMaxWidth(),
            enabled = !state.busy,
        ) {
            Text(if (state.busy) "正在打开…" else "选择一个音频文件")
        }

        state.error?.let { message ->
            Card(
                colors = CardDefaults.cardColors(
                    containerColor = MaterialTheme.colorScheme.errorContainer,
                ),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Column(modifier = Modifier.padding(16.dp)) {
                    Text(
                        text = message,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onErrorContainer,
                    )
                    TextButton(onClick = vm::dismissError) {
                        Text("知道了", color = MaterialTheme.colorScheme.onErrorContainer)
                    }
                }
            }
        }

        Spacer(modifier = Modifier.weight(1f))
    }
}

@Composable
private fun NowPlayingCard(state: PlaybackUiState, vm: PlaybackViewModel) {
    Card(
        colors = CardDefaults.cardColors(
            containerColor = MaterialTheme.colorScheme.surfaceContainer,
        ),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Column(
            modifier = Modifier.padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = state.title.ifEmpty { "没有选中的文件" },
                        style = MaterialTheme.typography.bodyLarge,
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
                    onClick = vm::togglePlayPause,
                    enabled = state.isOpen,
                    modifier = Modifier.size(56.dp),
                    colors = IconButtonDefaults.filledIconButtonColors(
                        containerColor = MaterialTheme.colorScheme.primary,
                        contentColor = MaterialTheme.colorScheme.onPrimary,
                    ),
                ) {
                    Icon(
                        imageVector = if (state.isPlaying) PauseGlyph else PlayGlyph,
                        contentDescription = if (state.isPlaying) "暂停" else "播放",
                    )
                }
            }

            // Slider reports every intermediate value while dragging; seeking on
            // each would thrash the decoder.  onValueChangeFinished is the only
            // place a seek is issued.
            var dragFraction by remember { mutableStateOf<Float?>(null) }
            val shown = dragFraction ?: state.progress
            Slider(
                value = shown,
                onValueChange = { dragFraction = it },
                onValueChangeFinished = {
                    dragFraction?.let(vm::seekToFraction)
                    dragFraction = null
                },
                enabled = state.isOpen && state.durationSeconds > 0.0,
            )

            if (state.busy) {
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

            if (NativePlayer.supportedExtensions.isNotEmpty()) {
                Text(
                    text = "支持 " + NativePlayer.supportedExtensions.joinToString("、"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

/** `m:ss`, matching the desktop's NowPlayingBar so the two read alike. */
private fun formatClock(seconds: Double): String {
    if (seconds <= 0.0) return "0:00"
    val total = seconds.toLong()
    val minutes = total / 60
    val rest = total % 60
    return "%d:%02d".format(minutes, rest)
}

// The two glyphs are drawn here rather than pulled from material-icons-extended:
// the base icon set ships with the BOM and has no play/pause pair, and adding
// the extended set for two icons costs several MB in the APK.
private val PlayGlyph: ImageVector
    get() = androidx.compose.ui.graphics.vector.ImageVector.Builder(
        defaultWidth = 24.dp,
        defaultHeight = 24.dp,
        viewportWidth = 24f,
        viewportHeight = 24f,
    ).apply {
        addPath(
            pathData = androidx.compose.ui.graphics.vector.PathParser()
                .parsePathString("M8 5v14l11-7z")
                .toNodes(),
            fill = androidx.compose.ui.graphics.SolidColor(
                androidx.compose.ui.graphics.Color.White,
            ),
        )
    }.build()

private val PauseGlyph: ImageVector
    get() = androidx.compose.ui.graphics.vector.ImageVector.Builder(
        defaultWidth = 24.dp,
        defaultHeight = 24.dp,
        viewportWidth = 24f,
        viewportHeight = 24f,
    ).apply {
        addPath(
            pathData = androidx.compose.ui.graphics.vector.PathParser()
                .parsePathString("M6 5h4v14H6zM14 5h4v14h-4z")
                .toNodes(),
            fill = androidx.compose.ui.graphics.SolidColor(
                androidx.compose.ui.graphics.Color.White,
            ),
        )
    }.build()
