package works.airos.summit.ui

import android.view.KeyEvent
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.Text
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.PointerEventType
import androidx.compose.ui.input.pointer.isSecondaryPressed
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.PageHistory
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

/**
 * Back or Forward. Held, clicked with a mouse's other button, or with the keyboard's menu key (Shift+F10, Alt+Down), it
 * lists the pages there, the nearest first (#829).
 */
@OptIn(ExperimentalFoundationApi::class)
@Composable
internal fun HistoryButton(browser: Browser, tab: Tab?, forward: Boolean) {
  var pages by remember(tab?.id) { mutableStateOf<List<PageHistory.Entry>>(emptyList()) }
  val enabled = tab != null && !browser.hides(tab) && if (forward) tab.canGoForward else browser.canGoBack(tab)
  fun list() {
    if (enabled && tab != null) pages = PageHistory.pages(browser, tab, forward)
  }
  LaunchedEffect(browser.pagesAsked) {
    if (browser.pagesAsked != forward) return@LaunchedEffect
    browser.pagesAsked = null
    list()
  }
  Box {
    Box(Modifier.minimumInteractiveComponentSize().size(40.dp).clip(CircleShape)
      .pointerInput(tab?.id, enabled) {
        awaitEachGesture {
          val event = awaitPointerEvent(PointerEventPass.Initial)
          if (event.type != PointerEventType.Press || !event.buttons.isSecondaryPressed) return@awaitEachGesture
          event.changes.forEach { it.consume() }
          list()
        }
      }
      .onPreviewKeyEvent { event ->
        val key = event.nativeKeyEvent
        val wanted = key.keyCode == KeyEvent.KEYCODE_MENU || (key.keyCode == KeyEvent.KEYCODE_F10 && key.isShiftPressed) ||
          (key.keyCode == KeyEvent.KEYCODE_DPAD_DOWN && key.isAltPressed)
        if (wanted && key.action == KeyEvent.ACTION_DOWN) list()
        wanted
      }
      .combinedClickable(enabled = enabled, role = Role.Button, onLongClickLabel = if (forward) "List of later pages" else "List of earlier pages",
        onLongClick = ::list) {
        if (forward) tab?.let { PageHistory.step(it, forward = true) } else tab?.let(browser::goBack)
      }, contentAlignment = Alignment.Center) {
      Icon(if (forward) SummitIcons.Forward else SummitIcons.Back, if (forward) "Forward" else "Back", Modifier.size(22.dp),
        tint = LocalContentColor.current.let { if (enabled) it else it.copy(alpha = 0.38f) })
    }
    DropdownMenu(expanded = pages.isNotEmpty(), onDismissRequest = { pages = emptyList() }) {
      for (page in pages) DropdownMenuItem(
        text = {
          Text(page.title.ifBlank { SummitCore.shortAddress(page.url) }.ifBlank { "New Tab" }, maxLines = 1, overflow = TextOverflow.Ellipsis,
            modifier = Modifier.widthIn(max = 320.dp))
        },
        leadingIcon = {
          val icon = tab?.iconOf(page.url)
          if (icon != null) Image(icon, null, Modifier.size(20.dp)) else Icon(SummitIcons.Article, null, Modifier.size(20.dp))
        },
        onClick = {
          pages = emptyList()
          tab?.let { PageHistory.go(it, page) }
        })
    }
  }
}
