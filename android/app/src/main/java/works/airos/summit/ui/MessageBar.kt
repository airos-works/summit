package works.airos.summit.ui

import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Snackbar
import androidx.compose.material3.SnackbarDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.boundsInWindow
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.platform.LocalAccessibilityManager
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import works.airos.summit.browser.Browser

private const val MESSAGE_BAR_MS = 6000L

/**
 * Browser.barMessage at the foot of the page or the tabs, as Chrome's and Firefox's: "Tab closed · Undo" after the
 * person closes tabs (a mistaken tap no longer loses them), "Downloaded … · Open" when a download ends. It goes
 * after a few seconds, longer with a screen reader.
 */
@Composable
internal fun MessageBar(browser: Browser, modifier: Modifier) {
  val message = browser.barMessage ?: return BlockingNotice(browser, modifier)
  val item = message.download
  if (item != null && (!item.visibleIn(browser.selected?.private == true, browser.privateLocked) ||
      item !in browser.downloads.items ||
      (item.state != "active" && item.cancelled))) {
    LaunchedEffect(message) { browser.dismissBarMessage(message) }
    return
  }
  val accessibility = LocalAccessibilityManager.current
  key(message) {
    // Taps on it are its own, not the page's under it (MainActivity.pageUnder).
    DisposableEffect(Unit) { onDispose { browser.pageOverlay = null } }
    LaunchedEffect(Unit) {
      delay(accessibility?.calculateRecommendedTimeoutMillis(MESSAGE_BAR_MS, containsIcons = false,
        containsText = true, containsControls = message.action != null) ?: MESSAGE_BAR_MS)
      browser.dismissBarMessage(message)
    }
    Snackbar(
      modifier = modifier.padding(horizontal = 16.dp).widthIn(max = 480.dp)
        .onGloballyPositioned { coordinates ->
          val bounds = coordinates.boundsInWindow()
          browser.pageOverlay = android.graphics.Rect(bounds.left.toInt(), bounds.top.toInt(), bounds.right.toInt(), bounds.bottom.toInt())
        }
        .semantics { liveRegion = LiveRegionMode.Polite },
      action = message.action?.let { label ->
        {
          TextButton(onClick = {
            browser.dismissBarMessage(message)
            message.run()
          }, colors = ButtonDefaults.textButtonColors(contentColor = SnackbarDefaults.actionColor)) {
            Text(label)
          }
        }
      },
    ) {
      Text(message.text, maxLines = 2, overflow = TextOverflow.Ellipsis)
    }
  }
}

/** An extension that blocks does not block yet (#1213): said as long as that lasts, and read out once. */
@Composable
private fun BlockingNotice(browser: Browser, modifier: Modifier) {
  val tab = browser.selected ?: return
  val text = if (tab.tor) "" else if (tab.private) browser.blockingNotice.second else browser.blockingNotice.first
  // Another one later is news again.
  if (browser.blockingNotice.first.isEmpty()) SideEffect {
    saidNotice = ""
    closedNotice = ""
  }
  if (text.isEmpty() || text == closedNotice) return
  val first = remember(text) { text != saidNotice }
  DisposableEffect(text) {
    saidNotice = text
    onDispose { browser.pageOverlay = null }
  }
  Snackbar(
    modifier = modifier.padding(horizontal = 16.dp).widthIn(max = 480.dp)
      .onGloballyPositioned { coordinates ->
        val bounds = coordinates.boundsInWindow()
        browser.pageOverlay = android.graphics.Rect(bounds.left.toInt(), bounds.top.toInt(), bounds.right.toInt(), bounds.bottom.toInt())
      }
      .semantics { if (first) liveRegion = LiveRegionMode.Polite },
    // It can last for minutes, over the foot of the page.
    dismissAction = {
      IconButton(onClick = {
        closedNotice = text
        browser.extensions.dismissBlockingFaults()
      }) { Icon(SummitIcons.Close, contentDescription = "Close") }
    },
  ) { Text(text, maxLines = 6, overflow = TextOverflow.Ellipsis) }
}

private var saidNotice = ""
private var closedNotice by mutableStateOf("")
