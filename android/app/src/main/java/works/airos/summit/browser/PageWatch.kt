package works.airos.summit.browser

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.job.JobInfo
import android.app.job.JobParameters
import android.app.job.JobScheduler
import android.app.job.JobService
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.net.ConnectivityManager
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.util.concurrent.Executors
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WPEResourceError
import org.wpewebkit.wpeview.WPEResourceRequest
import org.wpewebkit.wpeview.WPEResourceResponse
import org.wpewebkit.wpeview.WebPage
import org.wpewebkit.wpeview.WebPageClient
import org.wpewebkit.wpeview.WebSettings
import works.airos.summit.BuildConfig
import works.airos.summit.ui.MainActivity

/** PageWatchJni.cpp: core/PageWatch.h. */
internal object PageWatchNative {
  @JvmStatic external fun canWatch(url: String, unrecorded: Boolean): Boolean
  @JvmStatic external fun script(condition: String): String
  @JvmStatic external fun start(url: String, container: Int, space: String, hours: Int, condition: String, value: String, unrecorded: Boolean, now: Long): String
  @JvmStatic external fun stop(key: String)
  @JvmStatic external fun find(url: String, container: Int): String
  @JvmStatic external fun list(): String
  @JvmStatic external fun space(key: String): String
  @JvmStatic external fun nextDue(): Long
  @JvmStatic external fun take(now: Long, metered: Boolean, saving: Boolean): String
  @JvmStatic external fun interrupted(key: String)
  @JvmStatic external fun finish(key: String, loaded: Boolean, status: Int, value: String, now: Long): String
}

/**
 * Notify me when this page changes (#1376, docs/since-last-visit.md): the watched pages that are due are loaded out of
 * sight, one after the other, when Summit opens and by a job of Android's (PageWatchJob), which is there only while a
 * page is watched. Android decides when the job runs, so the chosen time is the earliest.
 */
class PageWatch(private val browser: Browser, private val context: Context) {
  /** A watch in the list of Settings. */
  data class Row(val key: String, val address: String, val container: Int, val space: String, val hours: Int, val kind: Int,
    val words: String, val amount: Double, val often: String, val condition: String, val checked: Long, val result: String)
  /** The page whose watch is being chosen (PageWatchDialog), and the one it has. */
  class Edit(val tab: Tab, val url: String, val watch: Row?)
  /** One page out of sight; [tab] is in no list. */
  private class Check(val key: String, val script: String, val tab: Tab, val page: WebPage) {
    var status = 0
    var failed = false
  }

  internal var editing by mutableStateOf<Edit?>(null)
  private val handler = Handler(Looper.getMainLooper())
  // Files are read and written here, in order.
  private val worker = Executors.newSingleThreadExecutor { Thread(it, "PageWatch").apply { isDaemon = true } }
  private val notices = context.getSystemService(NotificationManager::class.java)
  private val jobs = context.getSystemService(JobScheduler::class.java)
  private val network = context.getSystemService(ConnectivityManager::class.java)
  private val power = context.getSystemService(PowerManager::class.java)
  private val waiting = mutableListOf<() -> Unit>()
  private var running = false
  private var stopped = false
  private var check: Check? = null
  private val settled = Runnable { read() }
  private val timeout = Runnable { check?.let { finish(it, false, "") } }

  private fun now() = System.currentTimeMillis() / 1000

  // ---------------------------------------------------------------- choosing

  /** The address of the page on show, not of one on its way. */
  private fun address(tab: Tab) = if (tab.hasPage) tab.committedUrl else tab.url
  fun canWatch(tab: Tab) = !tab.extensionPage && tab.app == null && tab.page != null && !browser.hides(tab) &&
    PageWatchNative.canWatch(address(tab), SinceLastVisit.unrecorded(tab))

  fun edit(tab: Tab) {
    if (!canWatch(tab)) return browser.showBarMessage(Browser.BarMessage("This page can’t be watched"))
    val url = address(tab)
    val container = tab.container?.id ?: 0
    worker.execute {
      val found = JSONObject(PageWatchNative.find(url, container)).takeIf { it.has("key") }?.let(::row)
      handler.post { if (tab in browser.tabs) editing = Edit(tab, url, found) }
    }
  }

  /** [kind]: any change, a text that appears or disappears, a price below [amount], as typed. [done] gets what is wrong, or "". */
  fun start(edit: Edit, hours: Int, kind: Int, words: String, amount: String, done: (String) -> Unit) {
    val condition = JSONObject().put("kind", kind).put("words", words).put("amount", amount).toString()
    val script = PageWatchNative.script(condition)
    if (script.isEmpty()) return done("Type an amount, such as 49.90")
    val tab = edit.tab
    val page = tab.page
    if (page == null || address(tab) != edit.url) return done("The page is no longer there")
    val container = tab.container?.id ?: 0
    val space = browser.spaces.spaceOf(tab)
    val unrecorded = SinceLastVisit.unrecorded(tab)
    page.evaluateJavascriptInWorld(SinceLastVisit.WORLD, script) { value ->
      worker.execute {
        val started = PageWatchNative.start(edit.url, container, space, hours, condition, value, unrecorded, now())
        handler.post {
          done(when (started) {
            "yes", "already" -> ""
            "noPrice" -> "Summit finds no price on this page"
            else -> "Summit can’t watch this page"
          })
          if (started == "yes" || started == "already") {
            schedule()
            val told = if (started == "already") "You hear when it is so again: it is so now" else "You hear when this page changes"
            browser.requestSystemPermission("notifications") { browser.showBarMessage(Browser.BarMessage(if (mayTell()) told else NO_NOTICES)) }
          }
        }
      }
    }
  }

  fun stop(key: String, done: () -> Unit = {}) = worker.execute {
    PageWatchNative.stop(key)
    handler.post {
      notices.cancel(key, ID)
      schedule()
      done()
    }
  }

  private fun row(item: JSONObject) = Row(item.getString("key"), item.getString("address"), item.getInt("container"), item.getString("space"),
    item.getInt("hours"), item.getInt("kind"), item.getString("words"), item.getDouble("amount"), item.getString("often"), item.getString("when"),
    item.getLong("checked"), item.getString("result"))

  /** The watches, and how many are of locked spaces and not shown. */
  fun list(done: (List<Row>, Int) -> Unit) = worker.execute {
    val found = JSONObject(PageWatchNative.list())
    val rows = found.getJSONArray("watches")
    val list = List(rows.length()) { row(rows.getJSONObject(it)) }
    handler.post { done(list, found.getInt("hidden")) }
  }

  /** Without it nobody would hear of a change, and no page is loaded. */
  fun mayTell() = notices.areNotificationsEnabled() &&
    notices.getNotificationChannel(CHANNEL)?.importance != NotificationManager.IMPORTANCE_NONE

  // ---------------------------------------------------------------- checking

  /** Asks Android for the next run, or for none when no page is watched. [later]: what is due already, in an hour. */
  private fun schedule(later: Boolean = false) {
    // A run plans the next one at its end; planning it now would stop a job that is running.
    if (!running) worker.execute { plan(later) }
  }

  private fun plan(later: Boolean) {
    val next = PageWatchNative.nextDue()
    // Without notifications nothing is loaded: coming back to Summit plans it again.
    if (next == 0L || !mayTell()) return jobs.cancel(JOB)
    val wait = (next - now()).let { if (it > 0) it else if (later) 3600 else 0 } * 1000
    val job = JobInfo.Builder(JOB, ComponentName(context, PageWatchJob::class.java))
      .setRequiredNetworkType(JobInfo.NETWORK_TYPE_UNMETERED).setMinimumLatency(wait).setPersisted(true).build()
    if (jobs.schedule(job) != JobScheduler.RESULT_SUCCESS) Log.w(TAG, "the next check could not be planned")
  }

  /** Checks the pages that are due, if nothing speaks against it; also while another starter's run goes on. */
  fun run(done: () -> Unit = {}) {
    waiting += done
    if (running) return
    running = true
    stopped = false
    next()
  }

  private fun next() {
    if (stopped || !mayTell()) return end()
    val active = network.activeNetwork ?: return end()
    val metered = network.isActiveNetworkMetered || network.getNetworkCapabilities(active) == null
    val saving = EnergyNative.update(power.isPowerSaveMode)
    worker.execute {
      val taken = JSONObject(PageWatchNative.take(now(), metered, saving))
      handler.post {
        when {
          !taken.has("key") -> end()
          stopped -> {
            val key = taken.getString("key")
            worker.execute { PageWatchNative.interrupted(key) }
            end()
          }
          else -> load(taken)
        }
      }
    }
  }

  private fun end() {
    running = false
    // The job is over before the next one is planned, which has its number.
    val told = waiting.toList()
    waiting.clear()
    told.forEach { it() }
    // What is due and wasn't checked had something against it: not again at once.
    schedule(later = true)
    handler.postDelayed(leave, LEAVES_MS)
  }

  /** Summit has been on screen since this process began. */
  var opened = false
  // A process that Android started for the job alone ends with its page's: nobody needs them in memory until the next
  // one. Cached says that no service of Summit's works in it either.
  private val leave = Runnable {
    val state = android.app.ActivityManager.RunningAppProcessInfo().also(android.app.ActivityManager::getMyMemoryState)
    if (!opened && !running && state.importance >= android.app.ActivityManager.RunningAppProcessInfo.IMPORTANCE_CACHED) {
      Log.i(TAG, "the run is over")
      android.os.Process.killProcess(android.os.Process.myPid())
    }
  }

  private fun load(taken: JSONObject) {
    val address = taken.getString("address")
    val (tab, page) = browser.pageOutOfSight(address, Container.find(taken.getInt("container")))
    val now = Check(taken.getString("key"), taken.getString("script"), tab, page)
    check = now
    if (BuildConfig.DEBUG) Log.i(TAG, "checks a page")
    page.setClient(object : WebPageClient() {
      override fun onRequestOffTheRecord(page: WebPage, uri: String): Boolean {
        handler.post { finish(now, false, "") }
        return true
      }

      override fun shouldCancelNavigation(page: WebPage, uri: String, method: String, mainFrame: Boolean): Boolean {
        if (mainFrame) page.settings.setNavigationUserAgent(works.airos.summit.core.SummitCore.siteUserAgent(uri))
        // A page to warn of: this one shows no warning.
        return browser.safeBrowsing.stopNavigation(tab, page, uri, method, mainFrame).also { if (it && mainFrame) handler.post { finish(now, false, "") } }
      }

      // A form that is sent again to show the page: not without the person.
      override fun onFormResend(page: WebPage, uri: String, mainFrame: Boolean, resend: WebPage.FormResend): Boolean {
        resend.answer(false)
        return true
      }

      override fun shouldOverrideUrlLoading(page: WebPage, request: WPEResourceRequest) =
        request.isForMainFrame && request.url.scheme != "https" && request.url.scheme != "http"

      override fun onPageStarted(page: WebPage, url: String) {
        handler.removeCallbacks(settled)
        now.status = 0
        now.failed = false
      }

      override fun onPageFinished(page: WebPage, url: String) {
        handler.removeCallbacks(settled)
        // What scripts add after the load belongs to the page.
        handler.postDelayed(settled, SETTLES_MS)
      }

      override fun onReceivedHttpError(page: WebPage, request: WPEResourceRequest, response: WPEResourceResponse) {
        if (request.isForMainFrame) now.status = response.statusCode
      }

      override fun onReceivedError(page: WebPage, request: WPEResourceRequest, error: WPEResourceError) {
        if (request.isForMainFrame) now.failed = true
      }

      override fun onWebProcessTerminated(page: WebPage, reason: Int) {
        handler.post { finish(now, false, "") }
      }
    })
    handler.postDelayed(timeout, TIMEOUT_MS)
    page.loadUrl(address)
  }

  private fun read() {
    val now = check ?: return
    if (now.failed || now.status >= 400) return finish(now, false, "")
    now.page.evaluateJavascriptInWorld(SinceLastVisit.WORLD, now.script) { value -> handler.post { finish(now, true, value) } }
  }

  private fun drop(now: Check) {
    check = null
    handler.removeCallbacks(settled)
    handler.removeCallbacks(timeout)
    now.tab.page = null
    now.page.destroy()
  }

  private fun finish(now: Check, loaded: Boolean, value: String) {
    if (check !== now) return
    val status = now.status
    drop(now)
    // The network went, or the page would have been asked for over one that costs: neither a change nor a failure.
    val gone = !loaded && (network.activeNetwork == null || network.isActiveNetworkMetered)
    worker.execute {
      val notice = if (gone) JSONObject().also { PageWatchNative.interrupted(now.key) }
        else JSONObject(PageWatchNative.finish(now.key, loaded, status, value, now()))
      handler.post {
        if (notice.has("title")) tell(now.key, notice)
        if (gone) end() else next()
      }
    }
  }

  /** Android ends the job, or Summit quits. */
  fun interrupt() {
    stopped = true
    val now = check ?: return
    drop(now)
    if (BuildConfig.DEBUG) Log.i(TAG, "interrupted")
    worker.execute {
      PageWatchNative.interrupted(now.key)
      handler.post { if (running) end() }
    }
  }

  // ---------------------------------------------------------------- telling

  init {
    notices.createNotificationChannel(NotificationChannel(CHANNEL, "Watched pages", NotificationManager.IMPORTANCE_DEFAULT))
  }

  private fun tell(key: String, notice: JSONObject) {
    val locked = notice.getBoolean("locked")
    val open = PendingIntent.getActivity(context, key.hashCode(), Intent(context, MainActivity::class.java).setAction(SHOW)
      .putExtra(KEY, key).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
    val built = Notification.Builder(context, CHANNEL).setSmallIcon(works.airos.summit.R.drawable.ic_glyph_bell)
      .setContentTitle(notice.getString("title")).setContentText(notice.getString("body"))
      .setContentIntent(open).setAutoCancel(true)
      .setVisibility(if (locked) Notification.VISIBILITY_SECRET else Notification.VISIBILITY_PRIVATE)
      .addExtras(android.os.Bundle().apply { putBoolean(LOCKED, locked) }).build()
    runCatching { notices.notify(key, ID, built) }
  }

  /** What was told of a page whose space is locked now names the page no more. */
  fun spacesLocked() {
    val told = notices.activeNotifications.filter { it.id == ID && it.notification.channelId == CHANNEL && !it.notification.extras.getBoolean(LOCKED) }
    if (told.isEmpty()) return
    list { rows, _ ->
      val shown = rows.map { it.key }.toSet()
      for (one in told) if (one.tag !in shown) tell(one.tag, JSONObject().put("title", "A page that you watch has changed")
        .put("body", "Unlock its space to see which.").put("locked", true))
    }
  }

  /** A notification was pressed: the page with its changes marked; of a locked space after the unlocking. */
  fun open(key: String) {
    worker.execute {
      val space = PageWatchNative.space(key)
      handler.post {
        val locked = browser.spaces.list.firstOrNull { it.id == space && it.shut }
        if (locked != null) {
          browser.spaces.switchTo(locked.id)
          browser.showPageRequests++
          browser.spaceLocks.unlock(locked) { show(key) }
        } else show(key)
      }
    }
  }

  private fun show(key: String) = list { rows, _ ->
    val row = rows.firstOrNull { it.key == key } ?: return@list
    browser.showPageRequests++
    val open = browser.tabs.firstOrNull { it.recorded && it.app == null && !browser.hides(it) && (it.container?.id ?: 0) == row.container &&
      it.committedUrl.substringBefore('#') == row.address.substringBefore('#') }
    if (open != null) {
      browser.select(open)
      // It shows what it was: the changes are marked when it is loaded.
      browser.reload(open)
    } else browser.newTab(row.address, container = Container.find(row.container)).also { tab ->
      if (browser.spaces.list.any { it.id == row.space }) {
        tab.space = row.space
        browser.select(tab)
      }
    }
  }

  companion object {
    private const val TAG = "PageWatch"
    private const val CHANNEL = "page-watch"
    private const val ID = 1376
    private const val JOB = 1376
    private const val SETTLES_MS = 4000L
    private const val TIMEOUT_MS = 60_000L
    private const val LEAVES_MS = 10_000L
    private const val LOCKED = "summit.locked"
    const val SHOW = "works.airos.summit.SHOW_WATCHED_PAGE"
    const val KEY = "key"
    const val NO_NOTICES = "Notifications of Summit are off in Android’s settings, so no page is checked"
  }
}

/** Android's run while Summit is closed, or open. */
class PageWatchJob : JobService() {
  override fun onStartJob(job: JobParameters): Boolean {
    val browser = Browser.get(this)
    browser.pageWatch.run { jobFinished(job, false) }
    return true
  }

  // The engine notices by itself; without this Android logs a complaint.
  override fun onNetworkChanged(params: JobParameters) {}

  // The run ends with the page half loaded, and plans the next one itself.
  override fun onStopJob(job: JobParameters): Boolean {
    Browser.instanceOrNull()?.pageWatch?.interrupt()
    return false
  }
}
