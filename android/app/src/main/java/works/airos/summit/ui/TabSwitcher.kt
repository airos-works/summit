package works.airos.summit.ui

import androidx.compose.animation.core.animate
import androidx.compose.animation.core.spring
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilledIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.DpSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.zIndex
import androidx.compose.ui.draw.shadow
import kotlin.math.abs
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.browser.TabGroup
import works.airos.summit.core.SummitCore

/**
 * The tab switcher: a grid of the open pages (Chrome's grid, as on air/OS
 * Mobile) with Tabs | Private segments. Tap a card to go to it; ✕ or a
 * sideways swipe closes it; a long press and drag moves it.
 */
@Composable
fun TabSwitcher(browser: Browser, columns: Int, cardAspect: Float = 0.8f, onDone: () -> Unit) {
  val private = browser.showingPrivate
  val reduceMotion = remember { SummitCore.flag("reduceMotion") }
  val tabs = browser.shownTabs.filter { it.private == private }
  var confirmCloseAll by remember { mutableStateOf(false) }
  // The group whose tabs are shown (#741); a group stands as one card among the others else.
  var opened by remember(private) { mutableStateOf<TabGroup?>(null) }
  val group = opened?.takeIf { group -> tabs.any { it.group === group } && !(private && browser.privateLocked) && tabs.none(browser::hides) }
  fun shown(all: List<Tab>) = if (group != null) all.filter { it.group === group }
    else all.filterIndexed { index, tab -> tab.group == null || all.getOrNull(index - 1)?.group !== tab.group }
  Column(Modifier.fillMaxSize().panelBack(enabled = group != null) { opened = null }, horizontalAlignment = Alignment.CenterHorizontally) {
    if (group != null) GroupHeader(browser, group) { opened = null }
    else Row(Modifier.widthIn(max = 440.dp).fillMaxWidth().padding(start = 16.dp, end = 4.dp, top = 8.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      SingleChoiceSegmentedButtonRow(Modifier.weight(1f)) {
        SegmentedButton(selected = !private, onClick = { browser.showingPrivate = false },
          shape = SegmentedButtonDefaults.itemShape(0, 2)) { Text("Tabs (${browser.windowTabs.count { !it.private }})") }
        SegmentedButton(selected = private, onClick = { browser.showingPrivate = true },
          shape = SegmentedButtonDefaults.itemShape(1, 2),
          icon = { Icon(SummitIcons.Private, null, Modifier.size(18.dp)) }) { Text("Private") }
      }
      SwitcherMenu(browser, private)
    }
    if (!private && group == null) SpaceBar(browser, onDone)
    if (private && browser.privateLocked && tabs.isNotEmpty()) {
      Box(Modifier.weight(1f).fillMaxWidth()) { PrivateLock(browser) }
    } else if (!private && browser.spaces.current.shut) {
      Box(Modifier.weight(1f).fillMaxWidth()) { SpaceLock(browser, null) }
    } else if (tabs.isEmpty() && private) {
      Box(Modifier.weight(1f).fillMaxWidth().padding(32.dp), contentAlignment = Alignment.Center) {
        Text(
          "Private tabs keep no history, and their cookies, storage and cache are gone when the last private tab closes.",
          style = MaterialTheme.typography.bodyLarge,
          color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
      }
    } else {
      // Dispose the previous grid immediately, even when individual cards animate on removal.
      key(private, group) {
        val cards = shown(tabs)
        val first = cards.indexOfFirst { it === browser.selected || group == null && it.group != null && it.group === browser.selected?.group }
          .coerceAtLeast(0) / columns * columns
        val grid = rememberLazyGridState(initialFirstVisibleItemIndex = first)
        val reorder = rememberTabReorder(browser)
        fun cell(tab: Tab) = grid.layoutInfo.visibleItemsInfo.firstOrNull { it.key == tab.id }
        reorder.tabs = { shown(browser.shownTabs.filter { it.private == private }) }
        if (group == null) reorder.move = { tab, other -> browser.groups.moveEntry(tab, other) }
        reorder.columns = columns
        reorder.onMoved = { from, to ->
          // The grid follows its first visible card when that one moves, which would scroll it from under the finger.
          if (minOf(from, to) <= grid.firstVisibleItemIndex)
            grid.requestScrollToItem(grid.firstVisibleItemIndex, grid.firstVisibleItemScrollOffset)
        }
        val gap = with(LocalDensity.current) { 12.dp.toPx() }
        val card = reorder.tab?.let(::cell)?.size
        if (card != null) reorder.step = Offset(card.width + gap, card.height + gap)
        TabReorderScroll(reorder, grid, vertical = true, extent = card?.height?.toFloat() ?: 0f,
          viewport = { grid.layoutInfo.viewportSize.height }) {
          reorder.tab?.let(::cell)?.let { it.offset.y + reorder.offset.y }
        }
        LazyVerticalGrid(
          columns = GridCells.Fixed(columns),
          state = grid,
          modifier = Modifier.weight(1f).panelEntrance(),
          contentPadding = PaddingValues(start = 16.dp, end = 16.dp, bottom = 16.dp),
          horizontalArrangement = Arrangement.spacedBy(12.dp),
          verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
          items(cards, key = { it.id }) { tab ->
            val its = tab.group
            if (group == null && its != null) GroupCard(browser, its, tab, cardAspect,
              if (reduceMotion || reorder.tab === tab) Modifier else Modifier.animateItem(), reorder) { opened = its }
            else TabCard(browser, tab, current = tab === browser.selected, aspect = cardAspect,
              // The dragged card is where the finger is, not on its way to its new cell.
              modifier = if (reduceMotion || reorder.tab === tab) Modifier else Modifier.animateItem(),
              reduceMotion = reduceMotion, reorder = reorder,
              onOpen = {
                browser.select(tab)
                onDone()
              }, onClose = { browser.close(tab) })
          }
        }
      }
    }
    Row(Modifier.widthIn(max = 480.dp).fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
      Box(Modifier.weight(1f)) {
        // In a group, only its tabs, which Undo brings back.
        TextButton(onClick = { group?.let(browser.groups::close) ?: run { confirmCloseAll = true } }, enabled = tabs.isNotEmpty()) {
          Text(if (group != null) "Close group" else "Close All")
        }
      }
      FilledIconButton(onClick = {
        // In the private list, a Tor tab's switcher opens a Tor tab.
        browser.newTab(private = private, tor = private && browser.selected?.tor == true, after = group?.let { browser.groups.tabs(it).lastOrNull() })
        onDone()
      }) { Icon(SummitIcons.Add, "New tab") }
      Box(Modifier.weight(1f), contentAlignment = Alignment.CenterEnd) {
        TextButton(onClick = {
          if (browser.selected?.private != private) tabs.lastOrNull()?.let { browser.select(it) }
          onDone()
        }) { Text("Done") }
      }
    }
  }

  if (confirmCloseAll) {
    AlertDialog(
      onDismissRequest = { confirmCloseAll = false },
      title = { Text(if (private) "Close all private tabs?" else "Close all tabs?") },
      confirmButton = {
        TextButton(onClick = {
          confirmCloseAll = false
          browser.closeAll(private)
          if (private) browser.showingPrivate = false
        }) { Text("Close All") }
      },
      dismissButton = { TextButton(onClick = { confirmCloseAll = false }) { Text("Cancel") } },
    )
  }
}

/** Over a group's tabs: back to the others, its name, its menu. */
@Composable
private fun GroupHeader(browser: Browser, group: TabGroup, back: () -> Unit) {
  var menu by remember { mutableStateOf(false) }
  Row(Modifier.widthIn(max = 440.dp).fillMaxWidth().height(64.dp).padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
    IconButton(onClick = back) { Icon(SummitIcons.Back, "Back to all tabs") }
    Box(Modifier.padding(horizontal = 8.dp).size(16.dp).background(groupColor(group.color), CircleShape))
    Text(groupName(group), maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.titleLarge,
      modifier = Modifier.weight(1f).semantics { heading() })
    Box {
      IconButton(onClick = { menu = true }) { Icon(SummitIcons.More, "Group options") }
      DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) { GroupMenuItems(browser, group) { menu = false } }
    }
  }
}

/** What concerns all the tabs of a list: Tidy Tabs (#723) and the archived ones (#741). */
@Composable
private fun SwitcherMenu(browser: Browser, private: Boolean) {
  var menu by remember { mutableStateOf(false) }
  Box {
    IconButton(onClick = { menu = true }) { Icon(SummitIcons.More, "Tabs options") }
    DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
      DropdownMenuItem(text = { Text("Tidy tabs") }, enabled = !(private && browser.privateLocked), onClick = {
        menu = false
        browser.groups.tidy(private)
      })
      if (!private) DropdownMenuItem(text = { Text("Recently closed") }, onClick = {
        menu = false
        browser.showClosedTabs?.invoke()
      })
      if (!private) DropdownMenuItem(text = { Text("Archived tabs") }, onClick = {
        menu = false
        browser.showArchivedTabs?.invoke()
      })
      if (!private) DropdownMenuItem(text = { Text("Tabs from other devices") }, onClick = {
        menu = false
        browser.showDeviceTabs?.invoke()
      })
    }
  }
}

@Composable
private fun TabCard(browser: Browser, tab: Tab, current: Boolean, aspect: Float, modifier: Modifier,
  reduceMotion: Boolean, reorder: TabReorder, onOpen: () -> Unit, onClose: () -> Unit) {
  var menu by remember { mutableStateOf(false) }
  val lifted = reorder.tab === tab
  var dragX by remember { mutableFloatStateOf(0f) }
  val scope = rememberCoroutineScope()
  var settling by remember { mutableStateOf<Job?>(null) }
  fun settle() {
    if (reduceMotion) dragX = 0f
    else settling = scope.launch {
      animate(dragX, 0f, animationSpec = spring(dampingRatio = 1f, stiffness = 550f)) { value, _ -> dragX = value }
    }
  }
  val shape = RoundedCornerShape(18.dp)
  val colors = MaterialTheme.colorScheme
  val edge = when {
    current -> colors.primary
    tab.highlighted -> colors.secondary
    else -> colors.outlineVariant
  }
  Column(
    modifier.zIndex(if (lifted) 1f else 0f).graphicsLayer {
      translationX = dragX + if (lifted) reorder.offset.x else 0f
      translationY = if (lifted) reorder.offset.y else 0f
      if (lifted) {
        scaleX = 1.04f
        scaleY = 1.04f
      }
      alpha = (1f - abs(dragX) / size.width.coerceAtLeast(1f)).coerceAtLeast(0.2f)
    }.then(if (lifted) Modifier.shadow(8.dp, shape).background(colors.surfaceContainerHigh) else Modifier)
      .pointerInput(tab.id) {
      detectHorizontalDragGestures(
        onDragStart = { settling?.cancel() },
        onDragEnd = { if (abs(dragX) > size.width * 0.4f) onClose() else settle() },
        onDragCancel = { settle() },
      ) { _, amount -> dragX += amount }
    }.semantics { selected = current }.clickable(onClickLabel = "Open tab", onClick = onOpen)
      .tabReorder(reorder, tab, back = "Move tab back", forward = "Move tab forward") { menu = true },
  ) {
    val icon = tab.icon
    Row(Modifier.fillMaxWidth().height(48.dp).padding(start = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      val glyph = Modifier.padding(end = 6.dp).size(18.dp)
      PinnedIcon(browser, tab, DpSize(40.dp, 48.dp)) { when {
        tab.tor -> Icon(SummitIcons.Onion, "Tor", glyph, tint = colors.primary)
        tab.container != null -> ContainerBadge(tab.container)
        tab.emblem.isNotEmpty() -> TabEmblem(tab.emblem, 18.dp, Modifier.padding(end = 6.dp))
        tab.pinned -> Icon(SummitIcons.Pin, "Pinned", glyph, tint = colors.primary)
        icon != null -> Image(icon, null, glyph)
        tab.private -> Icon(SummitIcons.Private, null, glyph)
        else -> Icon(SummitIcons.Layers, null, glyph, tint = colors.onSurfaceVariant)
      } }
      Text(tab.displayTitle, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.labelLarge,
        color = if (current) colors.primary else colors.onSurface, modifier = Modifier.weight(1f))
      Box {
        IconButton(onClick = { menu = true }, modifier = Modifier.size(48.dp)) {
          Icon(SummitIcons.More, if (tab.pinned) "Pinned tab options" else "Tab options", Modifier.size(19.dp))
        }
        DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
          TabMenuItems(browser, tab, dismiss = { menu = false }, onOpen = onOpen)
        }
      }
    }
    Box(Modifier.fillMaxWidth().aspectRatio(aspect).clip(shape)
      .background(if (current) colors.primaryContainer else colors.surfaceContainer)
      .border(if (current || tab.highlighted) 3.dp else 1.dp, edge, shape)) {
      val picture = tab.picture
      if (picture != null) {
        // Cropped from the top left, where a page starts: a page wider than the card would lose its left edge.
        Image(picture, contentDescription = null, contentScale = ContentScale.Crop, alignment = Alignment.TopStart,
          modifier = Modifier.fillMaxSize())
      } else {
        val host = remember(tab.url) { android.net.Uri.parse(browser.offTheRecord.shownAddress(tab)).host?.removePrefix("www.") }
        val title = tab.displayTitle
        Column(Modifier.align(Alignment.Center).padding(horizontal = 12.dp),
          horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp)) {
          Box(Modifier.size(48.dp).background(colors.surface, RoundedCornerShape(16.dp)), contentAlignment = Alignment.Center) {
            when {
              tab.emblem.isNotEmpty() -> TabEmblem(tab.emblem, 28.dp)
              icon != null -> Image(icon, null, Modifier.size(28.dp))
              tab.private -> Icon(SummitIcons.Private, null, tint = colors.primary)
              !host.isNullOrEmpty() -> Text(host.take(1).uppercase(), style = MaterialTheme.typography.headlineSmall,
                color = colors.primary)
              else -> Icon(SummitIcons.Home, null, tint = colors.primary)
            }
          }
          Text(title, maxLines = 2, overflow = TextOverflow.Ellipsis, textAlign = TextAlign.Center,
            style = MaterialTheme.typography.titleSmall)
          if (!host.isNullOrEmpty() && title != tab.url && title != host)
            Text(host, maxLines = 1, overflow = TextOverflow.StartEllipsis, style = MaterialTheme.typography.bodySmall,
              color = colors.onSurfaceVariant)
        }
      }
      IconButton(onClick = onClose, modifier = Modifier.align(Alignment.TopEnd)) {
        Box(Modifier.size(28.dp).background(colors.surfaceContainerHighest.copy(alpha = 0.96f), CircleShape),
          contentAlignment = Alignment.Center) {
          Icon(SummitIcons.Close, "Close", Modifier.size(16.dp), tint = colors.onSurface)
        }
      }
    }
  }
}

/**
 * A tab's menu, the same in the tab switcher (⋮ on a card), the tablet tab strip and the vertical tabs (a long press):
 * its pin choices, Duplicate, Close Other Tabs and Close.
 */
@Composable
internal fun TabMenuItems(browser: Browser, tab: Tab, dismiss: () -> Unit, onOpen: () -> Unit) {
  PinMenuItems(browser, tab, dismiss, onOpen)
  TabLabelMenuItems(browser, tab, dismiss)
  GroupTabMenuItems(browser, tab, dismiss)
  MuteSiteMenuItem(browser, tab, dismiss)
  if (tab.url.isNotBlank()) {
    DropdownMenuItem(text = { Text("Duplicate tab") }, onClick = {
      dismiss()
      browser.duplicate(tab)
    })
  }
  if (browser.peers(tab).any { it !== tab && !it.pinned }) {
    DropdownMenuItem(text = { Text("Close other tabs") }, onClick = {
      dismiss()
      browser.closeOthers(tab)
    })
  }
  if (browser.peers(tab).size > 2) DropdownMenuItem(text = { Text("Tidy tabs") }, onClick = {
    dismiss()
    browser.groups.tidy(tab.private)
  })
  DropdownMenuItem(text = { Text("Close tab") }, onClick = {
    dismiss()
    browser.close(tab)
  })
}

/** A tab's pin choices (TabMenuItems). */
@Composable
internal fun PinMenuItems(browser: Browser, tab: Tab, dismiss: () -> Unit, onOpen: () -> Unit) {
  if (tab.recorded && tab.app == null && !tab.pinned) {
    DropdownMenuItem(text = { Text("Add to favorites") }, onClick = {
      dismiss()
      browser.spaces.pin(tab, true)
    })
  }
  DropdownMenuItem(text = { Text(if (tab.pinned) "Unpin tab" else "Pin tab") }, onClick = {
    dismiss()
    browser.setPinned(tab, !tab.pinned)
  })
  if (tab.pinned && tab.url != tab.pinTarget) {
    if (tab.pinTarget.isNotEmpty()) {
      DropdownMenuItem(text = { Text("Back to pinned page · " + android.net.Uri.parse(tab.pinTarget).host) }, onClick = {
        dismiss()
        browser.spaces.backToPin(tab)
        if (tab in browser.tabs) onOpen()
      })
    }
    if (SummitCore.webActionURL(tab.url).isNotEmpty()) {
      DropdownMenuItem(text = { Text("Use current page as pin") }, onClick = {
        dismiss()
        tab.pinTarget = SummitCore.webActionURL(tab.url)
      })
    }
  }
}
