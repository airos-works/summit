package works.airos.summit.ui

import androidx.compose.animation.core.animate
import androidx.compose.animation.core.spring
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.AbsoluteAlignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.util.VelocityTracker
import androidx.compose.ui.input.pointer.util.addPointerInputChange
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import kotlin.math.abs
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

/** The tab before (-1) or after (1) [tab] in its list, null at the ends. */
internal fun neighbor(browser: Browser, tab: Tab, step: Int): Tab? {
  val tabs = browser.peers(tab)
  val at = tabs.indexOf(tab)
  return if (at < 0) null else tabs.getOrNull(at + step)
}

/**
 * A sideways swipe over the toolbar shows the next or the previous tab (#1374), as the finger pulls it in: its name
 * comes in from the side. At either end the toolbar gives way a little and comes back.
 */
@Composable
internal fun ToolbarSwipe(browser: Browser, tab: Tab?, enabled: Boolean, content: @Composable () -> Unit) {
  var drag by remember(tab?.id) { mutableFloatStateOf(0f) }
  val scope = rememberCoroutineScope()
  var settling by remember { mutableStateOf<Job?>(null) }
  val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
  val fling = with(LocalDensity.current) { 400.dp.toPx() }
  fun target() = if (drag == 0f || tab == null) null else neighbor(browser, tab, if (drag < 0 != rtl) 1 else -1)
  Box(Modifier.clipToBounds().then(if (!enabled || tab == null) Modifier else Modifier.pointerInput(tab.id, rtl) {
    val speed = VelocityTracker()
    fun settle() {
      if (SummitCore.flag("reduceMotion")) drag = 0f
      else settling = scope.launch { animate(drag, 0f, animationSpec = spring(stiffness = 700f)) { value, _ -> drag = value } }
    }
    detectHorizontalDragGestures(
      onDragStart = {
        settling?.cancel()
        speed.resetTracking()
      },
      onDragEnd = {
        val velocity = speed.calculateVelocity().x
        // Pulled far enough, or thrown, and not on its way back.
        val far = abs(drag) > size.width * 0.35f && velocity * drag > -fling * abs(drag)
        val next = if (far || (abs(velocity) > fling && velocity * drag > 0)) target() else null
        if (next != null) browser.select(next) else settle()
      },
      onDragCancel = { settle() },
    ) { change, amount ->
      speed.addPointerInputChange(change)
      change.consume()
      drag += amount
    }
  })) {
    val next = target()
    if (next != null) Text(next.displayTitle, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.titleSmall,
      color = MaterialTheme.colorScheme.onSurface,
      // Only a picture of what the swipe does: screen readers have the tabs button's actions.
      modifier = Modifier.align(if (drag > 0) AbsoluteAlignment.CenterLeft else AbsoluteAlignment.CenterRight)
        .padding(horizontal = 20.dp).clearAndSetSemantics { }
        .graphicsLayer { alpha = (abs(drag) / 160.dp.toPx()).coerceIn(0f, 1f) })
    Box(Modifier.graphicsLayer {
      val end = target() == null
      translationX = if (end) drag * 0.15f else drag
      if (!end) alpha = (1f - abs(drag) / size.width.coerceAtLeast(1f)).coerceIn(0f, 1f)
    }) { content() }
  }
}
