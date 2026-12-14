// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Clear
import androidx.compose.material.icons.filled.DateRange
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material.icons.filled.Favorite
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.filled.Person
import androidx.compose.material.icons.filled.Search
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.musicplayer3.audio.GroupKind
import com.musicplayer3.audio.LibraryGroup
import com.musicplayer3.audio.LibraryTrack
import com.musicplayer3.audio.LibrarySort
import com.musicplayer3.audio.PlayableEntry
import com.musicplayer3.audio.ScanProgress
import com.musicplayer3.audio.TrackQuery
import com.musicplayer3.audio.asPlayable
import com.musicplayer3.audio.compactPlayable
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch

/**
 * The library: a category list, and one screen per category.
 *
 * The library used to be a single track list with a search field on top.  That
 * works for "find this song" and fails at everything else: there was no way to
 * say "show me one artist" or "what did I play last night".  The category list
 * is the index of the questions the library can answer.
 *
 * The layout is borrowed from the reference screenshots behind `docs/AndroidUI.md`
 * §7 -- a large title, rows of a 36 dp tinted disc, a 19 dp glyph and a 16 sp
 * label.  The colours are not borrowed: the reference used a brown palette and
 * this app has one seed colour, so the discs cycle through the three Material
 * roles instead.
 *
 * Everything below the category list is one screen deep at a time, which is what
 * [LibraryViewModel.routes] models: back from an artist's tracks lands on the
 * artist list, not on the category list.
 */
@Composable
fun LibraryScreen(
    vm: LibraryViewModel = viewModel(),
    onPlayEntries: (List<PlayableEntry>, Int) -> Unit,
    onPlayUri: (android.net.Uri) -> Unit,
    modifier: Modifier = Modifier,
) {
    val state by vm.state.collectAsState()
    val route = state.routes.last()
    var showPicker by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()

    // The launcher lives here rather than in the header because the menu that
    // opens it is on the category screen while the track list is what plays the
    // result -- one launcher, one owner.
    val openFile = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) onPlayUri(uri)
    }

    // Only intercept back when there is somewhere to go back to; on the category
    // list the system default (leave the app) is the correct behaviour.
    // Inside the folder hierarchy the levels are the screen's own state, so the
    // system back has to walk them before it walks the route stack.
    val inFolder = route is LibraryRoute.Folders && state.folderPath.isNotEmpty()
    BackHandler(enabled = inFolder || state.routes.size > 1) {
        if (inFolder) vm.folderUp() else vm.goBack()
    }

    Column(modifier = modifier.fillMaxSize()) {
        state.error?.let { ErrorBanner(message = it, onDismiss = vm::dismissError) }

        when (route) {
            LibraryRoute.Home -> {
                CategoryList(
                    state = state,
                    onOpen = vm::navigate,
                    onScan = vm::startScan,
                    onCancelScan = vm::cancelScan,
                    onOpenFile = { openFile.launch(arrayOf("audio/*")) },
                    onAddFolder = { showPicker = true },
                )
            }

            is LibraryRoute.Tracks -> TrackScreen(
                state = state,
                title = route.title,
                onBack = vm::goBack,
                onPlay = { index ->
                    // The queue is the whole category, not the pages read so far.
                    // Scrolling decides what is on screen; it must not decide what
                    // the album plays next, or a 1642-row list stops after 200.
                    // The index is the tapped row's, so the extra rows are read
                    // around it rather than in place of it.
                    val tapped = state.tracks.getOrNull(index)
                    if (tapped == null) {
                        onPlayEntries(state.tracks.map { it.asPlayable() }, index)
                    } else {
                        scope.launch {
                            val all = vm.allTracks()
                            val (entries, start) = compactPlayable(
                                all.map { it.asPlayable() },
                                all.indexOfFirst { it.id == tapped.id },
                            )
                            if (start >= 0) onPlayEntries(entries, start)
                        }
                    }
                },
                onSearch = vm::setSearchText,
                onClearSearch = vm::clearSearch,
                onLoadMore = vm::loadMore,
            )

            is LibraryRoute.Groups -> GroupScreen(
                state = state,
                title = route.title,
                onBack = vm::goBack,
                onOpen = { group ->
                    vm.navigate(
                        LibraryRoute.Tracks(
                            title = group.name,
                            query = when (route.kind) {
                                GroupKind.ARTIST -> TrackQuery.artist(group.id)
                                GroupKind.ALBUM -> TrackQuery.album(group.id)
                                GroupKind.ARTIST_ALBUM ->
                                    TrackQuery.albumOfArtist(group.id, group.detailId)
                                GroupKind.GENRE -> TrackQuery.genre(group.name)
                                GroupKind.YEAR -> TrackQuery.year(group.name.toIntOrNull() ?: 0)
                                else -> TrackQuery.ALL
                            },
                        ),
                    )
                },
            )

            is LibraryRoute.Folders -> FolderHierarchyScreen(
                state = state,
                onBack = vm::goBack,
                // Drilling down stays inside the one route: the level is the
                // screen's own state, not a screen of its own.  Pushing a route
                // per level made back mean two different things -- pop a route,
                // or go up a level -- and the two disagreed.
                onOpenFolder = vm::openFolder,
                onUp = vm::folderUp,
                onPlayFile = { index ->
                    // Tapping one file queues the folder's own files, not the
                    // file and not the subtree: the list shows exactly these
                    // rows, so these rows are what "play this folder" means.  A
                    // subfolder's music is reached by opening the subfolder
                    // first, which is also the only way to see it.
                    val (entries, start) = compactPlayable(
                        state.folderFiles.map { it.asPlayable() },
                        index,
                    )
                    if (start >= 0) onPlayEntries(entries, start)
                },
            )

            LibraryRoute.Playlists -> PlaylistScreen(
                state = state,
                onBack = vm::goBack,
                onOpen = { summary ->
                    vm.navigate(LibraryRoute.PlaylistItems(summary.uid, summary.name))
                },
                onCreate = vm::createPlaylist,
                onDelete = vm::deletePlaylist,
            )

            is LibraryRoute.PlaylistItems -> PlaylistItemsScreen(
                state = state,
                title = route.name,
                onBack = vm::goBack,
                onPlay = { index ->
                    onPlayEntries(state.playlistEntries.map { it.asPlayable() }, index)
                },
            )

            LibraryRoute.Queue -> QueueScreen(
                state = state,
                onBack = vm::goBack,
                onPlay = { index -> onPlayEntries(state.queue.map { it.asPlayable() }, index) },
            )

            LibraryRoute.History -> HistoryScreen(
                state = state,
                onBack = vm::goBack,
                onPlay = { track ->
                    // `mapNotNull { it.track }` would keep rows the library still
                    // knows about but whose file is gone, and every such row ahead
                    // of the tapped one shifts the start index by one.  The queue
                    // built here has to contain exactly the rows that are
                    // playable, in the order they appear.
                    val playable = state.historyRows.filter { it.playable }.mapNotNull { it.track }
                    val index = playable.indexOfFirst { it.id == track.id }
                    if (index >= 0) onPlayEntries(playable.map { it.asPlayable() }, index)
                },
            )
        }
    }

    if (showPicker) {
        FolderPickerDialog(
            onPick = { path ->
                showPicker = false
                vm.addFolder(path)
            },
            onDismiss = { showPicker = false },
            load = vm::directories,
        )
    }
}

// --- Category list -------------------------------------------------------

/**
 * One row of the category list, before its tint is resolved.
 *
 * Built from [LibraryRoute] rather than being a parallel list of strings so the
 * label on screen and the screen it opens cannot drift apart.
 */
private data class CategoryRowModel(
    val label: String,
    val icon: ImageVector,
    val route: LibraryRoute,
)

/**
 * The eleven ways into the library.
 *
 * Order is the order of the questions: where the files are, then the tags, then
 * the user's own lists.  Icons come from `material-icons-core` where one exists
 * (a person for artists, a calendar for years, a heart for ratings) and from
 * `Glyphs.kt` otherwise -- the core set is 49 icons and has no folder, album or
 * playlist shape.
 */
@Composable
private fun CategoryList(
    state: LibraryUiState,
    onOpen: (LibraryRoute) -> Unit,
    onScan: () -> Unit,
    onCancelScan: () -> Unit,
    onOpenFile: () -> Unit,
    onAddFolder: () -> Unit,
) {
    val rows = listOf(
        CategoryRowModel("文件层次结构", FolderGlyph, LibraryRoute.Folders()),
        CategoryRowModel("标题", TitleGlyph, LibraryRoute.Tracks("标题", TrackQuery.ALL)),
        CategoryRowModel("艺术家", Icons.Filled.Person, LibraryRoute.Groups("艺术家", GroupKind.ARTIST)),
        CategoryRowModel("专辑", AlbumGlyph, LibraryRoute.Groups("专辑", GroupKind.ALBUM)),
        CategoryRowModel(
            "艺术家专辑",
            ArtistAlbumGlyph,
            LibraryRoute.Groups("艺术家专辑", GroupKind.ARTIST_ALBUM),
        ),
        CategoryRowModel("流派", GenreGlyph, LibraryRoute.Groups("流派", GroupKind.GENRE)),
        CategoryRowModel("年代", Icons.Filled.DateRange, LibraryRoute.Groups("年代", GroupKind.YEAR)),
        CategoryRowModel("评分", Icons.Filled.Favorite, LibraryRoute.Tracks("评分", TrackQuery.rated())),
        CategoryRowModel("播放列表", PlaylistGlyph, LibraryRoute.Playlists),
        CategoryRowModel("播放队列", QueueGlyph, LibraryRoute.Queue),
        CategoryRowModel("播放历史", HistoryGlyph, LibraryRoute.History),
    )

    // Three Material roles cycled rather than one accent for everything: eleven
    // identical discs would be a wall of the same colour, and a per-row palette
    // would be eleven colours nobody chose.  Three is the number of roles the
    // theme actually defines.
    val tints = listOf(
        MaterialTheme.colorScheme.primary,
        MaterialTheme.colorScheme.secondary,
        MaterialTheme.colorScheme.tertiary,
    )

    Column(modifier = Modifier.fillMaxSize()) {
        HeaderRow(title = "曲库") {
            OverflowDisc(
                scanning = state.scanning,
                onScan = onScan,
                onCancelScan = onCancelScan,
                onOpenFile = onOpenFile,
                onManageFolders = { onOpen(LibraryRoute.Folders()) },
            )
        }

        state.scan?.takeIf { it.running }?.let { ScanBar(it) }

        if (!state.hasFolders) {
            EmptyLibrary(
                hasFolders = false,
                scanning = state.scanning,
                lastScan = state.lastScan,
                onAddFolder = onAddFolder,
            )
            return@Column
        }

        LazyColumn(modifier = Modifier.fillMaxSize()) {
            items(rows) { row ->
                CategoryRow(
                    label = row.label,
                    icon = row.icon,
                    tint = tints[rows.indexOf(row) % tints.size],
                    onClick = { onOpen(row.route) },
                )
            }
        }
    }
}

/**
 * A 36 dp tinted disc, a 19 dp glyph and a 16 sp label, 52 dp apart.
 *
 * The measurements are the reference's (§7 of `docs/AndroidUI.md`): the row is
 * 36 dp of disc plus 8 dp of padding above and below, which lands on the
 * measured 52 dp rhythm.  The disc is a 26 % wash of its own colour with a
 * 1.5 dp ring, not a solid fill -- a solid 36 dp disc at this size reads as a
 * button.
 */
@Composable
private fun CategoryRow(
    label: String,
    icon: ImageVector,
    tint: Color,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick)
            .padding(horizontal = 24.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(
            modifier = Modifier
                .size(36.dp)
                .clip(CircleShape)
                .background(tint.copy(alpha = 0.26f))
                .border(1.5.dp, tint, CircleShape),
            contentAlignment = Alignment.Center,
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = tint,
                modifier = Modifier.size(19.dp),
            )
        }
        Spacer(Modifier.width(20.dp))
        Text(
            text = label,
            style = MaterialTheme.typography.titleMedium.copy(fontSize = 16.sp),
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

// --- Shared chrome -------------------------------------------------------

/**
 * The title row every library screen shares.
 *
 * A back arrow replaces the title's left edge on a drill-down screen, per the
 * reference: the title is what you are looking at, so it moves aside rather than
 * being pushed down by a separate navigation bar.
 */
@Composable
private fun HeaderRow(
    title: String,
    onBack: (() -> Unit)? = null,
    subtitle: String? = null,
    actions: @Composable () -> Unit = {},
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(start = if (onBack == null) 24.dp else 12.dp, end = 20.dp, top = 24.dp, bottom = 18.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (onBack != null) {
            // 44 dp of touch target around a 22 dp glyph: the arrow is the only
            // way back on a phone with gesture navigation turned off.
            IconButton(onClick = onBack, modifier = Modifier.size(44.dp)) {
                Icon(
                    imageVector = BackGlyph,
                    contentDescription = "返回",
                    tint = MaterialTheme.colorScheme.onSurface,
                    modifier = Modifier.size(22.dp),
                )
            }
            Spacer(Modifier.width(4.dp))
        }
        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = title,
                style = MaterialTheme.typography.headlineMedium.copy(
                    fontSize = 22.sp,
                    fontWeight = FontWeight.Bold,
                ),
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            if (subtitle != null) {
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
        actions()
    }
}

/**
 * The 38 dp disc that holds the library's overflow menu.
 *
 * Scanning lives in here rather than in a button of its own: it is a thing you
 * do twice a week, and a permanent button next to a permanent title spends the
 * most valuable row on the screen on the rarest action.
 */
@Composable
private fun OverflowDisc(
    scanning: Boolean,
    onScan: () -> Unit,
    onCancelScan: () -> Unit,
    onOpenFile: () -> Unit,
    onManageFolders: () -> Unit,
) {
    var expanded by remember { mutableStateOf(false) }
    Box {
        Box(
            modifier = Modifier
                .size(38.dp)
                .clip(CircleShape)
                .background(MaterialTheme.colorScheme.surfaceContainerHigh)
                .clickable { expanded = true },
            contentAlignment = Alignment.Center,
        ) {
            Icon(
                imageVector = Icons.Filled.MoreVert,
                contentDescription = "更多",
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.size(20.dp),
            )
        }
        DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
            DropdownMenuItem(
                text = { Text(if (scanning) "停止扫描" else "扫描曲库") },
                onClick = {
                    expanded = false
                    if (scanning) onCancelScan() else onScan()
                },
            )
            DropdownMenuItem(
                text = { Text("打开单个文件") },
                onClick = {
                    expanded = false
                    onOpenFile()
                },
            )
            DropdownMenuItem(
                text = { Text("曲库文件夹") },
                onClick = {
                    expanded = false
                    onManageFolders()
                },
            )
        }
    }
}

/**
 * A text row with an optional second line and a trailing label.
 *
 * Used by every list that is not a category list or a track list: artists,
 * albums, genres, years, playlists, the queue and history.  One row shape for
 * all of them because the difference between an album row and a playlist row is
 * what the trailing text says, not how it is drawn.
 */
@Composable
private fun SimpleRow(
    title: String,
    subtitle: String? = null,
    trailing: String? = null,
    enabled: Boolean = true,
    onClick: (() -> Unit)? = null,
    trailingContent: @Composable (() -> Unit)? = null,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .then(if (onClick != null && enabled) Modifier.clickable(onClick = onClick) else Modifier)
            .padding(horizontal = 24.dp, vertical = 7.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = title,
                style = MaterialTheme.typography.bodyMedium,
                color = if (enabled) {
                    MaterialTheme.colorScheme.onSurface
                } else {
                    MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f)
                },
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            if (!subtitle.isNullOrBlank()) {
                // Dimming only the title was the second half of the "deleted
                // tracks are not greyed out" report: a row whose second line
                // stayed at full contrast does not read as disabled no matter
                // what the first line does.  Every line follows `enabled`.
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = if (enabled) {
                        MaterialTheme.colorScheme.onSurfaceVariant
                    } else {
                        MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.4f)
                    },
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
        if (trailingContent != null) {
            trailingContent()
        } else if (!trailing.isNullOrBlank()) {
            Text(
                text = trailing,
                style = MaterialTheme.typography.bodySmall,
                color = if (enabled) {
                    MaterialTheme.colorScheme.onSurfaceVariant
                } else {
                    MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.4f)
                },
            )
        }
    }
}

// --- Drill-down screens --------------------------------------------------

/**
 * One flat list of tracks, filtered by the category and by the search field.
 *
 * This is the only screen with a search box: search is a predicate on a list,
 * and the category screen has no list to narrow.
 */
@Composable
private fun TrackScreen(
    state: LibraryUiState,
    title: String,
    onBack: () -> Unit,
    onPlay: (Int) -> Unit,
    onSearch: (String) -> Unit,
    onClearSearch: () -> Unit,
    onLoadMore: () -> Unit,
) {
    val listState = rememberLazyListState()

    LaunchedEffect(listState, state.tracks.size, state.total) {
        snapshotFlow { listState.layoutInfo }
            .map { info ->
                val last = info.visibleItemsInfo.lastOrNull()?.index ?: return@map false
                last >= info.totalItemsCount - PREFETCH_ROWS
            }
            .distinctUntilChanged()
            .collect { nearEnd -> if (nearEnd) onLoadMore() }
    }

    Column(modifier = Modifier.fillMaxSize()) {
        HeaderRow(
            title = title,
            onBack = onBack,
            // The count is a property of the category, not of how far the list
            // has been scrolled, so it says "1642 首" and never "200 / 1642 首".
            // The second form described an implementation detail of paging that
            // the reader has no use for -- and, read as a fraction, it looked like
            // the list was 12% loaded and about to stop.
            subtitle = if (state.total > 0) "${state.total} 首" else null,
        )

        OutlinedTextField(
            value = state.searchText,
            onValueChange = onSearch,
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 24.dp, end = 20.dp, bottom = 8.dp),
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

        when {
            state.loading -> LoadingBox()
            state.tracks.isEmpty() -> EmptyTrackList(state)
            else -> TrackList(state, listState, onPlay, onLoadMore)
        }
    }
}

/**
 * A list of groups: artists, albums, artist-album pairs, genres, years.
 *
 * The subtitle carries whatever distinguishes two rows with the same name -- the
 * album artist for an album, the artist for an artist-album pair.  Two albums
 * called "Greatest Hits" are otherwise indistinguishable rows.
 */
@Composable
private fun GroupScreen(
    state: LibraryUiState,
    title: String,
    onBack: () -> Unit,
    onOpen: (LibraryGroup) -> Unit,
) {
    Column(modifier = Modifier.fillMaxSize()) {
        HeaderRow(
            title = title,
            onBack = onBack,
            subtitle = if (state.groups.isNotEmpty()) "${state.groups.size} 项" else null,
        )
        when {
            state.groupsLoading -> LoadingBox()
            state.groups.isEmpty() -> EmptyHint("这里还没有内容，先扫描曲库。")
            else -> LazyColumn(modifier = Modifier.fillMaxSize()) {
                // The key has to be unique *within this list*, and the row id is
                // not: genre and year lists group on a text column, so
                // `LibraryStore::load_groups` selects a literal 0 as the id and
                // leaves detail_id 0 too.  Keying on the pair crashed the screen
                // with "Key \"(0, 0)\" was already used" the moment a second row
                // existed.  The name is what actually identifies a group in every
                // kind, so it belongs in the key.
                items(state.groups, key = { "${it.id}/${it.detailId}/${it.name}" }) { group ->
                    SimpleRow(
                        title = group.name.ifBlank { "（未命名）" },
                        subtitle = group.detail.takeIf { it.isNotBlank() },
                        trailing = "${group.trackCount} 首",
                        onClick = { onOpen(group) },
                    )
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }
            }
        }
    }
}

/**
 * The folder hierarchy: one level at a time, from the library's own folders down.
 *
 * ## Where the rows come from
 *
 * From `track_files`, through the scanner -- never from the disk.  Every row on
 * this screen is music the library has already indexed, which is what makes it a
 * view of the collection rather than a file manager: a folder the user has not
 * added is not here, and a folder that has been added shows the same music the
 * rest of the app shows, with the same titles, durations and ratings.
 *
 * ## What a folder row promises
 *
 * The count and the clock on a folder row cover its whole subtree: a row saying
 * "924 首" opens on 924 tracks, some of them one level further down.  That is the
 * number a folder listing is read for ("is my music in there?"), and a row whose
 * number disagreed with the list it opened would be worse than no number.  A
 * root the user just checked therefore still appears, with "0 首", rather than
 * disappearing until a scan catches up: an invisible checkbox reads as broken.
 *
 * ## Why the file rows are the direct files
 *
 * The list is one level.  A subfolder is opened, not flattened into its parent,
 * so the music visible on this screen is the music that plays when a row here is
 * tapped.  Flattening instead would make "play this folder" quietly mean
 * "play everything below it", which the list itself would contradict.
 */
@Composable
private fun FolderHierarchyScreen(
    state: LibraryUiState,
    onBack: () -> Unit,
    onOpenFolder: (String) -> Unit,
    onUp: () -> Unit,
    onPlayFile: (Int) -> Unit,
) {
    val path = state.folderPath
    val atTop = path.isEmpty()
    Column(modifier = Modifier.fillMaxSize()) {
        HeaderRow(
            // One fixed title: the screen is "the folder hierarchy", and the
            // level being shown is what the rows say, not the title.  A title
            // that turns into the folder's name makes the screen look like a
            // different screen on every step down.
            title = "文件层次结构",
            // Back always means one level up; at the top it means leaving.
            onBack = if (atTop) onBack else onUp,
        )

        val roots = state.folderRoots.map { it.path }
        when {
            state.folderLoading -> LoadingBox()
            atTop && state.folderRows.isEmpty() -> EmptyHint("还没有勾选任何曲库文件夹。")
            !atTop && state.folderRows.isEmpty() && state.folderFiles.isEmpty() ->
                EmptyHint("这个文件夹里没有音乐。")
            else -> LazyColumn(modifier = Modifier.fillMaxSize()) {
                items(state.folderRows, key = { "folder:" + it.path }) { row ->
                    SimpleRow(
                        title = row.name,
                        // A root has nothing above it inside the library, so it
                        // has no location to state; only the levels below do.
                        subtitle = if (atTop) null else folderLocation(row.path, roots),
                        trailing = folderTotals(row.trackCount, row.durationMs),
                        onClick = { onOpenFolder(row.path) },
                    )
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }
                itemsIndexed(state.folderFiles, key = { _, track -> "file:" + track.path }) { index, track ->
                    TrackRow(track = track, onPlay = { onPlayFile(index) })
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }
            }
        }
    }
}

/**
 * `202 首 | 13:05:00`, the right-hand side of a folder row.
 *
 * One string rather than two labels so the two numbers keep their order when
 * the font grows: they are read as one fact ("how much music"), not as two.
 * A folder with nothing below it drops the clock instead of printing `0:00:00`,
 * which reads as an error rather than as an empty folder.
 */
private fun folderTotals(trackCount: Int, durationMs: Long): String =
    if (trackCount <= 0) "0 首" else "$trackCount 首 | ${formatTotalClock(durationMs)}"

/**
 * Where a folder sits, relative to the library folder the user came in through.
 *
 * The absolute path is the same prefix for every row on the phone, so the part
 * that answers "where am I" is what is left after it: `新` under `Chinese_etc`
 * under `Music` reads as "Music / Chinese_etc".  Stated on the row rather than in
 * a breadcrumb above the list because two folders one level apart can share a
 * name, and the row is where the ambiguity is resolved.
 */
private fun folderLocation(path: String, roots: List<String>): String? {
    val root = roots.filter { path == it || path.startsWith("$it/") }
        .maxByOrNull { it.length } ?: return null
    val base = root.substringBeforeLast('/', "")
    if (base.isEmpty()) return null
    val parent = path.substringBeforeLast('/', "")
    if (parent.length < base.length) return null
    val rest = parent.removePrefix(base).trim('/')
    if (rest.isEmpty()) return null
    return rest.split('/').filter { it.isNotEmpty() }.joinToString(" / ")
}

/** Saved playlists, with creation and deletion. */
@Composable
private fun PlaylistScreen(
    state: LibraryUiState,
    onBack: () -> Unit,
    onOpen: (com.musicplayer3.audio.PlaylistSummary) -> Unit,
    onCreate: (String) -> Unit,
    onDelete: (String) -> Unit,
) {
    var creating by remember { mutableStateOf(false) }
    var pendingDelete by remember { mutableStateOf<com.musicplayer3.audio.PlaylistSummary?>(null) }

    Column(modifier = Modifier.fillMaxSize()) {
        HeaderRow(
            title = "播放列表",
            onBack = onBack,
            subtitle = if (state.playlists.isNotEmpty()) "${state.playlists.size} 个" else null,
            actions = {
                TextButton(onClick = { creating = true }) { Text("新建") }
            },
        )
        when {
            state.sideListLoading -> LoadingBox()
            state.playlists.isEmpty() -> EmptyHint("还没有播放列表。")
            else -> LazyColumn(modifier = Modifier.fillMaxSize()) {
                items(state.playlists, key = { it.uid }) { playlist ->
                    SimpleRow(
                        title = playlist.name,
                        trailing = playlist.countText,
                        onClick = { onOpen(playlist) },
                        trailingContent = {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Text(
                                    text = playlist.countText,
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                                IconButton(onClick = { pendingDelete = playlist }) {
                                    Icon(
                                        imageVector = Icons.Filled.Delete,
                                        contentDescription = "删除",
                                        tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                        modifier = Modifier.size(18.dp),
                                    )
                                }
                            }
                        },
                    )
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }
            }
        }
    }

    if (creating) {
        var name by remember { mutableStateOf("") }
        AlertDialog(
            onDismissRequest = { creating = false },
            title = { Text("新建播放列表") },
            text = {
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it },
                    singleLine = true,
                    placeholder = { Text("名称") },
                )
            },
            confirmButton = {
                TextButton(
                    onClick = {
                        creating = false
                        onCreate(name)
                    },
                    enabled = name.isNotBlank(),
                ) { Text("创建") }
            },
            dismissButton = {
                TextButton(onClick = { creating = false }) { Text("取消") }
            },
        )
    }

    pendingDelete?.let { playlist ->
        AlertDialog(
            onDismissRequest = { pendingDelete = null },
            title = { Text("删除播放列表") },
            text = { Text("「${playlist.name}」会被删除，曲库里的曲目不受影响。") },
            confirmButton = {
                TextButton(
                    onClick = {
                        pendingDelete = null
                        onDelete(playlist.uid)
                    },
                ) { Text("删除") }
            },
            dismissButton = {
                TextButton(onClick = { pendingDelete = null }) { Text("取消") }
            },
        )
    }
}

/** The tracks of one playlist. */
@Composable
private fun PlaylistItemsScreen(
    state: LibraryUiState,
    title: String,
    onBack: () -> Unit,
    onPlay: (Int) -> Unit,
) {
    Column(modifier = Modifier.fillMaxSize()) {
        HeaderRow(
            title = title,
            onBack = onBack,
            subtitle = if (state.playlistEntries.isNotEmpty()) {
                "${state.playlistEntries.size} 首"
            } else {
                null
            },
        )
        when {
            state.sideListLoading -> LoadingBox()
            state.playlistEntries.isEmpty() -> EmptyHint("这个播放列表还是空的。")
            else -> LazyColumn(modifier = Modifier.fillMaxSize()) {
                itemsIndexed(state.playlistEntries, key = { _, entry -> entry.itemUid }) { index, entry ->
                    SimpleRow(
                        title = entry.displayTitle,
                        subtitle = listOf(entry.artist, entry.album)
                            .filter { it.isNotBlank() }
                            .joinToString(" · ")
                            .takeIf { it.isNotBlank() },
                        trailing = entry.durationText,
                        enabled = entry.playable,
                        onClick = if (entry.playable) {
                            { onPlay(index) }
                        } else {
                            null
                        },
                    )
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }
            }
        }
    }
}

/** The saved play queue. */
@Composable
private fun QueueScreen(
    state: LibraryUiState,
    onBack: () -> Unit,
    onPlay: (Int) -> Unit,
) {
    Column(modifier = Modifier.fillMaxSize()) {
        HeaderRow(
            title = "播放队列",
            onBack = onBack,
            subtitle = if (state.queue.isNotEmpty()) "${state.queue.size} 首" else null,
        )
        when {
            state.sideListLoading -> LoadingBox()
            state.queue.isEmpty() -> EmptyHint("队列是空的。")
            else -> LazyColumn(modifier = Modifier.fillMaxSize()) {
                itemsIndexed(state.queue, key = { _, entry -> entry.uid }) { index, entry ->
                    SimpleRow(
                        title = entry.displayTitle,
                        subtitle = listOf(entry.artist, entry.album)
                            .filter { it.isNotBlank() }
                            .joinToString(" · ")
                            .takeIf { it.isNotBlank() },
                        trailing = entry.durationText,
                        enabled = entry.playable,
                        onClick = if (entry.playable) {
                            { onPlay(index) }
                        } else {
                            null
                        },
                    )
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }
            }
        }
    }
}

/**
 * The newest plays.
 *
 * Rows whose track is no longer in the library stay in the list, dimmed: the
 * history is a record of what was listened to, and a record that quietly drops
 * entries is not a record.  They just cannot be tapped.
 */
@Composable
private fun HistoryScreen(
    state: LibraryUiState,
    onBack: () -> Unit,
    onPlay: (LibraryTrack) -> Unit,
) {
    Column(modifier = Modifier.fillMaxSize()) {
        HeaderRow(
            title = "播放历史",
            onBack = onBack,
            subtitle = if (state.historyRows.isNotEmpty()) "${state.historyRows.size} 条" else null,
        )
        when {
            state.sideListLoading -> LoadingBox()
            state.historyRows.isEmpty() -> EmptyHint("还没有播放记录。")
            else -> LazyColumn(modifier = Modifier.fillMaxSize()) {
                items(state.historyRows, key = { it.entry.uid }) { row ->
                    SimpleRow(
                        title = row.track?.title?.ifBlank { row.entry.displayTitle }
                            ?: row.entry.displayTitle,
                        subtitle = listOfNotNull(
                            row.track?.artist?.takeIf { it.isNotBlank() } ?: row.entry.artist
                                .takeIf { it.isNotBlank() },
                            formatHistoryTime(row.entry.playedAtMs).takeIf { it.isNotBlank() },
                        ).joinToString(" · ").takeIf { it.isNotBlank() },
                        enabled = row.playable,
                        onClick = if (row.playable && row.track != null) {
                            { onPlay(row.track) }
                        } else {
                            null
                        },
                    )
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }
            }
        }
    }
}

// --- Track list ----------------------------------------------------------

@Composable
private fun TrackList(
    state: LibraryUiState,
    listState: androidx.compose.foundation.lazy.LazyListState,
    onPlay: (Int) -> Unit,
    onLoadMore: () -> Unit,
) {
    // The rating column belongs to the screen that sorted by it, and the sort is
    // the one thing the query carries that says so: there is no separate "this is
    // the rating list" flag, and adding one would be a second source of truth for
    // a fact the query already holds.
    val showRating = state.query.sort == LibrarySort.RATING
    LazyColumn(state = listState, modifier = Modifier.fillMaxSize()) {
        // Indexed rather than `state.tracks.indexOf(track)`: indexOf is a linear
        // scan, so the list cost O(n^2) and recomputed it for every row on every
        // recomposition -- 1482 tracks meant roughly a million identity compares
        // per scroll frame.  `itemsIndexed` hands the index over for free.
        itemsIndexed(items = state.tracks, key = { _, track -> track.id }) { index, track ->
            TrackRow(
                track = track,
                showRating = showRating,
                onPlay = { onPlay(index) },
            )
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
        }
        if (state.loadingMore) {
            item {
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(16.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    CircularProgressIndicator(modifier = Modifier.size(20.dp))
                }
            }
        } else if (state.tracks.size >= state.total && state.tracks.isNotEmpty()) {
            item {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(16.dp),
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
 * No trailing play button: the whole row plays, and a 40 dp button inside a 56 dp
 * row is two nearly identical targets where the smaller one is always the one
 * missed.
 *
 * [showRating] puts the score in front of the duration.  It is on for the rating
 * screen, where the number *is* the reason the row is in the list -- sorting by a
 * field the list does not show leaves the user taking the order on faith.  It is
 * off elsewhere, where a column of mostly zeros would just be noise.
 */
@Composable
private fun TrackRow(track: LibraryTrack, showRating: Boolean = false, onPlay: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onPlay)
            .padding(horizontal = 24.dp, vertical = 7.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = track.title.ifBlank { track.path.substringAfterLast('/') },
                style = MaterialTheme.typography.bodyMedium,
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
        if (showRating) {
            // A number, not five stars: at a glance a filled/empty star row is a
            // shape to be counted, and the whole point of a rating list is that
            // the values can be compared down the column.
            Text(
                text = if (track.rating > 0) track.rating.toString() else "—",
                style = MaterialTheme.typography.bodyMedium,
                color = if (track.rating > 0) {
                    MaterialTheme.colorScheme.primary
                } else {
                    MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f)
                },
                // Fixed width so the durations below line up whether the score is
                // one digit or two.
                modifier = Modifier.widthIn(min = 20.dp),
                textAlign = TextAlign.End,
            )
        }
        Text(
            text = track.durationText,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

// --- States --------------------------------------------------------------

@Composable
private fun ScanBar(progress: ScanProgress) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 24.dp, vertical = 4.dp),
    ) {
        Text(
            text = scanLabel(progress),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        Spacer(Modifier.height(4.dp))
        val fraction = progress.fraction
        if (fraction == null) {
            LinearProgressIndicator(
                modifier = Modifier
                    .fillMaxWidth()
                    .height(2.dp),
            )
        } else {
            LinearProgressIndicator(
                progress = { fraction },
                modifier = Modifier
                    .fillMaxWidth()
                    .height(2.dp),
            )
        }
    }
}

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
private fun EmptyHint(text: String) {
    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(horizontal = 24.dp),
        verticalArrangement = Arrangement.Center,
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Text(
            text = text,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

@Composable
private fun EmptyTrackList(state: LibraryUiState) {
    EmptyHint(
        when {
            state.searchText.isNotBlank() -> "没有找到匹配「${state.searchText}」的曲目。"
            state.lastScan != null && state.lastScan.filesSeen == 0L -> "这些文件夹里没有找到音频文件。"
            state.lastScan != null ->
                "扫描了 ${state.lastScan.filesSeen} 个文件，新增 ${state.lastScan.newFiles} 首。"
            else -> "这里还没有曲目。"
        },
    )
}

@Composable
private fun EmptyLibrary(
    hasFolders: Boolean,
    scanning: Boolean,
    lastScan: com.musicplayer3.audio.ScanResult?,
    onAddFolder: () -> Unit,
) {
    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(horizontal = 24.dp),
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
        Spacer(Modifier.height(8.dp))
        Text(
            text = when {
                !hasFolders -> "选一个放音乐的文件夹，扫描后曲目会出现在这里。"
                scanning -> "扫描完成后这个列表会自己刷新。"
                lastScan != null && lastScan.filesSeen == 0L -> "这些文件夹里没有找到音频文件。"
                lastScan != null -> "扫描了 ${lastScan.filesSeen} 个文件，新增 ${lastScan.newFiles} 首。"
                else -> "点右上角的菜单扫描一遍文件夹。"
            },
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        if (!hasFolders) {
            Spacer(Modifier.height(16.dp))
            TextButton(onClick = onAddFolder) { Text("添加文件夹") }
        }
    }
}

@Composable
private fun ErrorBanner(message: String, onDismiss: () -> Unit) {
    androidx.compose.material3.Card(
        colors = androidx.compose.material3.CardDefaults.cardColors(
            containerColor = MaterialTheme.colorScheme.errorContainer,
        ),
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 16.dp, vertical = 4.dp),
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

// --- Folder picker -------------------------------------------------------

/**
 * Walks the shared storage one directory at a time.
 *
 * Not `ACTION_OPEN_DOCUMENT_TREE`: the scanner enumerates with `opendir` and
 * `stat` on real absolute paths, and SAF hands back a `content://` tree URI that
 * none of that code can open.  The picker therefore has to produce a path, which
 * means it has to be a directory browser of our own.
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
                Spacer(Modifier.height(8.dp))
                when {
                    loading -> Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(120.dp),
                        contentAlignment = Alignment.Center,
                    ) { CircularProgressIndicator(modifier = Modifier.size(20.dp)) }

                    failure != null -> Text(
                        text = failure!!,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.error,
                    )

                    else -> LazyColumn(modifier = Modifier.heightIn(max = 240.dp)) {
                        if (current != STORAGE_ROOT) {
                            item {
                                Row(
                                    modifier = Modifier
                                        .fillMaxWidth()
                                        .clickable {
                                            current = current.substringBeforeLast('/', "")
                                        }
                                        .padding(vertical = 12.dp),
                                ) { Text("..", style = MaterialTheme.typography.bodyLarge) }
                            }
                        }
                        items(entries) { entry ->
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

/**
 * Where the browser starts.
 *
 * `/storage/emulated/0` rather than `/sdcard`: the latter is a symlink chain, and
 * a path recorded in its symlinked form does not compare equal to the same
 * directory as the scanner reports it.
 */
private const val STORAGE_ROOT = "/storage/emulated/0"

/** Rows from the end at which the next page is fetched. */
private const val PREFETCH_ROWS = 8
