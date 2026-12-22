package works.airos.summit.ui

import androidx.compose.animation.core.VectorConverter
import androidx.compose.animation.core.animate
import androidx.compose.animation.core.spring
import androidx.compose.foundation.gestures.ScrollableState
import androidx.compose.foundation.gestures.detectDragGesturesAfterLongPress
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.onLongClick
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlin.math.roundToInt
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

/**
 * Moves a tab among the others with a long press and drag, as in Chrome and Safari: the tablet strip, the vertical
 * tabs and the tab switcher's grid. The tab follows the finger, and takes a neighbour's place once past half of it, at
 * once (Browser.moveTab), so the session and extensions follow. Pinned tabs stay among the pinned ones.
 *
 * The tabs lie in equal cells, [columns] to a row, [step] pixels apart; [tabs] is what is in them now, in order.
 */
internal class TabReorder(private val browser: Browser, private val scope: CoroutineScope) {
  var tabs: () -> List<Tab> = { emptyList() }
  var columns = 1
  var step = Offset(1f, 1f)
  /** Called with the cells a tab moved between (the grid keeps its scroll position). */
  var onMoved: (from: Int, to: Int) -> Unit = { _, _ -> }

  /** Puts a tab where another is. The switcher moves whole groups. */
  var move: (Tab, Tab) -> Unit = { tab, other -> browser.moveTab(tab, browser.tabs.indexOf(other)) }

  /** The lifted tab, and how far it is from its cell. */
  var tab by mutableStateOf<Tab?>(null)
    private set
  var offset by mutableStateOf(Offset.Zero)
    private set
  /** Past the touch slop: a long press that never gets there opens the tab's menu instead. */
  var moving by mutableStateOf(false)
    private set
  private var travelled = 0f
  private var settling: Job? = null

  fun lift(tab: Tab) {
    settling?.cancel()
    offset = Offset.Zero
    travelled = 0f
    moving = false
    this.tab = tab
  }

  fun drag(amount: Offset, slop: Float) {
    // One row, or one column, moves along itself only.
    val along = Offset(if (columns == 1) 0f else amount.x, if (columns == Int.MAX_VALUE) 0f else amount.y)
    travelled += along.getDistance()
    if (travelled >= slop) moving = true
    offset += along
    place()
  }

  /** The tabs scrolled under the finger. */
  fun scrolled(by: Offset) {
    offset += by
    place()
  }

  private fun place() {
    val tab = tab ?: return
    val list = tabs()
    val from = list.indexOf(tab)
    if (from < 0) return
    val peers = list.indices.filter { list[it].pinned == tab.pinned }
    val column = (from % columns + (offset.x / step.x).roundToInt()).coerceIn(0, minOf(columns, list.size) - 1)
    val row = (from / columns + (offset.y / step.y).roundToInt()).coerceIn(0, (list.size - 1) / columns)
    val to = (row * columns + column).coerceIn(peers.first(), peers.last())
    if (to == from) return
    move(tab, list[to])
    offset -= Offset((to % columns - from % columns) * step.x, (to / columns - from / columns) * step.y)
    onMoved(from, to)
  }

  /** The finger went up: the tab goes to its cell. */
  fun drop() {
    val lifted = tab ?: return
    if (SummitCore.flag("reduceMotion") || offset == Offset.Zero) return cancel()
    settling = scope.launch {
      animate(Offset.VectorConverter, offset, Offset.Zero, animationSpec = spring(dampingRatio = 1f, stiffness = 900f)) { value, _ ->
        offset = value
      }
      if (tab === lifted) cancel()
    }
  }

  fun cancel() {
    tab = null
    offset = Offset.Zero
    moving = false
  }

  /** One place back (-1) or forward (1), for screen readers. */
  fun moveBy(tab: Tab, by: Int): Boolean {
    val list = tabs()
    val from = list.indexOf(tab)
    val neighbour = list.getOrNull(from + by)?.takeIf { from >= 0 && it.pinned == tab.pinned } ?: return false
    move(tab, neighbour)
    onMoved(from, from + by)
    return true
  }
}

@Composable
internal fun rememberTabReorder(browser: Browser): TabReorder {
  val scope = rememberCoroutineScope()
  return remember(browser) { TabReorder(browser, scope) }
}

/**
 * Scrolls while the lifted tab is dragged over an edge of the view, faster the further it is over: [start] is its place
 * along the view now, [extent] its length there and [viewport] the view's.
 */
@Composable
internal fun TabReorderScroll(reorder: TabReorder, scroll: ScrollableState, vertical: Boolean, extent: Float, viewport: () -> Int,
  start: () -> Float?) {
  val fastest = with(LocalDensity.current) { 1200.dp.toPx() }
  val place by rememberUpdatedState(start)
  val length by rememberUpdatedState(extent)
  LaunchedEffect(reorder.moving) {
    if (!reorder.moving) return@LaunchedEffect
    var before = withFrameNanos { it }
    while (reorder.moving) {
      val now = withFrameNanos { it }
      val seconds = ((now - before) / 1e9f).coerceAtMost(0.05f)
      before = now
      val at = place() ?: continue
      val over = if (at < 0) at else (at + length - viewport()).coerceAtLeast(0f)
      if (over == 0f || length <= 0f) continue
      val by = scroll.dispatchRawDelta((over / length).coerceIn(-1f, 1f) * fastest * seconds)
      if (by != 0f) reorder.scrolled(if (vertical) Offset(0f, by) else Offset(by, 0f))
    }
  }
}

/**
 * The long press and drag of [tab], and for screen readers its menu and a step [back] or [forward]. Goes inside the
 * tab's click: it sees a release first (the main pass goes inwards out) and consumes the one that ends a long press or a
 * drag, which would otherwise also select the tab.
 */
@Composable
internal fun Modifier.tabReorder(reorder: TabReorder, tab: Tab, back: String, forward: String, onMenu: () -> Unit): Modifier {
  val haptics = LocalHapticFeedback.current
  val menu by rememberUpdatedState(onMenu)
  return pointerInput(tab) {
    detectDragGesturesAfterLongPress(
      onDragStart = {
        haptics.performHapticFeedback(HapticFeedbackType.LongPress)
        reorder.lift(tab)
      },
      onDrag = { change, amount ->
        change.consume()
        reorder.drag(amount, viewConfiguration.touchSlop)
      },
      onDragEnd = {
        val moved = reorder.moving
        if (moved) reorder.drop() else reorder.cancel()
        if (!moved) menu()
      },
      onDragCancel = { reorder.cancel() },
    )
  }.semantics {
    onLongClick("Tab options") { menu(); true }
    customActions = listOf(
      CustomAccessibilityAction(back) { reorder.moveBy(tab, -1) },
      CustomAccessibilityAction(forward) { reorder.moveBy(tab, 1) },
    )
  }
}
