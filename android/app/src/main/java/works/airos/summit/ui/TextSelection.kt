package works.airos.summit.ui

import android.content.ClipData
import android.content.Intent
import android.widget.Toast
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.systemGestureExclusion
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import kotlin.math.roundToInt
import works.airos.summit.browser.Browser
import works.airos.summit.browser.PageTranslation
import works.airos.summit.browser.Tab
import works.airos.summit.browser.TextSelection

private val HandleSize = 22.dp
private val HandleTouch = 44.dp

/**
 * The page slot's gestures while text is selected (TextSelection): a tap on the page can end the selection there and
 * a scroll moves it, so where it is is looked up once the gesture ends. Observed by the page's parent, so the page
 * still gets every touch.
 */
internal fun Modifier.textSelectionGestures(browser: Browser, selection: TextSelection?): Modifier =
  if (selection == null) this else pointerInput(selection) {
    awaitEachGesture {
      awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
      do {
        val event = awaitPointerEvent(PointerEventPass.Initial)
      } while (event.changes.any { it.pressed })
      browser.textSelectionMoved()
    }
  }

/** The selection's handles and its bar (Copy, Share, Select all, Web search), over the page's view. */
@Composable
internal fun TextSelectionLayer(browser: Browser, tab: Tab) {
  val selection = browser.textSelection?.takeIf { it.tab === tab } ?: return
  val geometry = selection.geometry ?: return
  if (selection.moving) return
  val context = LocalContext.current
  val density = LocalDensity.current
  // Physical pixels per logical pixel of the page's view.
  val scale = browser.view?.scale ?: density.density
  val handle = with(density) { HandleSize.toPx() }
  val touch = with(density) { HandleTouch.toPx() }

  BoxWithConstraints(Modifier.fillMaxSize()) {
    val width = constraints.maxWidth
    val height = constraints.maxHeight
    for (which in listOf("start", "end")) {
      key(which) {
        val start = which == "start"
        val x = (if (start) geometry.startX else geometry.endX) * scale
        val y = (if (start) geometry.startY else geometry.endY) * scale
        val lineHeight = (if (start) geometry.startHeight else geometry.endHeight) * scale
        // The handle being dragged, as the selection's end it now is (they swap when they cross).
        var dragging by remember { mutableStateOf(which) }
        var drag by remember { mutableStateOf(Offset.Zero) }
        // As on Android: the start's handle hangs left of the selection's start, the end's right of its end, each
        // with the corner that points at the text; the touch area is wider than the handle, centred on it. At the
        // window's edge a handle hangs the other way, as Chrome's do: the start's was mostly off the screen for text
        // at the left edge, and too close to it to drag, where the edge's swipe is Back.
        val hangsLeft = if (start) x - handle >= 0 else x + handle > width
        val handleLeft = if (hangsLeft) x - handle else x
        val touchLeft = (handleLeft - (touch - handle) / 2).coerceIn(0f, (width - touch).coerceAtLeast(0f))
        Box(
          Modifier.offset { IntOffset(touchLeft.roundToInt(), y.roundToInt()) }.size(HandleTouch)
            .systemGestureExclusion()
            .semantics { contentDescription = if (start) "Selection start" else "Selection end" }
            .pointerInput(selection, which) {
              detectDragGestures(
                onDragStart = {
                  dragging = which
                  drag = Offset.Zero
                },
                onDrag = { change, amount ->
                  change.consume()
                  drag += amount
                  // The text the handle points at: its corner, half a line up.
                  val px = x + drag.x
                  val py = y + drag.y - lineHeight / 2
                  selection.moveEnd(dragging, px / scale, py / scale) { dragging = it }
                },
              )
            },
          contentAlignment = Alignment.TopStart,
        ) {
          val color = MaterialTheme.colorScheme.primary
          Canvas(Modifier.offset { IntOffset((handleLeft - touchLeft).roundToInt(), 0) }.size(HandleSize)) {
            val r = size.minDimension / 2
            drawCircle(color, r, Offset(r, r))
            drawRect(color, if (hangsLeft) Offset(r, 0f) else Offset.Zero, Size(r, r))
          }
        }
      }
    }

    var barSize by remember { mutableIntStateOf(0) }
    var barHeight by remember { mutableIntStateOf(0) }
    val margin = with(density) { 8.dp.toPx() }
    val above = geometry.top * scale - barHeight - margin
    val below = geometry.bottom * scale + touch + margin
    val barY = when {
      above >= margin -> above
      below + barHeight <= height - margin -> below
      else -> (height - barHeight) / 2f
    }
    val centre = (geometry.left + geometry.right) / 2 * scale
    val barX = (centre - barSize / 2f).coerceIn(margin, (width - barSize - margin).coerceAtLeast(margin))
    Surface(
      shape = RoundedCornerShape(10.dp),
      tonalElevation = 3.dp,
      shadowElevation = 6.dp,
      modifier = Modifier.offset { IntOffset(barX.roundToInt(), barY.roundToInt()) }.onSizeChanged {
        barSize = it.width
        barHeight = it.height
      },
    ) {
      // A second line where the buttons need it: a narrow window or a large font.
      FlowRow {
        TextButton(onClick = {
          context.getSystemService(android.content.ClipboardManager::class.java)
            ?.setPrimaryClip(ClipData.newPlainText("Text", geometry.text))
          selection.end()
        }) { Text("Copy") }
        TextButton(onClick = {
          val send = Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, geometry.text)
          context.startActivity(Intent.createChooser(send, null))
          selection.end()
        }) { Text("Share") }
        TextButton(onClick = { selection.selectAll() }) { Text("Select all") }
        if (geometry.text.length <= MAX_SEARCH) {
          TextButton(onClick = {
            val text = geometry.text.trim().replace(Regex("\\s+"), " ")
            selection.end()
            browser.searchInNewTab(tab, text)
          }) { Text("Web search") }
        }
        if (!tab.tor && geometry.text.length <= PageTranslation.MAX_SELECTED) TextButton(onClick = {
          val text = geometry.text
          selection.end()
          browser.translation.translateSelected(tab, text)
        }) { Text("Translate") }
        TextButton(onClick = {
          if (browser.speech.speaking) browser.speech.stop()
          else browser.speech.read(geometry.text, geometry.language, offline = tab.private || tab.tor || tab.visit != null) {
            Toast.makeText(context, it, Toast.LENGTH_LONG).show()
          }
        }) { Text(if (browser.speech.speaking) "Stop reading" else "Read aloud") }
        if (tab.url.startsWith("https://") || tab.url.startsWith("http://")) {
          TextButton(onClick = {
            selection.highlightLink(browser.privacy.copiedAddress(tab, tab.url)) { link, message ->
              if (link != null) {
                context.getSystemService(android.content.ClipboardManager::class.java)
                  ?.setPrimaryClip(ClipData.newPlainText("Link", link))
                selection.end()
              }
              // Android 13 and later show what was copied; only a failure needs words.
              else Toast.makeText(context, message, Toast.LENGTH_LONG).show()
            }
          }) { Text("Copy link with highlight") }
        }
      }
    }
  }
}

private const val MAX_SEARCH = 200
