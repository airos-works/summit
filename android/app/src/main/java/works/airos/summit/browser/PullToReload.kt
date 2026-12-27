package works.airos.summit.browser

import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import works.airos.summit.core.SummitCore

/** PullToReloadJni.cpp: the engine's reports of a pull, and the marks (src/core/PullToReload.h), in dp. */
internal object PullToReloadNative {
  @JvmStatic external fun supported(): Boolean
  @JvmStatic external fun attach(view: Long, enabled: Boolean)
  @JvmStatic external fun mayPull(enabled: Boolean, fullScreen: Boolean, selectingText: Boolean, reloading: Boolean): Boolean
  @JvmStatic external fun sign(distance: Double): Float
  @JvmStatic external fun rest(): Float
  @JvmStatic external fun reloads(distance: Double): Boolean

  var handler: ((view: Long, distance: Double, ended: Boolean, cancelled: Boolean) -> Unit)? = null

  /** Called by the engine, on the main thread; the page must not be closed or loaded in it. */
  @JvmStatic fun pulled(view: Long, distance: Double, ended: Boolean, cancelled: Boolean) {
    handler?.invoke(view, distance, ended, cancelled)
  }
}

/**
 * Pulling a page down at its top loads it again (#969). The engine reports a drag only when the page leaves it alone:
 * none that a page or a scroller in it uses, or that touch-action or overscroll-behavior rules out. The sign is
 * ui/PullSign.kt.
 */
class PullToReload(private val browser: Browser) {
  /** The page that is pulled, or that loads again after a pull. */
  var tab by mutableStateOf<Tab?>(null)
    private set

  /** How far the finger has pulled [tab]'s page, in dp. */
  var distance by mutableStateOf(0.0)
    private set

  /** The finger is off and [tab]'s page loads again. */
  var reloading by mutableStateOf(false)
    private set

  private val handler = Handler(Looper.getMainLooper())

  /** The view whose drag goes on, and whether that drag may pull; asked once for each drag. */
  private var dragged = 0L
  private var allowed = false

  init { PullToReloadNative.handler = ::pulled }

  fun attach(tab: Tab) = PullToReloadNative.attach(tab.page?.engineHandle ?: 0, SummitCore.flag("pullToReload"))

  private fun pulled(view: Long, moved: Double, ended: Boolean, cancelled: Boolean) {
    val shown = browser.selected?.takeIf { browser.preview == null && it.page?.engineHandle == view }
    if (dragged != view) {
      dragged = view
      allowed = shown != null && PullToReloadNative.mayPull(SummitCore.flag("pullToReload"), browser.fullscreen,
        browser.textSelection != null, reloading)
    }
    if (ended) dragged = 0
    if (!allowed) return
    if (shown == null || browser.fullscreen || browser.textSelection != null ||
      ended && (cancelled || !PullToReloadNative.reloads(moved))) {
      allowed = false
      return none()
    }
    tab = shown
    distance = moved
    if (!ended) return
    reloading = true
    handler.post {
      val page = shown.page
      if (tab !== shown || shown !== browser.visibleTab || page == null || page.engineHandle != view) {
        none()
        return@post
      }
      // A gesture can discard a draft even on pages without a beforeunload handler.
      // Ask only after the threshold, outside the touch callback and in an isolated world.
      val document = shown.mediaDocument
      fun current() = shown === browser.visibleTab && shown.page === page && shown.mediaDocument == document
      page.evaluateJavascriptInWorld("summit-energy-saver", EnergyNative.editedFormScript()) { edited ->
        if (tab !== shown || !current()) return@evaluateJavascriptInWorld
        if (edited == "false") browser.reload(shown)
        else {
          none()
          if (edited == "true") browser.ask(Browser.Question(
            "Reload this page?", "You may lose changes you made to a form.", "Reload", "Cancel",
            closed = { it === shown }, over = { it === shown },
          ) { yes -> if (yes && current()) browser.reload(shown) })
        }
      }
    }
  }

  /** The sign goes: nothing was loaded, or enough of it arrived. */
  fun none() {
    tab = null
    distance = 0.0
    reloading = false
  }
}
