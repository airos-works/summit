package works.airos.summit.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.boundsInWindow
import androidx.compose.ui.layout.layout
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.PictureInPicture
import kotlin.math.roundToInt

/**
 * The browser, and over it the video of a tab that was left (#719). In Android's Picture in Picture window only the
 * video shows; the browser keeps the size it had, so that the page does not lay out for a window of a few centimeters.
 */
@Composable
internal fun PictureInPictureHost(browser: Browser, content: @Composable () -> Unit) {
  val picture = browser.pictureInPicture
  val inWindow = picture.inSystemWindow
  var full by remember { mutableStateOf<Constraints?>(null) }
  Box(Modifier.fillMaxSize()) {
    Box(Modifier.layout { measurable, constraints ->
      if (!inWindow) full = constraints
      val placeable = measurable.measure(if (inWindow) full ?: constraints else constraints)
      layout(constraints.maxWidth, constraints.maxHeight) { placeable.place(0, 0) }
    }) { content() }
    if (inWindow) Box(Modifier.fillMaxSize().background(Color.Black), contentAlignment = Alignment.Center) {
      Frame(picture, Modifier.fillMaxSize())
    } else if (picture.tab != null && picture.tab !== browser.selected && picture.picture != null) FloatingPicture(browser)
  }
}

@Composable
private fun Frame(picture: PictureInPicture, modifier: Modifier) {
  val shown = picture.picture ?: return
  // Read here, so that each frame draws the bitmap again.
  val frame = picture.frame
  val image = remember(shown, frame) { shown.asImageBitmap() }
  Image(image, null, modifier, contentScale = ContentScale.Fit)
}

/** Above the bottom toolbar; it can be dragged anywhere. A tap goes back to the video's tab. */
@Composable
private fun FloatingPicture(browser: Browser) {
  val picture = browser.pictureInPicture
  val tab = picture.tab ?: return
  var moved by remember { mutableStateOf(Offset.Zero) }
  DisposableEffect(Unit) { onDispose { browser.pictureBounds = null } }
  BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding().padding(start = 12.dp, end = 12.dp, top = 64.dp, bottom = 68.dp),
    contentAlignment = Alignment.BottomEnd) {
    val space = constraints
    var size by remember { mutableStateOf(androidx.compose.ui.unit.IntSize.Zero) }
    fun kept(offset: Offset) = Offset(offset.x.coerceIn(-(space.maxWidth - size.width).coerceAtLeast(0).toFloat(), 0f),
      offset.y.coerceIn(-(space.maxHeight - size.height).coerceAtLeast(0).toFloat(), 0f))
    val aspect = picture.aspect.toFloat()
    Box(Modifier.offset { kept(moved).let { IntOffset(it.x.roundToInt(), it.y.roundToInt()) } }
      .width(if (maxWidth < 600.dp) (if (aspect < 1) 132.dp else 232.dp) else (if (aspect < 1) 200.dp else 340.dp)).aspectRatio(aspect)
      .onGloballyPositioned {
        size = it.size
        val bounds = it.boundsInWindow()
        browser.pictureBounds = android.graphics.Rect(bounds.left.toInt(), bounds.top.toInt(), bounds.right.toInt(), bounds.bottom.toInt())
      }
      .shadow(8.dp, RoundedCornerShape(12.dp)).clip(RoundedCornerShape(12.dp)).background(Color.Black)
      .pointerInput(Unit) {
        detectDragGestures { change, amount ->
          change.consume()
          moved = kept(kept(moved) + amount)
        }
      }
      .clickable(onClickLabel = "Go to the tab of the video") { browser.select(tab) }
      .semantics { contentDescription = "Picture in Picture: ${tab.displayTitle}" }) {
      Frame(picture, Modifier.fillMaxSize())
      Row(Modifier.align(Alignment.TopEnd)) {
        RoundButton(if (picture.paused) SummitIcons.Play else SummitIcons.Pause, if (picture.paused) "Play video" else "Pause video") { picture.toggle() }
        RoundButton(SummitIcons.Close, "Close Picture in Picture") { picture.close(byPerson = true) }
      }
    }
  }
}

@Composable
private fun RoundButton(icon: androidx.compose.ui.graphics.vector.ImageVector, label: String, onClick: () -> Unit) {
  IconButton(onClick = onClick, modifier = Modifier.size(48.dp)) {
    Box(Modifier.size(32.dp).background(Color.Black.copy(alpha = 0.6f), androidx.compose.foundation.shape.CircleShape), contentAlignment = Alignment.Center) {
      Icon(icon, label, Modifier.size(18.dp), tint = Color.White)
    }
  }
}
