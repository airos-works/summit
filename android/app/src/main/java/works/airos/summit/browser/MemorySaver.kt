package works.airos.summit.browser

import android.app.ActivityManager
import android.content.Context
import android.os.Handler
import android.os.SystemClock
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.core.SummitCore
import java.io.File
import java.util.concurrent.Executors

/**
 * Memory Saver (#735): besides the most pages Summit ever keeps on this device (Browser.maxLivePages), unused tabs are
 * unloaded by the rules every Summit shares (core/MemorySaver, PhoneBudgetFor), the heaviest first when Summit takes
 * much memory or Android is short of it. It looks once a minute while Summit is in front and more than one page is
 * loaded; in the background, Android's own trimming applies (Browser.onTrimMemory).
 */
class MemorySaver(private val browser: Browser, private val handler: Handler, context: Context) {
  private val appContext = context.applicationContext
  private val activities = appContext.getSystemService(ActivityManager::class.java)
  private val worker by lazy { Executors.newSingleThreadExecutor { Thread(it, "memory-saver") } }
  private val check = Runnable { measure() }
  private var foreground = false
  private var measuring = false

  /** What the saver remembers of a tab, for the rules that spare tabs in use. */
  internal class Use {
    val shown = ArrayDeque<Long>()
    var audibleUntil = 0L
    var unloaded = 0L
    var reopened = 0L
  }

  fun start() {
    foreground = true
    schedule()
  }

  fun stop() {
    foreground = false
    handler.removeCallbacks(check)
  }

  /** The pages or the setting changed. */
  fun schedule() {
    handler.removeCallbacks(check)
    if (foreground && browser.tabs.count { it.live } > 1) handler.postDelayed(check, INTERVAL_MS)
  }

  internal fun shown(tab: Tab, loading: Boolean) {
    val now = SystemClock.uptimeMillis()
    val use = tab.use
    use.shown += now
    while (use.shown.first() < now - TWO_HOURS_MS) use.shown.removeFirst()
    if (loading && use.unloaded > 0 && now - use.unloaded < HALF_HOUR_MS) use.reopened = now
    if (loading) use.unloaded = 0
  }

  private class Reading(val total: Long, val byProcess: Map<Int, Long>, val shortage: Long, val severe: Boolean)

  /** Off the main thread: a process's memory is added up by the kernel page by page. */
  private fun read(): Reading {
    val name = appContext.packageName
    val memory = activities.runningAppProcesses.orEmpty().filter { it.processName == name || it.processName.startsWith("$name:") }
      .associate { process ->
        val kib = runCatching {
          File("/proc/${process.pid}/smaps_rollup").useLines { lines -> lines.first { it.startsWith("Pss:") } }
            .filter { it.isDigit() }.toLong()
        }.getOrDefault(0L)
        (if (process.processName.contains(":WPEWebProcess")) process.pid else -process.pid) to kib * 1024
      }
    val system = ActivityManager.MemoryInfo().also { activities.getMemoryInfo(it) }
    // Android ends background apps below its threshold, and the one in front not long after.
    val missing = (system.threshold * 2 - system.availMem).coerceAtLeast(0)
    return Reading(memory.values.sum(), memory.filterKeys { it > 0 }, missing,
      system.lowMemory || system.availMem < system.threshold + system.threshold / 4)
  }

  private fun measure() {
    if (measuring || SummitCore.setting("memorySaver") == "off") return
    measuring = true
    worker.execute {
      val reading = read()
      handler.post {
        measuring = false
        if (foreground) decide(reading)
        schedule()
      }
    }
  }

  private fun decide(reading: Reading) {
    val now = SystemClock.uptimeMillis()
    val live = browser.tabs.filter { it.live }
    val processes = live.associateWith { it.page?.webProcessId ?: 0 }
    val sharing = processes.values.groupingBy { it }.eachCount()
    val even = if (live.isEmpty()) 0L else reading.byProcess.values.sum() / live.size
    val tabs = JSONArray()
    for (tab in live) {
      val process = processes.getValue(tab)
      val use = tab.use
      if (tab.playingAudio) use.audibleUntil = now
      tabs.put(JSONObject().put("id", tab.id).put("url", tab.url).put("lastUsed", tab.lastShown)
        .put("shown", tab === browser.selected || tab === browser.preview).put("audible", tab.playingAudio)
        .put("capturing", tab.page?.let { EnergyNative.capturing(it.engineHandle) } == true).put("post", tab.postPage)
        .put("discardable", tab.autoDiscardable).put("offTheRecord", tab.visit != null)
        .put("busy", tab.crashed || tab.loading || tab.readerActive || tab.failedLoad.isNotEmpty() || tab.extensionPage)
        .put("editedForm", tab.formKeptUntil > now).put("pinned", tab.pinned)
        // An engine that does not say which process shows a page: they count alike, and the longest unused goes first.
        .put("memory", reading.byProcess[process]?.div(sharing[process] ?: 1) ?: even)
        .put("audibleUntil", use.audibleUntil).put("reopened", use.reopened).put("switches", use.shown.size))
    }
    val ids = JSONArray(SummitCore.memorySaverTabs(tabs.toString(), now, reading.total, browser.deviceMemory,
      browser.maxLivePages, reading.shortage, reading.severe))
    if (ids.length() > 0) Log.i(TAG, "memory saver: Summit uses ${reading.total shr 20} MB, short of ${reading.shortage shr 20} MB, " +
      "${live.size} pages, unloads up to ${ids.length()}")
    for (i in 0 until ids.length()) live.firstOrNull { it.id == ids.getLong(i) }?.let { unload(it) }
  }

  /**
   * Unless the person typed something in it, which is asked in a world of its own. A page that does not answer stays,
   * too, or goes after [patience] ms.
   */
  fun unload(tab: Tab, patience: Long = 0) {
    val page = tab.page ?: return
    if (tab.askedToUnload) return
    tab.askedToUnload = true
    tab.formKeptUntil = SystemClock.uptimeMillis() + EnergySaver.NO_ANSWER_MS
    var open = true
    fun answered(edited: Boolean) {
      if (!open || tab.page !== page) return
      open = false
      tab.askedToUnload = false
      tab.formKeptUntil = if (edited) SystemClock.uptimeMillis() + EnergySaver.FORM_KEPT_MS else 0
      if (edited) {
        Log.i(TAG, "kept tab ${tab.id}, which has a changed form")
        // Another page may have to go instead.
        browser.scheduleBudgetCheck()
      } else if (tab !== browser.selected && tab !== browser.preview && browser.discard(tab)) {
        tab.use.unloaded = SystemClock.uptimeMillis()
        browser.pagesUnloaded()
      }
    }
    page.evaluateJavascriptInWorld("summit-energy-saver", SummitCore.editedFormScript()) { answer ->
      handler.post { answered(answer == "true") }
    }
    handler.postDelayed({
      if (patience > 0) answered(false)
      else if (open && tab.page === page) {
        open = false
        tab.askedToUnload = false
      }
    }, if (patience > 0) patience else EnergySaver.NO_ANSWER_MS)
  }

  /**
   * Unloading by hand (#919): what would end with the tab's page, as unloadedText's words. The page is asked now whether
   * something was typed in it; what the automatic rules remember can be minutes old.
   */
  fun askLosses(tab: Tab, answer: (Set<String>) -> Unit) {
    val losses = mutableSetOf<String>()
    val page = tab.page
    if (page != null && EnergyNative.capturing(page.engineHandle)) losses += "capture"
    if (tab.playingAudio || browser.pictureInPicture.tab === tab) losses += "sound"
    if (page == null || tab.crashed) return answer(losses)
    var open = true
    fun answered(loss: String?) {
      if (!open) return
      open = false
      loss?.let { losses += it }
      answer(losses)
    }
    page.evaluateJavascriptInWorld("summit-energy-saver", SummitCore.editedFormScript()) { edited ->
      handler.post { answered(when (edited) { "true" -> "form"; "false" -> null; else -> "unknown" }) }
    }
    handler.postDelayed({ answered("unknown") }, HAND_ANSWER_MS)
  }

  companion object {
    private const val TAG = "Summit"
    private const val HAND_ANSWER_MS = 2000L
    private const val INTERVAL_MS = 60_000L
    private const val HALF_HOUR_MS = 30 * 60_000L
    private const val TWO_HOURS_MS = 2 * 3600_000L
  }
}
