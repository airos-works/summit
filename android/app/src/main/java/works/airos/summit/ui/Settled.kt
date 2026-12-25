package works.airos.summit.ui

import android.os.SystemClock
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember

private const val SETTLE_MS = 500L

/**
 * For the buttons of a question that a page brings up at any moment: what it returns runs an answer only once the
 * question has been there for half a second. A tap before that was meant for the page, or for the question before it.
 */
@Composable
internal fun settled(question: Any): (() -> Unit) -> Unit {
  val shown = remember(question) { SystemClock.uptimeMillis() }
  return { answer -> if (SystemClock.uptimeMillis() - shown >= SETTLE_MS) answer() }
}
