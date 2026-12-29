package works.airos.summit.browser

import android.app.Activity
import android.os.Handler
import android.os.Looper
import android.view.Choreographer
import android.view.KeyCharacterMap
import android.view.KeyEvent
import org.wpewebkit.wpeview.WebView
import works.airos.summit.BuildConfig

/**
 * The way of the focus from the page to the address field that a key asks for. The field may be a few frames away, and
 * the input method, which also gets the keys of a hardware keyboard first, needs longer to change over: what is typed
 * meanwhile waits for the field. Main thread.
 */
class AddressFocus(private val window: () -> Activity?, private val view: () -> WebView?) {
  /** Set by the address field while it is there: takes the focus. */
  internal var take: (() -> Unit)? = null
  private val handler = Handler(Looper.getMainLooper())
  private val keys = ArrayDeque<KeyEvent>()
  /** From the key that asks for the address field until the input method has it too. */
  private var coming = false
  private var there = false
  private var sending = false
  private var passing = false
  private var composing = ""
  private val end = Runnable { end() }
  private val holder = object : WebView.InputHolder {
    override fun onKeyEvent(event: KeyEvent) { hold(event) }
    override fun onText(text: String, composing: Boolean) {
      val before = this@AddressFocus.composing
      this@AddressFocus.composing = if (composing) text else ""
      val added = if (text.startsWith(before)) text.substring(before.length) else if (composing) "" else text
      if (added.isEmpty()) return
      KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD).getEvents(added.toCharArray())?.forEach(::hold)
    }
  }

  /** Debug builds: `setprop debug.summit.address` "delay1500" (the field takes the focus late), "nohold" (keys go on). */
  private val test: String get() = if (!BuildConfig.DEBUG) "" else
    runCatching { ProcessBuilder("getprop", "debug.summit.address").start().inputStream.bufferedReader().readText().trim() }.getOrDefault("")
  internal var testDelay = 0L
    private set

  /** The selected tab's address is to get the focus: its [Tab.focusAddress] is set. */
  fun coming() {
    keys.clear()
    end()
    val now = test
    testDelay = if ("delay" in now) now.filter { it.isDigit() }.toLongOrNull() ?: 0 else 0
    if ("nohold" !in now) {
      coming = true
      view()?.setInputHolder(holder)
      handler.postDelayed(end, FIELD_MS + testDelay)
    }
    if (testDelay == 0L) take?.invoke()
  }

  /** The same before the input method sees the key: until it has the address field, all of them go to the field. */
  fun holdsFirst(event: KeyEvent): Boolean {
    if (!coming || passing || event.isSystem) return false
    hold(event)
    return true
  }

  /** Whether the key waits for the address field. */
  fun holds(event: KeyEvent): Boolean {
    if (!coming || passing || event.isSystem || (there && keys.isEmpty())) return false
    hold(event)
    return true
  }

  /** The address field has the focus and shows the address that typing replaces: the held keys are its. */
  internal fun arrived() {
    if (!coming || there) return
    there = true
    handler.removeCallbacks(end)
    handler.postDelayed(end, INPUT_METHOD_MS)
    send()
  }

  /** The address field lost the focus again: what is held is for no one. */
  internal fun left() {
    if (!there) return
    keys.clear()
    end()
  }

  private fun hold(event: KeyEvent) {
    keys += KeyEvent(event)
    send()
  }

  /** One key at a time: the field has to show what the one before did. */
  private fun send() {
    if (!there || sending || keys.isEmpty()) return
    sending = true
    window()?.let { passing = true; it.dispatchKeyEvent(keys.removeFirst()); passing = false } ?: keys.clear()
    Choreographer.getInstance().postFrameCallback {
      Choreographer.getInstance().postFrameCallback {
        sending = false
        send()
      }
    }
  }

  private fun end() {
    handler.removeCallbacks(end)
    if (there && keys.isNotEmpty()) {
      handler.postDelayed(end, INPUT_METHOD_MS)
      return
    }
    coming = false
    there = false
    composing = ""
    keys.clear()
    view()?.setInputHolder(null)
  }

  private companion object {
    // Longer than a field needs on a busy device. Without one, as on a page that fills the screen, the keys are dropped.
    const val FIELD_MS = 2000L
    // The input method has the address field by then.
    const val INPUT_METHOD_MS = 1000L
  }
}
