package works.airos.summit.browser

import android.os.Handler
import android.os.Looper

/** PageKeysJni.cpp: whether a page used a key pressed with Ctrl. */
internal object PageKeysNative {
  @JvmStatic external fun attach(view: Long): Boolean

  var handler: ((view: Long, keyval: Int, handled: Boolean) -> Unit)? = null

  /** Called by the engine, on the main thread; the page must not be closed in it. */
  @JvmStatic fun answered(view: Long, keyval: Int, handled: Boolean) { handler?.invoke(view, keyval, handled) }
}

/**
 * Keys that a page may use before Summit's command does (#1224): Find, Reload and zoom. The command runs when the page
 * leaves the key alone, does not answer within a second or has no process any more.
 */
class PageKeys {
  private class Press(val view: Long, val character: Int, val run: () -> Unit) {
    /** The command ran meanwhile; the answer is still to come. */
    var late = false
  }

  private val handler = Handler(Looper.getMainLooper())
  private val pages = mutableSetOf<Long>()
  private val presses = mutableListOf<Press>()

  init { PageKeysNative.handler = ::answered }

  fun attach(tab: Tab) {
    val view = tab.page?.engineHandle ?: return
    // The address of a closed page may be used again.
    presses.removeAll { it.view == view }
    if (PageKeysNative.attach(view)) pages += view else pages -= view
  }

  /** Whether [tab]'s page gets this press first, a key that types [character]; the caller then sends it there. */
  fun offer(tab: Tab, character: Int, run: () -> Unit): Boolean {
    val view = tab.page?.engineHandle ?: return false
    // The engine's name for another character is not known here.
    if (view !in pages || character !in 0x20..0x7f || tab.crashed) return false
    val press = Press(view, character, run)
    presses += press
    handler.postDelayed({
      if (press in presses && !press.late) {
        press.late = true
        press.run()
      }
    }, ANSWER_MS)
    return true
  }

  private fun answered(view: Long, keyval: Int, handled: Boolean) {
    // The keyval of a character of ASCII is the character. Not found: a key that was not offered, such as Ctrl+B.
    val press = presses.firstOrNull { it.view == view && it.character == keyval } ?: return
    // Answers come in order, so earlier presses get none any more.
    val passed = presses.takeWhile { it !== press }.filter { it.view == view }
    presses.removeAll(passed + press)
    (passed + if (handled) emptyList() else listOf(press)).filter { !it.late }.forEach { handler.post(it.run) }
  }

  /** The page's process is gone, and the answers with it. */
  fun ended(tab: Tab) {
    val view = tab.page?.engineHandle ?: return
    val open = presses.filter { it.view == view }
    presses.removeAll(open)
    open.filter { !it.late }.forEach { handler.post(it.run) }
  }

  private companion object {
    /** A page that is busy for longer does not keep Summit's command from the person. */
    const val ANSWER_MS = 1000L
  }
}
