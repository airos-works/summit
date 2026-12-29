package works.airos.summit.browser

import android.net.Uri
import android.os.Handler
import android.os.SystemClock
import android.util.Log

/**
 * Freezes the pages of tabs that are out of sight for a while (#1105, docs/tab-discarding.md), by the rules every Summit
 * shares (core/TabFreezing.h): workers, timers and small requests without end stop. Only while Summit is in front; in
 * the background Android freezes all of its processes itself.
 */
class HiddenPages(private val browser: Browser, private val handler: Handler) {
  private val check = Runnable { update() }
  private var foreground = false

  fun foreground(on: Boolean) {
    foreground = on
    if (on) schedule() else handler.removeCallbacks(check)
  }

  /** A tab is shown, pinned, or plays sound: a frozen page goes on at once. */
  fun schedule() {
    handler.removeCallbacks(check)
    if (foreground) handler.post(check)
  }

  private fun update() {
    handler.removeCallbacks(check)
    if (!foreground) return
    val now = SystemClock.uptimeMillis()
    val live = browser.tabs.filter { it.live && !it.crashed }
    val views = LongArray(live.size) { live[it].page!!.engineHandle }
    val shown = BooleanArray(live.size) { onScreen(live[it]) }
    val awake = BooleanArray(live.size) { !shown[it] && staysAwake(live[it]) }
    // A page with typed text stays awake: it may save a draft now and then. It is asked once, when its time has come.
    val asked = BooleanArray(live.size) { live[it].editedForm != null }
    val answer = EnergyNative.freeze(LongArray(live.size) { live[it].id }, views, shown, awake, asked, now)
    for (i in 1 until answer.size) live.firstOrNull { it.id == answer[i] }?.let(::askForForms)
    if (answer[0] > 0) handler.postDelayed(check, (answer[0] - now).coerceAtLeast(500))
  }

  private fun onScreen(tab: Tab) = tab === browser.selected || tab === browser.preview || browser.pictureInPicture.tab === tab

  private fun staysAwake(tab: Tab) = tab.playingAudio || tab.pinned || tab.extensionPage || tab.readerActive ||
    tab.editedForm == true || tab.url.isEmpty() || tab.url.startsWith("summit:") || browser.inUse(tab) || browser.heldByMedia(tab) ||
    browser.downloads.running().any { it.tabId == tab.id } ||
    Permissions.get(browser).answer(tab, originOf(tab.url), listOf("notifications")) == "allow"

  private fun originOf(url: String) = Uri.parse(url).let { "${it.scheme}://${it.encodedAuthority?.substringAfterLast('@')}" }

  private fun askForForms(tab: Tab) {
    val page = tab.page ?: return
    val document = tab.mediaDocument
    val shown = tab.lastShown
    page.evaluateJavascriptInWorld("summit-energy-saver", EnergyNative.editedFormScript()) { answer ->
      handler.post {
        if (tab.page !== page || onScreen(tab) || tab.mediaDocument != document || tab.lastShown != shown) return@post
        // An interrupted script is not an answer. Leave the page running until the next check.
        if (answer != "true" && answer != "false") return@post
        tab.editedForm = answer == "true"
        if (tab.editedForm == true) Log.i(TAG, "tab ${tab.id} stays awake: it has a changed form")
        update()
      }
    }
  }

  private companion object {
    const val TAG = "Summit"
  }
}
