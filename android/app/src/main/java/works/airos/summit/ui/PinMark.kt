package works.airos.summit.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.unit.DpSize
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab

internal const val NOT_ON_PIN = "not on its pinned page"

/** The mark of a pinned tab that shows another page than its pin's (#1357): a dot in the corner of its icon. */
@Composable
internal fun BoxScope.LeftPinDot(modifier: Modifier = Modifier) {
  val colors = MaterialTheme.colorScheme
  Box(modifier.align(Alignment.TopEnd).offset(4.dp, (-3).dp).size(9.dp).background(colors.tertiary, CircleShape).border(1.dp, colors.surface, CircleShape))
}

/** The icon of a pinned tab: with the mark, a tap on it goes back to the pinned page. */
@Composable
internal fun PinnedIcon(browser: Browser, tab: Tab?, touch: DpSize, icon: @Composable () -> Unit) {
  if (tab?.leftPin != true) return icon()
  val back = { browser.spaces.backToPin(tab) }
  Box(Modifier.size(touch).clip(CircleShape).clickable(onClick = back).clearAndSetSemantics {
    contentDescription = tab.displayTitle + ", " + NOT_ON_PIN
    role = Role.Button
    onClick("go back to it") { back(); true }
  }, contentAlignment = Alignment.Center) {
    Box {
      icon()
      LeftPinDot()
    }
  }
}
