package works.airos.summit.ui

import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Snackbar
import androidx.compose.material3.SnackbarDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.key
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.boundsInWindow
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.platform.LocalAccessibilityManager
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import works.airos.summit.browser.Browser

private const val CLOSED_TABS_BAR_MS = 6000L

/**
 * "Tab closed · Undo" after the person closes tabs (a tab's ×, Close Tab, Close Others, Close All), as in Chrome and
 * Firefox: a mistaken tap no longer loses the tab. It goes after a few seconds, longer with a screen reader.
 */
@Composable
internal fun ClosedTabsBar(browser: Browser, modifier: Modifier) {
  val closed = browser.closedTabs ?: return
  val accessibility = LocalAccessibilityManager.current
  key(closed) {
    // Taps on it are its own, not the page's under it (MainActivity.pageUnder).
    DisposableEffect(Unit) { onDispose { browser.pageOverlay = null } }
    LaunchedEffect(Unit) {
      delay(accessibility?.calculateRecommendedTimeoutMillis(CLOSED_TABS_BAR_MS, containsIcons = false,
        containsText = true, containsControls = true) ?: CLOSED_TABS_BAR_MS)
      if (browser.closedTabs === closed) browser.forgetClosedTabs()
    }
    Snackbar(
      modifier = modifier.padding(horizontal = 16.dp).widthIn(max = 480.dp)
        .onGloballyPositioned { coordinates ->
          val bounds = coordinates.boundsInWindow()
          browser.pageOverlay = android.graphics.Rect(bounds.left.toInt(), bounds.top.toInt(), bounds.right.toInt(), bounds.bottom.toInt())
        }
        .semantics { liveRegion = LiveRegionMode.Polite },
      action = {
        TextButton(onClick = browser::undoCloseTabs, colors = ButtonDefaults.textButtonColors(contentColor = SnackbarDefaults.actionColor)) {
          Text("Undo")
        }
      },
    ) {
      Text(if (closed.count == 1) "Tab closed" else "${closed.count} tabs closed")
    }
  }
}
