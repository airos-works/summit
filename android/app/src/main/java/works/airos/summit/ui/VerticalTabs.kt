package works.airos.summit.ui

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.draggable
import androidx.compose.foundation.gestures.rememberDraggableState
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.PlainTooltip
import androidx.compose.material3.Text
import androidx.compose.material3.TooltipAnchorPosition
import androidx.compose.material3.TooltipBox
import androidx.compose.material3.TooltipDefaults
import androidx.compose.material3.rememberTooltipState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.onPlaced
import androidx.compose.ui.layout.positionInParent
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.round
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import kotlin.math.roundToInt
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

// The vertical tabs' widths, in dp (the profile's logical pixels, Profile::verticalTabsWidth).
private val CollapsedContent = 56.dp
private val HandleWidth = 16.dp
private val MinExpanded = 150.dp
private val MaxExpanded = 480.dp
private val CollapseBelow = 120.dp
private val TileMinWidth = 52.dp
private val TileHeight = 44.dp
private val TabRowHeight = 48.dp

/** Where a dragged tab is drawn: under the finger, over the others. */
@Composable
private fun Modifier.lifted(reorder: TabReorder, tab: Tab, corner: Dp): Modifier =
  if (reorder.tab !== tab) this
  else this.zIndex(1f).offset { reorder.offset.round() }.shadow(6.dp, RoundedCornerShape(corner))
    .background(MaterialTheme.colorScheme.surfaceContainerHigh)

/**
 * Wide windows' vertical tabs, laid out as on air/OS and Linux: a fixed header (sidebar toggle, New tab, All tabs),
 * then, scrolling together, the pinned tabs as a grid of icon tiles, the Bookmarks Bar's bookmarks (when the
 * bookmarks bar preference is on: Android has no horizontal bar, so this is where they show), a divider and the
 * other tabs. Dragging the inner edge resizes it; under [CollapseBelow] it collapses to icons, and dragging a
 * collapsed sidebar past it expands it again. The width is saved when a drag ends ([onWidth], dp).
 */
@Composable
internal fun VerticalTabs(
  browser: Browser,
  windowWidth: Dp,
  collapsed: Boolean,
  savedWidth: Int,
  showBookmarks: Boolean,
  onCollapsed: (Boolean) -> Unit,
  onWidth: (Int) -> Unit,
) {
  // The page keeps at least half the window.
  val widest = minOf(MaxExpanded, windowWidth * 0.5f).coerceAtLeast(MinExpanded)
  val expanded = if (savedWidth > 0) savedWidth.dp.coerceIn(MinExpanded, widest) else (windowWidth * 0.26f).coerceIn(168.dp, 240.dp)
  // While the edge is dragged: the width asked for, before the limits.
  var dragged by remember { mutableStateOf<Dp?>(null) }
  val narrow = dragged?.let { it < CollapseBelow } ?: collapsed
  val width = when {
    narrow -> CollapsedContent + HandleWidth
    else -> dragged?.coerceIn(MinExpanded, widest) ?: expanded
  }
  Row(Modifier.width(width).fillMaxHeight().background(MaterialTheme.colorScheme.surfaceContainer)) {
    Column(Modifier.weight(1f).fillMaxHeight()) {
      SidebarHeader(browser, narrow) { onCollapsed(!collapsed) }
      SidebarContent(browser, narrow, showBookmarks)
    }
    ResizeHandle(
      dragging = dragged != null,
      onStart = { dragged = width },
      onDrag = { dragged = (dragged ?: width) + it },
      onEnd = {
        val asked = dragged
        dragged = null
        if (asked != null) {
          if (asked < CollapseBelow) onCollapsed(true)
          else {
            onWidth(asked.coerceIn(MinExpanded, widest).value.roundToInt())
            if (collapsed) onCollapsed(false)
          }
        }
      },
    )
  }
}

@Composable
private fun SidebarHeader(browser: Browser, narrow: Boolean, toggle: () -> Unit) {
  val selected = browser.selected
  val toggleLabel = if (narrow) "Expand sidebar" else "Collapse sidebar"
  val newTab = { browser.newTab(private = selected?.private == true, tor = selected?.tor == true); Unit }
  if (narrow) {
    Column(Modifier.fillMaxWidth().padding(vertical = 4.dp), horizontalAlignment = Alignment.CenterHorizontally) {
      SidebarButton(SummitIcons.Sidebar, toggleLabel, toggle)
      SidebarButton(SummitIcons.Add, "New tab", newTab)
      AllTabsButton(browser)
    }
  } else {
    Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp, vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      SidebarButton(SummitIcons.Sidebar, toggleLabel, toggle)
      Spacer(Modifier.weight(1f))
      SidebarButton(SummitIcons.Add, "New tab", newTab)
      AllTabsButton(browser)
    }
  }
}

/** A flat icon button with its name as a tooltip (long press), as Material 3 has for icon-only buttons. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun SidebarButton(icon: ImageVector, label: String, onClick: () -> Unit) {
  TooltipBox(
    positionProvider = TooltipDefaults.rememberTooltipPositionProvider(TooltipAnchorPosition.Below),
    tooltip = { PlainTooltip { Text(label) } },
    state = rememberTooltipState(),
  ) {
    IconButton(onClick = onClick) { Icon(icon, contentDescription = label, modifier = Modifier.size(22.dp)) }
  }
}

/** List All Tabs: a menu of every tab in this window (regular or private). */
@Composable
private fun AllTabsButton(browser: Browser) {
  var open by remember { mutableStateOf(false) }
  Box {
    SidebarButton(SummitIcons.ChevronDown, "All tabs") { open = true }
    DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
      val selected = browser.selected
      val tabs = browser.windowTabs.filter { it.private == (selected?.private == true) }
      for ((index, tab) in tabs.withIndex()) {
        val current = tab === selected
        DropdownMenuItem(
          text = {
            Text(tab.displayTitle, maxLines = 1, overflow = TextOverflow.Ellipsis,
              fontWeight = if (current) FontWeight.Bold else null)
          },
          leadingIcon = { TabGlyph(tab, (index + 1).toString()) },
          trailingIcon = if (tab.capture != 0) ({ CaptureMark(tab, Modifier.size(16.dp)) }) else if (tab.playingAudio) ({ Icon(SummitIcons.Audio, "Playing audio", Modifier.size(16.dp)) }) else null,
          onClick = {
            open = false
            browser.select(tab)
          },
          modifier = if (current) Modifier.background(MaterialTheme.colorScheme.secondaryContainer) else Modifier,
        )
      }
    }
  }
}

@Composable
private fun ColumnScope.SidebarContent(browser: Browser, narrow: Boolean, showBookmarks: Boolean) {
  val selected = browser.selected
  val tabs = browser.windowTabs.filter { it.private == (selected?.private == true) }
  val pinned = tabs.filter { it.pinned }
  val bar = remember(browser.bookmarksVersion, showBookmarks) {
    if (showBookmarks) runCatching { SummitCore.barBookmarks() }.getOrDefault(emptyList()) else emptyList()
  }
  val scroll = rememberScrollState()
  // Dragging a tab (after a long press) moves it, the pinned tiles among themselves and the others below.
  val reorder = rememberTabReorder(browser)
  val rowHeight = with(LocalDensity.current) { TabRowHeight.toPx() }
  var rowsTop by remember { mutableFloatStateOf(0f) }
  reorder.tabs = { browser.windowTabs.filter { it.private == (browser.selected?.private == true) && !it.pinned } }
  reorder.step = Offset(1f, rowHeight)
  TabReorderScroll(reorder, scroll, vertical = true, extent = rowHeight, viewport = { scroll.viewportSize }) {
    reorder.tab?.let { rowsTop + reorder.tabs().indexOf(it) * rowHeight + reorder.offset.y - scroll.value }
  }
  Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(scroll).padding(horizontal = 4.dp)) {
    if (pinned.isNotEmpty()) PinnedTiles(browser, pinned, selected, narrow, scroll)
    if (bar.isNotEmpty()) {
      if (pinned.isNotEmpty()) Spacer(Modifier.height(4.dp))
      for (item in bar) key(item.id) { BookmarkRow(browser, item, narrow) }
    }
    if (pinned.isNotEmpty() || bar.isNotEmpty()) {
      HorizontalDivider(Modifier.padding(horizontal = 8.dp, vertical = 6.dp), color = MaterialTheme.colorScheme.outlineVariant)
    }
    Column(Modifier.onPlaced { rowsTop = it.positionInParent().y }) {
      for ((index, tab) in tabs.withIndex()) {
        // The key outermost: a moved row must stay the same one, or its drag ends.
        key(tab.id) { if (!tab.pinned) TabRow(browser, tab, (index + 1).toString(), tab === selected, narrow, reorder) }
      }
    }
    Spacer(Modifier.height(4.dp))
  }
}

/** Pinned tabs as icon tiles, as many to a row as fit (one column collapsed), like Arc's Favorites. */
@Composable
private fun PinnedTiles(browser: Browser, pinned: List<Tab>, selected: Tab?, narrow: Boolean, scroll: ScrollState) {
  BoxWithConstraints(Modifier.fillMaxWidth().padding(top = 2.dp)) {
    val gap = 6.dp
    // Fewer tiles than fit share the row, as Arc's do.
    val columns = if (narrow) 1 else ((maxWidth + gap) / (TileMinWidth + gap)).toInt().coerceIn(1, pinned.size.coerceAtLeast(1))
    val tileWidth = (maxWidth - gap * (columns - 1)) / columns
    val reorder = rememberTabReorder(browser)
    reorder.tabs = { browser.windowTabs.filter { it.private == (browser.selected?.private == true) && it.pinned } }
    reorder.columns = columns
    val tile = with(LocalDensity.current) {
      reorder.step = Offset((tileWidth + gap).toPx(), (TileHeight + gap).toPx())
      TileHeight.toPx()
    }
    TabReorderScroll(reorder, scroll, vertical = true, extent = tile, viewport = { scroll.viewportSize }) {
      reorder.tab?.let { reorder.tabs().indexOf(it) / columns * reorder.step.y + reorder.offset.y - scroll.value }
    }
    // Placed by hand rather than in rows: a tile moved to another row must stay the same one, or its drag ends.
    Box(Modifier.fillMaxWidth().height((TileHeight + gap) * ((pinned.size + columns - 1) / columns) - gap)) {
      for ((index, tab) in pinned.withIndex()) key(tab.id) {
        PinnedTile(browser, tab, tab === selected,
          Modifier.offset((tileWidth + gap) * (index % columns), (TileHeight + gap) * (index / columns))
            .lifted(reorder, tab, 12.dp).size(tileWidth, TileHeight), reorder)
      }
    }
  }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun PinnedTile(browser: Browser, tab: Tab, current: Boolean, modifier: Modifier, reorder: TabReorder) {
  var menu by remember { mutableStateOf(false) }
  val requester = remember { BringIntoViewRequester() }
  LaunchedEffect(current) { if (current) requester.bringIntoView() }
  Box(modifier) {
    Box(
      Modifier.fillMaxSize().bringIntoViewRequester(requester).clip(RoundedCornerShape(12.dp))
        .background(if (current) MaterialTheme.colorScheme.secondaryContainer else MaterialTheme.colorScheme.surfaceContainerHighest)
        .containerMark(tab.container)
        .clickable(role = Role.Tab) { browser.select(tab) }
        .tabReorder(reorder, tab, back = "Move tab back", forward = "Move tab forward") { menu = true }
        .semantics {
          contentDescription = "Pinned: " + tab.displayTitle + if (tab.leftPin) ", " + NOT_ON_PIN else ""
          this.selected = current
        },
      contentAlignment = Alignment.Center,
    ) {
      Box {
        TabGlyph(tab, tab.displayTitle.take(1).uppercase())
        if (tab.leftPin) LeftPinDot(Modifier.offset(5.dp, (-1).dp))
      }
      if (tab.capture != 0) CaptureMark(tab, Modifier.align(Alignment.TopEnd).padding(3.dp).size(12.dp))
      else if (tab.playingAudio) {
        Icon(SummitIcons.Audio, "Playing audio", Modifier.align(Alignment.TopEnd).padding(3.dp).size(12.dp))
      }
    }
    TabMenu(browser, tab, menu) { menu = false }
  }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun TabRow(browser: Browser, tab: Tab, number: String, current: Boolean, narrow: Boolean, reorder: TabReorder) {
  var menu by remember { mutableStateOf(false) }
  val requester = remember { BringIntoViewRequester() }
  LaunchedEffect(current) { if (current) requester.bringIntoView() }
  Box(Modifier.lifted(reorder, tab, 10.dp)) {
    Row(
      Modifier.fillMaxWidth().height(TabRowHeight).bringIntoViewRequester(requester).clip(RoundedCornerShape(10.dp))
        .background(tabColor(tab, current))
        .containerMark(tab.container)
        .groupLine(tab)
        .clickable(role = Role.Tab) { browser.select(tab) }
        .tabReorder(reorder, tab, back = "Move tab up", forward = "Move tab down") { menu = true }
        .semantics {
          this.selected = current
          if (narrow) contentDescription = tab.displayTitle
        },
      verticalAlignment = Alignment.CenterVertically,
    ) {
      Box(Modifier.width(if (narrow) 48.dp else 36.dp).fillMaxHeight(), contentAlignment = Alignment.Center) {
        TabGlyph(tab, number)
        if (narrow && tab.capture != 0) CaptureMark(tab, Modifier.align(Alignment.TopEnd).padding(top = 6.dp, end = 6.dp).size(12.dp))
        else if (narrow && tab.playingAudio) {
          Icon(SummitIcons.Audio, "Playing audio", Modifier.align(Alignment.TopEnd).padding(top = 6.dp, end = 6.dp).size(12.dp))
        }
      }
      if (!narrow) {
        GroupChip(browser, tab, Modifier.padding(end = 6.dp))
        Text(tab.displayTitle, maxLines = 1, overflow = TextOverflow.Ellipsis,
          style = MaterialTheme.typography.labelLarge, modifier = Modifier.weight(1f))
        CaptureMark(tab, Modifier.size(16.dp))
        if (tab.playingAudio) Icon(SummitIcons.Audio, "Playing audio", Modifier.size(16.dp))
        IconButton(onClick = { browser.close(tab) }) {
          Icon(SummitIcons.Close, "Close ${tab.displayTitle}", Modifier.size(18.dp))
        }
      }
    }
    TabMenu(browser, tab, menu) { menu = false }
  }
}

/** A tab's long-press menu in the sidebar, as the tab switcher's (collapsed rows have no ✕). */
@Composable
private fun TabMenu(browser: Browser, tab: Tab, expanded: Boolean, dismiss: () -> Unit) {
  DropdownMenu(expanded = expanded, onDismissRequest = dismiss) {
    TabMenuItems(browser, tab, dismiss = dismiss, onOpen = { browser.select(tab) })
  }
}

@Composable
private fun TabGlyph(tab: Tab, fallback: String) {
  val icon = tab.icon
  if (tab.emblem.isNotEmpty()) TabEmblem(tab.emblem, 20.dp)
  else if (icon != null) Image(icon, contentDescription = null, modifier = Modifier.size(20.dp))
  else Text(fallback, style = MaterialTheme.typography.labelMedium)
}

/**
 * A Bookmarks Bar item: a tap opens a bookmark in this tab, as the bar does on the desktop; a long press offers a new
 * tab. A folder opens its contents as a menu.
 */
@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun BookmarkRow(browser: Browser, item: SummitCore.BookmarkItem, narrow: Boolean) {
  var menu by remember { mutableStateOf(false) }
  val title = bookmarkTitle(item)
  Box {
    Row(
      Modifier.fillMaxWidth().height(40.dp).clip(RoundedCornerShape(10.dp))
        .combinedClickable(
          onLongClickLabel = if (item.folder) null else "Bookmark options",
          onLongClick = { menu = true },
        ) { if (item.folder) menu = true else openBookmark(browser, item.url, newTab = false) }
        .semantics { if (narrow) contentDescription = title },
      verticalAlignment = Alignment.CenterVertically,
    ) {
      Box(Modifier.width(if (narrow) 48.dp else 36.dp), contentAlignment = Alignment.Center) { BookmarkGlyph(browser, item) }
      if (!narrow) {
        Text(title, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.labelLarge,
          modifier = Modifier.weight(1f).padding(end = 8.dp))
      }
    }
    if (item.folder) FolderMenu(browser, item, menu) { menu = false }
    else DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
      DropdownMenuItem(text = { Text("Open in new tab") }, onClick = {
        menu = false
        openBookmark(browser, item.url, newTab = true)
      })
      if (browser.selected?.private != true) DropdownMenuItem(text = { Text("Open in private tab") }, onClick = {
        menu = false
        browser.newTab(item.url, private = true)
      })
    }
  }
}

/** A folder's bookmarks; a folder in it shows its own in the same menu, with a way back. */
@Composable
private fun FolderMenu(browser: Browser, folder: SummitCore.BookmarkItem, expanded: Boolean, dismiss: () -> Unit) {
  var path by remember(folder) { mutableStateOf(listOf(folder)) }
  val close = {
    dismiss()
    path = listOf(folder)
  }
  DropdownMenu(expanded = expanded, onDismissRequest = close) {
    val shown = path.last()
    if (path.size > 1) {
      DropdownMenuItem(
        text = { Text(bookmarkTitle(path[path.size - 2]), maxLines = 1, overflow = TextOverflow.Ellipsis) },
        leadingIcon = { Icon(SummitIcons.Back, "Back", Modifier.size(20.dp)) },
        onClick = { path = path.dropLast(1) },
      )
      HorizontalDivider()
    }
    if (shown.children.isEmpty()) DropdownMenuItem(text = { Text("Empty") }, onClick = {}, enabled = false)
    for (child in shown.children) {
      DropdownMenuItem(
        text = { Text(bookmarkTitle(child), maxLines = 1, overflow = TextOverflow.Ellipsis) },
        leadingIcon = { BookmarkGlyph(browser, child) },
        trailingIcon = if (child.folder) ({ Icon(SummitIcons.Forward, null, Modifier.size(18.dp)) }) else null,
        onClick = {
          if (child.folder) path = path + child
          else {
            close()
            openBookmark(browser, child.url, newTab = false)
          }
        },
      )
    }
  }
}

private fun bookmarkTitle(item: SummitCore.BookmarkItem) =
  item.title.ifBlank { if (item.folder) "Untitled folder" else SummitCore.shortAddress(item.url) }

private fun openBookmark(browser: Browser, url: String, newTab: Boolean) {
  val selected = browser.selected
  if (!newTab || selected == null) browser.go(url)
  // In the background, as the page's Open in new tab.
  else browser.newTab(url, private = selected.private, select = false, after = selected, tor = selected.tor)
}

/** The icon of an open tab of this kind (regular or private) on the page, else on the site, else the site's initial. */
@Composable
private fun BookmarkGlyph(browser: Browser, item: SummitCore.BookmarkItem) {
  if (item.folder) {
    Icon(SummitIcons.Folder, null, Modifier.size(20.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
    return
  }
  val host = remember(item.url) { siteHost(item.url) }
  val private = browser.selected?.private == true
  val tabs = browser.windowTabs.filter { it.private == private && it.icon != null }
  val icon = tabs.firstOrNull { it.url == item.url }?.icon
    ?: if (host.isEmpty()) null else tabs.firstOrNull { siteHost(it.url) == host }?.icon
  if (icon != null) Image(icon, contentDescription = null, modifier = Modifier.size(20.dp))
  else Box(
    Modifier.size(20.dp).clip(RoundedCornerShape(5.dp)).background(MaterialTheme.colorScheme.secondaryContainer),
    contentAlignment = Alignment.Center,
  ) {
    Text(host.take(1).uppercase().ifEmpty { "•" }, fontSize = 11.sp, fontWeight = FontWeight.Bold,
      color = MaterialTheme.colorScheme.onSecondaryContainer)
  }
}

private fun siteHost(url: String) = runCatching { android.net.Uri.parse(url).host.orEmpty().removePrefix("www.") }.getOrDefault("")

/**
 * The sidebar's inner edge: drag it to resize. A Material 3 pane drag handle (a pill) shows where; the whole edge
 * takes the drag, the pill widening while it is dragged.
 */
@Composable
private fun ResizeHandle(dragging: Boolean, onStart: () -> Unit, onDrag: (Dp) -> Unit, onEnd: () -> Unit) {
  val density = LocalDensity.current
  val state = rememberDraggableState { delta -> onDrag(with(density) { delta.toDp() }) }
  Box(
    Modifier.width(HandleWidth).fillMaxHeight()
      .draggable(
        state = state,
        orientation = Orientation.Horizontal,
        // On the right in right-to-left layouts: dragging left widens it there.
        reverseDirection = LocalLayoutDirection.current == LayoutDirection.Rtl,
        onDragStarted = { onStart() },
        onDragStopped = { onEnd() },
      )
      .semantics { contentDescription = "Resize the tabs sidebar" },
    contentAlignment = Alignment.Center,
  ) {
    Box(
      Modifier.width(if (dragging) 6.dp else 4.dp).height(if (dragging) 64.dp else 48.dp).clip(CircleShape)
        .background(if (dragging) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.outline),
    )
  }
}
