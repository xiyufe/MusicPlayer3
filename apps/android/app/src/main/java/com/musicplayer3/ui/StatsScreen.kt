// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.musicplayer3.audio.PlayTotals

/**
 * Listening statistics: how long, how many, and which ones.
 *
 * Deliberately the same three figures as `apps/windows/qml/StatsPage.qml` -- a
 * cumulative time, a count of tracks that qualified as played, and a ranked
 * list.  Two platforms reporting different numbers for the same library would
 * mean at least one of them is wrong, so the definition is shared even when the
 * layout is not.
 *
 * Play history is not here: it moved into the library as its own category row,
 * because "what did I play last night" is a way back into the library, not a
 * statistic.
 *
 * No title row: the bottom bar already says which tab this is, and a phone
 * screen cannot afford 70 dp of repeated chrome above two numbers.
 */
@Composable
fun StatsScreen(
    vm: LibraryViewModel = viewModel(),
    modifier: Modifier = Modifier,
) {
    val state by vm.state.collectAsState()

    // Re-read every time the tab is shown: plays are recorded as they finish, and
    // a statistics screen that does not count the song you just finished is a
    // screen that is wrong.  The two tables are tiny; the query is cheap.
    LaunchedEffect(Unit) { vm.loadStats() }

    val totals = state.totals

    Column(modifier = modifier.fillMaxSize()) {
        when {
            state.statsLoading && totals == null -> Box(
                modifier = Modifier.fillMaxSize(),
                contentAlignment = Alignment.Center,
            ) { CircularProgressIndicator() }

            else -> {
                TotalsRow(totals ?: PlayTotals(0L, 0L, 0L))
                HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(start = 24.dp, end = 20.dp, top = 18.dp, bottom = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = "次数排行",
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                when {
                    state.topEntries.isEmpty() -> EmptyTopHint(totals)
                    else -> LazyColumn(modifier = Modifier.fillMaxSize()) {
                        itemsIndexed(state.topEntries, key = { _, entry -> entry.statsKey }) { index, entry ->
                            TopRow(rank = index + 1, title = entry.title, artist = entry.artist, playCount = entry.playCount)
                            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                        }
                    }
                }
            }
        }
    }
}

/**
 * The two figures, side by side.
 *
 * "Total time" is cumulative listening time, not library duration: a library
 * played once and a library played ten times have the same size and very
 * different totals, and the total is the one that says something about the
 * listener.
 */
@Composable
private fun TotalsRow(totals: PlayTotals) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(start = 24.dp, end = 20.dp, top = 24.dp, bottom = 18.dp),
        horizontalArrangement = Arrangement.spacedBy(36.dp),
    ) {
        Figure(value = formatPlayed(totals.playedMs), label = "总时长")
        Figure(value = "${totals.songCount}", label = "曲目数")
    }
}

@Composable
private fun Figure(value: String, label: String) {
    Column {
        Text(
            text = value,
            style = MaterialTheme.typography.headlineMedium.copy(
                fontSize = 24.sp,
                fontWeight = FontWeight.SemiBold,
            ),
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

/**
 * One row of the ranking.
 *
 * The rank is its own narrow column so the titles line up: a list of titles that
 * start at a different x on every row is a list that cannot be scanned.
 */
@Composable
private fun TopRow(rank: Int, title: String, artist: String, playCount: Long) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(start = 24.dp, end = 20.dp, top = 10.dp, bottom = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = "$rank",
            style = MaterialTheme.typography.bodySmall.copy(
                fontWeight = if (rank <= 3) FontWeight.SemiBold else FontWeight.Normal,
            ),
            color = if (rank <= 3) {
                MaterialTheme.colorScheme.primary
            } else {
                MaterialTheme.colorScheme.onSurfaceVariant
            },
            modifier = Modifier.width(28.dp),
            textAlign = TextAlign.End,
        )
        Spacer(Modifier.width(12.dp))
        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = title.ifBlank { "（未知曲目）" },
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            if (artist.isNotBlank()) {
                Text(
                    text = artist,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
        Spacer(Modifier.width(12.dp))
        Text(
            text = "$playCount 次",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.End,
        )
    }
}

/**
 * What an empty ranking means, which depends on whether anything was played.
 *
 * "No data yet" and "you have played music but never reached the threshold" are
 * different situations, and only one of them is worth explaining: the threshold
 * is a rule the user cannot guess from the numbers, and it is configurable
 * (`library.play_count_threshold`), so the text must not name a percentage.
 */
@Composable
private fun EmptyTopHint(totals: PlayTotals?) {
    val text = if (totals != null && totals.songCount > 0L) {
        "超过阈值才计一次播放，跳过的只计入总时长。"
    } else {
        "听过的曲目会按次数排在这里。"
    }
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 24.dp, vertical = 24.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Text(
            text = text,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center,
        )
    }
}
