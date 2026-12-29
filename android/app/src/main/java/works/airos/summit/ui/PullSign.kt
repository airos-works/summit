package works.airos.summit.ui

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.snap
import androidx.compose.animation.core.spring
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import kotlinx.coroutines.withTimeoutOrNull
import works.airos.summit.browser.Browser
import works.airos.summit.browser.PullToReloadNative
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

private val SignSize = 40.dp

/** How long the sign stays after the finger left, at least and at most; in between it goes when the page arrives. */
private const val SIGN_AT_LEAST_MS = 600L
private const val SIGN_AT_MOST_MS = 8000L

/** The sign that comes out over the top of [tab]'s page while it is pulled (browser/PullToReload.kt). */
@Composable
internal fun PullSign(browser: Browser, tab: Tab) {
  val pull = browser.pullToReload
  DisposableEffect(tab) { onDispose { if (pull.tab === tab) pull.none() } }
  val shown = pull.tab === tab
  val reloading = shown && pull.reloading
  val ready = shown && PullToReloadNative.reloads(pull.distance)
  val still = SummitCore.flag("reduceMotion")
  val goal = if (reloading) PullToReloadNative.rest() else if (shown) PullToReloadNative.sign(pull.distance) else 0f
  // It is where the finger is, and goes back by itself.
  val out by animateFloatAsState(goal, if (still || shown && !reloading) snap() else spring(), label = "pull")

  val haptics = LocalHapticFeedback.current
  LaunchedEffect(ready) { if (ready && !reloading) haptics.performHapticFeedback(HapticFeedbackType.LongPress) }
  LaunchedEffect(reloading) {
    if (!reloading) return@LaunchedEffect
    delay(SIGN_AT_LEAST_MS)
    withTimeoutOrNull(SIGN_AT_MOST_MS) { while (tab.loading && tab.progress < 60) delay(50) }
    pull.none()
  }
  if (out <= 0f) return
  Box(Modifier.fillMaxSize().clipToBounds(), contentAlignment = Alignment.TopCenter) {
    Surface(
      shape = CircleShape,
      color = if (ready) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh,
      contentColor = if (ready) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurfaceVariant,
      shadowElevation = 3.dp,
      modifier = Modifier.size(SignSize).graphicsLayer { translationY = (out.dp - SignSize).toPx() },
    ) {
      if (reloading && !still) CircularProgressIndicator(Modifier.padding(10.dp), strokeWidth = 2.dp)
      else Icon(SummitIcons.Reload, null, Modifier.padding(9.dp).rotate(if (still) 0f else pull.distance.toFloat() * 2))
    }
  }
}
