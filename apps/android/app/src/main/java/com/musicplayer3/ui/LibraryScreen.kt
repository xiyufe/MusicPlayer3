// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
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
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Clear
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.filled.Search
import androidx.compose.material3.OutlinedTextField
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.musicplayer3.audio.LibraryTrack
import com.musicplayer3.audio.ScanProgress
import kotlinx.coroutines.flow.distinctUntilChanged

/**
 * The library: a list of tracks, and the folder list that produces them.
 *
 * Two states share this screen rather than getting a destination each, because
 * on a phone they are one task -- "where does my music come from" is the setup
 * step for "what can I play".  The folder panel only opens when the list is empty
 * or when the user asks for it, so the common case is a plain track list.
 */
@Composable
fun LibraryScreen(
    vm: LibraryViewModel = viewModel(),
    onPlayQueue: (List<LibraryTrack>, Int) -> Unit,
    onPlayUri: (android.net.Uri) -> Unit,
    modifier: Modifier = Modifier,
) {
    val state by vm.state.collectAsState()
    var showFolders by remember { mutableStateOf(false) }
    var showPicker by remember { mutableStateOf(false) }
    val listState = rememberLazyListState()

    // Opening one file without adding its folder.  This lives here rather than on
    // the player screen because it is a library action: "play this one thing that
    // is not in my library".  OpenDocument rather than GetContent, because the
    // read grant it returns is the one the scanner could persist later.
    val openFile = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) onPlayUri(uri)
    }

    // Read the next page a little before the end rather than exactly at it: a
    // page takes one query and lands within a frame or two, and waiting for the
    // very last row shows a visible stall.
    LaunchedEffect(listState, state.tracks.size, state.total) {
        snapshotFlow {
            val layout = listState.layoutInfo
            val last = layout.visibleItemsInfo.lastOrNull()?.index ?: 0
            last >= layout.totalItemsCount - PREFETCH_ROWS
        }
            .distinctUntilChanged()
            .collect { nearEnd -> if (nearEnd) vm.loadMore() }
    }

    Column(modifier = modifier.fillMaxSize()) {
        LibraryHeader(
            state = state,
            onScan = vm::startScan,
            onCancelScan = vm::cancelScan,
            onToggleFolders = { showFolders = !showFolders },
            onOpenFile = { openFile.launch(arrayOf("audio/*")) },
            onSearch = vm::setSearchText,
            onClearSearch = vm::clearSearch,
        )

        state.error?.let { message ->
            ErrorBanner(message = message, onDismiss = vm::dismissError)
        }

        state.scan?.takeIf { it.running }?.let { progress ->
            ScanBar(progress = progress)
        }

        when {
            state.loading -> LoadingBox()
            state.tracks.isEmpty() -> EmptyLibrary(
                hasFolders = state.hasFolders,
                scanning = state.scanning,
                lastScan = state.lastScan,
                onAddFolder = { showPicker = true },
            )
            else -> TrackList(
                state = state,
                listState = listState,
                onPlay = { track ->
                    // Tapping a row means "start here and keep going": the list
                    // the user is looking at *is* the queue they chose, so the
                    // whole page is handed over rather than one item.
                    val index = state.tracks.indexOfFirst { it.id == track.id }
                    if (index >= 0) onPlayQueue(state.tracks, index)
                },
                onAddFolder = { showPicker = true },
            )
        }
    }

    if (showFolders) {
        FolderSheet(
            folders = state.folders,
            onToggle = vm::setFolder,
            onAdd = {
                showFolders = false
                showPicker = true
            },
            onDismiss = { showFolders = false },
        )
    }

    if (showPicker) {
        FolderPickerDialog(
            onPick = { path ->
                showPicker = false
                vm.addFolder(path)
                // Adding a folder does not scan by itself: the user gets to see
                // the folder in the list first, and a scan can take minutes.
                showFolders = true
            },
            onDismiss = { showPicker = false },
            load = vm::directories,
        )
    }
}

@Composable
private fun LibraryHeader(
    state: LibraryUiState,
    onScan: () -> Unit,
    onCancelScan: () -> Unit,
    onToggleFolders: () -> Unit,
    onOpenFile: () -> Unit,
    onSearch: (String) -> Unit,
    onClearSearch: () -> Unit,
) {
    var menuOpen by remember { mutableStateOf(false) }

    Column(modifier = Modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 16.dp, end = 8.dp, top = 8.dp, bottom = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = "曲库",
                    style = MaterialTheme.typography.titleLarge,
                    color = MaterialTheme.colorScheme.onSurface,
                )
                Text(
                    text = if (state.total > 0) {
                        "${state.tracks.size} / ${state.total} 首"
                    } else {
                        "还没有曲目"
                    },
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }

            Box {
                IconButton(onClick = { menuOpen = true }) {
                    Icon(Icons.Filled.MoreVert, contentDescription = "更多")
                }
                DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
                    DropdownMenuItem(
                        text = { Text("曲库文件夹") },
                        onClick = {
                            menuOpen = false
                            onToggleFolders()
                        },
                    )
                    DropdownMenuItem(
                        text = { Text("打开单个文件") },
                        onClick = {
                            menuOpen = false
                            onOpenFile()
                        },
                    )
                }
            }

            if (state.scanning) {
                OutlinedButton(onClick = onCancelScan) { Text("停止") }
            } else {
                Button(onClick = onScan, enabled = state.hasFolders) { Text("扫描") }
            }
        }

        // The search box lives here rather than on its own destination: it is a
        // filter over the list below it, and a filter belongs next to the list it
        // filters.  On the desktop the same box sits in the track table's toolbar
        // for the same reason.
        OutlinedTextField(
            value = state.searchText,
            onValueChange = onSearch,
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 16.dp, end = 16.dp, bottom = 8.dp),
            singleLine = true,
            placeholder = { Text("搜索标题、艺术家或专辑") },
            leadingIcon = {
                Icon(
                    imageVector = Icons.Filled.Search,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            },
            trailingIcon = {
                if (state.searchText.isNotEmpty()) {
                    IconButton(onClick = onClearSearch) {
                        Icon(Icons.Filled.Clear, contentDescription = "清除")
                    }
                }
            },
        )
    }
}

@Composable
private fun ScanBar(progress: ScanProgress) {
    Column(modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 4.dp)) {
        Text(
            text = scanLabel(progress),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        Spacer(modifier = Modifier.height(4.dp))
        val fraction = progress.fraction
        if (fraction == null) {
            LinearProgressIndicator(modifier = Modifier.fillMaxWidth().height(2.dp))
        } else {
            LinearProgressIndicator(
                progress = { fraction },
                modifier = Modifier.fillMaxWidth().height(2.dp),
            )
        }
    }
}

/**
 * What the scan is doing, in words.
 *
 * The phases are not equally interesting: "walking folders" has no useful total
 * (it is counting), while "reading tags" does.  Saying `3/1647` during enumeration
 * would be a number that goes backwards as subdirectories are found.
 */
private fun scanLabel(progress: ScanProgress): String = when (progress.phase) {
    ScanProgress.PHASE_ENUMERATING -> "正在查找文件… 已找到 ${progress.filesSeen}"
    ScanProgress.PHASE_RECONCILING -> "正在比对改动… ${progress.filesDone}/${progress.filesSeen}"
    ScanProgress.PHASE_REGISTERING -> "正在读取标签… ${progress.filesDone}/${progress.filesSeen}"
    ScanProgress.PHASE_REFRESHING -> "正在收尾…"
    else -> "扫描中…"
}

@Composable
private fun LoadingBox() {
    Box(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        CircularProgressIndicator()
    }
}

@Composable
private fun EmptyLibrary(
    hasFolders: Boolean,
    scanning: Boolean,
    lastScan: com.musicplayer3.audio.ScanResult?,
    onAddFolder: () -> Unit,
) {
    Column(
        modifier = Modifier.fillMaxSize().padding(horizontal = 24.dp),
        verticalArrangement = Arrangement.Center,
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Text(
            text = when {
                !hasFolders -> "还没有曲库文件夹"
                scanning -> "正在扫描…"
                else -> "这里还没有曲目"
            },
            style = MaterialTheme.typography.titleLarge,
            color = MaterialTheme.colorScheme.onSurface,
        )
        Spacer(modifier = Modifier.height(8.dp))
        Text(
            text = when {
                !hasFolders -> "选一个放音乐的文件夹，扫描后曲目会出现在这里。"
                scanning -> "扫描完成后这个列表会自己刷新。"
                lastScan != null && lastScan.filesSeen == 0L -> "这些文件夹里没有找到音频文件。"
                lastScan != null -> "扫描了 ${lastScan.filesSeen} 个文件，" +
                    "新增 ${lastScan.newFiles} 首。"
                else -> "点右上角的「扫描」读一遍文件夹。"
            },
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        if (!hasFolders) {
            Spacer(modifier = Modifier.height(16.dp))
            Button(onClick = onAddFolder) { Text("添加文件夹") }
        }
    }
}

@Composable
private fun TrackList(
    state: LibraryUiState,
    listState: androidx.compose.foundation.lazy.LazyListState,
    onPlay: (LibraryTrack) -> Unit,
    onAddFolder: () -> Unit,
) {
    LazyColumn(state = listState, modifier = Modifier.fillMaxSize()) {
        items(items = state.tracks, key = { it.id }) { track ->
            TrackRow(track = track, onPlay = { onPlay(track) })
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
        }

        if (state.loadingMore) {
            item {
                Box(
                    modifier = Modifier.fillMaxWidth().padding(16.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    CircularProgressIndicator(modifier = Modifier.size(20.dp))
                }
            }
        } else if (state.tracks.size >= state.total && state.tracks.isNotEmpty()) {
            item {
                Row(
                    modifier = Modifier.fillMaxWidth().padding(16.dp),
                    horizontalArrangement = Arrangement.Center,
                ) {
                    Text(
                        text = "共 ${state.total} 首",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
        }
    }
}

/**
 * One track.
 *
 * No trailing play button: the whole row is the target.  A row that is 56 dp tall
 * with a 40 dp button inside it gives two tap targets that do almost the same
 * thing, and the small one is the one people miss.
 */
@Composable
private fun TrackRow(track: LibraryTrack, onPlay: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onPlay)
            .padding(horizontal = 16.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = track.title.ifBlank { track.path.substringAfterLast('/') },
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            if (track.subtitle.isNotBlank()) {
                Text(
                    text = track.subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
        Text(
            text = track.durationText,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

/**
 * The list of folders already added.
 *
 * An `AlertDialog` rather than a bottom sheet: the content is a short list of
 * toggles and one button, and a dialog is the Material 3 shape for exactly that.
 */
@Composable
private fun FolderSheet(
    folders: List<com.musicplayer3.audio.LibraryFolder>,
    onToggle: (String, Boolean) -> Unit,
    onAdd: () -> Unit,
    onDismiss: () -> Unit,
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("曲库文件夹") },
        text = {
            if (folders.isEmpty()) {
                Text("还没有添加任何文件夹。")
            } else {
                LazyColumn {
                    items(items = folders, key = { it.path }) { folder ->
                        Row(
                            modifier = Modifier.fillMaxWidth().clickable {
                                onToggle(folder.path, !folder.checked)
                            },
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Checkbox(checked = folder.checked, onCheckedChange = null)
                            Column(modifier = Modifier.weight(1f)) {
                                Text(
                                    text = folder.path.substringAfterLast('/')
                                        .ifBlank { folder.path },
                                    style = MaterialTheme.typography.bodyLarge,
                                    color = MaterialTheme.colorScheme.onSurface,
                                )
                                Text(
                                    text = folder.path,
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }
                        }
                    }
                }
            }
        },
        confirmButton = { TextButton(onClick = onAdd) { Text("添加文件夹") } },
        dismissButton = { TextButton(onClick = onDismiss) { Text("完成") } },
    )
}

/**
 * A directory browser.
 *
 * Deliberately not `ACTION_OPEN_DOCUMENT_TREE`: that returns a `content://` tree
 * URI, which the scanner cannot `opendir` or `stat`.  The library stores real
 * paths, so the picker walks real paths -- starting at the shared storage root,
 * which is where music on a phone actually lives.
 *
 * Only directories are listed.  A file list here would be a second, worse track
 * browser.
 */
@Composable
private fun FolderPickerDialog(
    onPick: (String) -> Unit,
    onDismiss: () -> Unit,
    load: suspend (String) -> List<String>,
) {
    var current by remember { mutableStateOf(STORAGE_ROOT) }
    var entries by remember { mutableStateOf<List<String>>(emptyList()) }
    var loading by remember { mutableStateOf(true) }
    var failure by remember { mutableStateOf<String?>(null) }

    LaunchedEffect(current) {
        loading = true
        failure = null
        entries = runCatching { load(current) }
            .onFailure { failure = it.message ?: "这个目录打不开" }
            .getOrDefault(emptyList())
        loading = false
    }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("选择文件夹") },
        text = {
            Column {
                Text(
                    text = current,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
                Spacer(modifier = Modifier.height(8.dp))
                when {
                    loading -> Box(
                        modifier = Modifier.fillMaxWidth().height(120.dp),
                        contentAlignment = Alignment.Center,
                    ) { CircularProgressIndicator(modifier = Modifier.size(20.dp)) }

                    failure != null -> Text(
                        text = failure ?: "",
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.error,
                    )

                    else -> LazyColumn(modifier = Modifier.height(240.dp)) {
                        if (current != STORAGE_ROOT) {
                            item {
                                Row(
                                    modifier = Modifier
                                        .fillMaxWidth()
                                        .clickable { current = current.substringBeforeLast('/', "") }
                                        .padding(vertical = 12.dp),
                                ) {
                                    Text("..", style = MaterialTheme.typography.bodyLarge)
                                }
                            }
                        }
                        items(items = entries) { entry ->
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .clickable { current = entry }
                                    .padding(vertical = 12.dp),
                            ) {
                                Text(
                                    text = entry.substringAfterLast('/'),
                                    style = MaterialTheme.typography.bodyLarge,
                                    color = MaterialTheme.colorScheme.onSurface,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }
                        }
                        if (entries.isEmpty()) {
                            item {
                                Text(
                                    text = "这里没有子文件夹",
                                    style = MaterialTheme.typography.bodyMedium,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    modifier = Modifier.padding(vertical = 12.dp),
                                )
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = { onPick(current) }, enabled = !loading) {
                Text("用这个文件夹")
            }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("取消") } },
    )
}

@Composable
private fun ErrorBanner(message: String, onDismiss: () -> Unit) {
    Card(
        colors = CardDefaults.cardColors(
            containerColor = MaterialTheme.colorScheme.errorContainer,
        ),
        modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 4.dp),
    ) {
        Column(modifier = Modifier.padding(start = 16.dp, top = 8.dp, end = 16.dp)) {
            Text(
                text = message,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onErrorContainer,
            )
            TextButton(onClick = onDismiss) {
                Text("知道了", color = MaterialTheme.colorScheme.onErrorContainer)
            }
        }
    }
}

/**
 * Where the folder picker starts.
 *
 * `/storage/emulated/0` rather than `/sdcard`: the latter is a symlink chain that
 * ends here, and recording the symlinked form would store a path that does not
 * compare equal to the one the scanner reports back for the same directory.
 */
private const val STORAGE_ROOT = "/storage/emulated/0"

/** Rows left below the viewport that trigger the next page. */
private const val PREFETCH_ROWS = 8
