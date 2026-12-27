package works.airos.summit.browser

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.os.SystemClock
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject

/** EnergyJni.cpp: core/EnergySaver's rules, as Linux and air/OS use them. */
object EnergyNative {
  @JvmStatic external fun update(batterySaver: Boolean): Boolean
  @JvmStatic external fun unload(tabs: String, now: Long): String
  @JvmStatic external fun editedFormScript(): String
  /**
   * Freezes and wakes the hidden pages that are due (HiddenPages). [0]: when to look again, or 0; then the tabs that are
   * due but were not asked for changed forms yet.
   */
  @JvmStatic external fun freeze(tabs: LongArray, webViews: LongArray, shown: BooleanArray, awake: BooleanArray, asked: BooleanArray, now: Long): LongArray
  @JvmStatic external fun capturing(webView: Long): Boolean
  @JvmStatic external fun sending(webView: Long): Boolean
  @JvmStatic external fun unloadChoices(): String
  @JvmStatic external fun unloadedText(unloaded: Int, kept: String): String
}

/**
 * Energy Saver (#626, docs/energy-saver.md): with Android's Battery Saver, always, or never. While it saves, pages
 * draw at most 30 times a second, Summit's own periodic work runs less often, and tabs not used for a while are
 * unloaded, unless something would be lost. In the background onBackground's own timer lets go of the pages.
 */
class EnergySaver(private val context: Context, private val browser: Browser) {
  private val handler = Handler(Looper.getMainLooper())
  private val power = context.getSystemService(PowerManager::class.java)
  private val check = Runnable { unloadUnused() }
  private var foreground = false
  private var saving = false

  private var started = false

  /** With the first page: the engine is loaded, and takes the mode for its web processes, those started later too. */
  fun start() {
    if (started) return
    started = true
    context.registerReceiver(object : BroadcastReceiver() {
      override fun onReceive(context: Context, intent: Intent) = update()
    }, IntentFilter(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED), Context.RECEIVER_NOT_EXPORTED)
    update()
  }

  /** Battery Saver or a setting changed. */
  fun update() {
    val now = EnergyNative.update(power?.isPowerSaveMode == true)
    if (now != saving) Log.i(TAG, if (now) "Energy Saver saves" else "Energy Saver does not save")
    saving = now
    schedule(0)
  }

  fun foreground(on: Boolean) {
    foreground = on
    if (on && started) update() else handler.removeCallbacks(check)
  }

  private fun schedule(delay: Long) {
    handler.removeCallbacks(check)
    if (saving && foreground) handler.postDelayed(check, delay.coerceAtLeast(INTERVAL_MS))
  }

  private fun unloadUnused() {
    val now = SystemClock.uptimeMillis()
    val list = JSONArray()
    for (tab in browser.tabs) list.put(state(tab, now))
    val answer = JSONObject(EnergyNative.unload(list.toString(), now))
    val id = answer.optLong("unload")
    if (id != 0L) browser.tabs.firstOrNull { it.id == id }?.let(::askThenUnload)
    // A tab kept by a veto that ends (sound, a call) is looked at again within minutes; one used since is not due yet.
    val next = answer.optLong("next")
    schedule(if (id != 0L) INTERVAL_MS else if (next > now) minOf(next - now, RECHECK_MS) else RECHECK_MS)
  }

  private fun state(tab: Tab, now: Long): JSONObject {
    val page = tab.page
    return JSONObject().put("id", tab.id).put("url", tab.url).put("used", tab.lastShown)
      .put("shown", tab === browser.selected).put("unloaded", page == null).put("audible", tab.playingAudio)
      .put("capturing", page != null && EnergyNative.capturing(page.engineHandle))
      .put("discardable", tab.autoDiscardable).put("visit", tab.visit != null)
      .put("busy", tab.loading || tab.crashed || tab.readerActive || tab.failedLoad.isNotEmpty() || tab.extensionPage)
      .put("post", tab.postPage).put("form", tab.formKeptUntil > now)
  }

  /** Asks the page, in a world of its own, whether a form has changes that were not sent. */
  private fun askThenUnload(tab: Tab) {
    val page = tab.page ?: return
    // Until it answers (a page may be busy), and for a while after yes, as the desktops.
    tab.formKeptUntil = SystemClock.uptimeMillis() + NO_ANSWER_MS
    page.evaluateJavascriptInWorld("summit-energy-saver", EnergyNative.editedFormScript()) { answer ->
      if (tab.page !== page) return@evaluateJavascriptInWorld
      if (answer == "true") {
        tab.formKeptUntil = SystemClock.uptimeMillis() + FORM_KEPT_MS
        Log.i(TAG, "Energy Saver kept a tab with a changed form")
      } else if (answer == "false") {
        tab.formKeptUntil = 0
        // Selected, or playing, since it was asked?
        val now = SystemClock.uptimeMillis()
        val due = JSONObject(EnergyNative.unload(JSONArray().put(state(tab, now)).toString(), now)).optLong("unload") == tab.id
        if (saving && due && browser.discard(tab)) {
          Log.i(TAG, "Energy Saver unloaded tab ${tab.id}")
          browser.extensions.syncTabs()
        }
      }
    }
  }

  internal companion object {
    private const val TAG = "Summit"
    private const val INTERVAL_MS = 10_000L
    private const val RECHECK_MS = 5 * 60_000L
    const val NO_ANSWER_MS = 60_000L
    const val FORM_KEPT_MS = 10 * 60_000L
  }
}
