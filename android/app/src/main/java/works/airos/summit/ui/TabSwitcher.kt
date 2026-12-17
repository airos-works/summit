package works.airos.summit.ui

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
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import works.airos.summit.core.SummitCore
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.key
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * The tab switcher: a grid of the open pages (Chrome's grid, as on air/OS
 * Mobile) with Tabs | Private segments. Tap a card to go to it; ✕ or a
 * sideways swipe closes it.
 */
@Composable
fun TabSwitcher(browser: Browser, columns: Int, cardAspect: Float = 0.8f, onDone: () -> Unit) {
  val private = browser.showingPrivate
  val tabs = browser.tabs.filter { it.private == private }
  var confirmCloseAll by remember { mutableStateOf(false) }
  // Opens on the current tab's row, as Chrome's grid: with many tabs it would be out of sight below.
  val grid = key(private) {
    rememberLazyGridState(initialFirstVisibleItemIndex = tabs.indexOf(browser.selected).coerceAtLeast(0) / columns * columns)
  }

  Column(Modifier.fillMaxSize()) {
    Row(Modifier.fillMaxWidth().padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
      SingleChoiceSegmentedButtonRow(Modifier.weight(1f)) {
        SegmentedButton(selected = !private, onClick = { browser.showingPrivate = false },
          shape = SegmentedButtonDefaults.itemShape(0, 2)) { Text("Tabs (${browser.tabs.count { !it.private }})") }
        SegmentedButton(selected = private, onClick = { browser.showingPrivate = true },
          shape = SegmentedButtonDefaults.itemShape(1, 2)) { Text("Private") }
      }
    }
    if (private && browser.privateLocked && tabs.isNotEmpty()) {
      Box(Modifier.weight(1f).fillMaxWidth()) { PrivateLock(browser) }
    } else if (tabs.isEmpty() && private) {
      Box(Modifier.weight(1f).fillMaxWidth().padding(32.dp), contentAlignment = Alignment.Center) {
        Text(
          "Private tabs keep no history, and their cookies, storage and cache are gone when the last private tab closes.",
          style = MaterialTheme.typography.bodyLarge,
          color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
      }
    } else {
      LazyVerticalGrid(
        columns = GridCells.Fixed(columns),
        state = grid,
        modifier = Modifier.weight(1f),
        contentPadding = PaddingValues(12.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
      ) {
        items(tabs, key = { it.id }) { tab ->
          TabCard(browser, tab, current = tab === browser.selected, aspect = cardAspect, onOpen = {
            browser.select(tab)
            onDone()
          }, onClose = { browser.close(tab) })
        }
      }
    }
    Row(Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      TextButton(onClick = { confirmCloseAll = true }, enabled = tabs.isNotEmpty()) { Text("Close All") }
      Spacer(Modifier.weight(1f))
      IconButton(onClick = {
        // In the private list, a Tor tab's switcher opens a Tor tab.
        browser.newTab(private = private, tor = private && browser.selected?.tor == true)
        onDone()
      }) { Icon(SummitIcons.Add, "New tab") }
      Spacer(Modifier.weight(1f))
      TextButton(onClick = {
        if (browser.selected?.private != private) tabs.lastOrNull()?.let { browser.select(it) }
        onDone()
      }) { Text("Done") }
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

@Composable
private fun TabCard(browser: Browser, tab: Tab, current: Boolean, aspect: Float, onOpen: () -> Unit, onClose: () -> Unit) {
  var dragX by remember { mutableFloatStateOf(0f) }
  val shape = RoundedCornerShape(14.dp)
  Column(
    Modifier
      .offset { IntOffset(dragX.roundToInt(), 0) }
      .alpha((1f - abs(dragX) / 600f).coerceIn(0.2f, 1f))
      .pointerInput(tab.id) {
        detectHorizontalDragGestures(
          onDragEnd = { if (abs(dragX) > size.width * 0.4f) onClose() else dragX = 0f },
          onDragCancel = { dragX = 0f },
        ) { _, amount -> dragX += amount }
      }
      .clip(shape)
      .border(if (current || tab.highlighted) 3.dp else 1.dp,
        if (current) MaterialTheme.colorScheme.primary else if (tab.highlighted) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.outlineVariant, shape)
      .background(MaterialTheme.colorScheme.surfaceContainer)
      .clickable(onClick = onOpen),
  ) {
    Row(Modifier.fillMaxWidth().height(36.dp).padding(start = 10.dp), verticalAlignment = Alignment.CenterVertically) {
      tab.container?.let { ContainerBadge(it) }
      if (tab.tor) {
        Text("Tor", style = MaterialTheme.typography.labelSmall, color = androidx.compose.ui.graphics.Color.White,
          modifier = Modifier.padding(end = 6.dp).clip(RoundedCornerShape(6.dp))
            .background(androidx.compose.ui.graphics.Color(0xFF7D4698)).padding(horizontal = 4.dp))
      }
      Text(tab.displayTitle, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.labelLarge,
        modifier = Modifier.weight(1f))
      Box {
        var menu by remember { mutableStateOf(false) }
        IconButton(onClick = { menu = true }, modifier = Modifier.size(32.dp)) {
          Icon(SummitIcons.More, if (tab.pinned) "Pinned tab options" else "Tab options", Modifier.size(18.dp))
        }
        DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
          TabMenuItems(browser, tab, dismiss = { menu = false }, onOpen = onOpen)
        }
      }
      IconButton(onClick = onClose, modifier = Modifier.size(32.dp)) { Icon(SummitIcons.Close, "Close", Modifier.size(16.dp)) }
    }
    Box(Modifier.fillMaxWidth().aspectRatio(aspect).background(MaterialTheme.colorScheme.surfaceContainerHighest)) {
      val picture = tab.picture
      if (picture != null) {
        // Cropped from the top left, where a page starts: a page wider than the card would lose its left edge.
        Image(picture, contentDescription = null, contentScale = ContentScale.Crop, alignment = Alignment.TopStart,
          modifier = Modifier.fillMaxSize())
      } else {
        Text(tab.url.takeUnless { it.isBlank() || it == "about:blank" } ?: "New Tab", maxLines = 3, overflow = TextOverflow.Ellipsis,
          style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
          modifier = Modifier.padding(10.dp))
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
  DropdownMenuItem(text = { Text("Close tab") }, onClick = {
    dismiss()
    browser.close(tab)
  })
}

/** A tab's pin choices (TabMenuItems). */
@Composable
internal fun PinMenuItems(browser: Browser, tab: Tab, dismiss: () -> Unit, onOpen: () -> Unit) {
  DropdownMenuItem(text = { Text(if (tab.pinned) "Unpin tab" else "Pin tab") }, onClick = {
    dismiss()
    browser.setPinned(tab, !tab.pinned)
  })
  if (tab.pinned && tab.url != tab.pinTarget) {
    if (tab.pinTarget.isNotEmpty()) {
      DropdownMenuItem(text = { Text("Back to pinned page · " + android.net.Uri.parse(tab.pinTarget).host) }, onClick = {
        dismiss()
        if (tab in browser.tabs && tab.pinned) {
          browser.navigateResolved(tab, tab.pinTarget)
          onOpen()
        }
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
