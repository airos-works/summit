package works.airos.summit.browser

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.text.Html
import android.util.Log

/** Native side: android/app/src/main/cpp/OffTheRecordJni.cpp. */
object OffTheRecordNative {
  init { System.loadLibrary("summit") }

  @JvmStatic external fun addList(text: String): Int
  @JvmStatic external fun listedSite(url: String): String
}

/**
 * Off-the-record visits (#345, Request-OTR, as air/OS's): a normal tab's navigation to a site on Brave's list (help
 * lines for people who may need to hide the visit from someone with access to the device) first asks, before its
 * request is made, whether to visit it off the record. Off the record opens it in a private tab, which Summit records
 * nowhere (no history, session, closed tab, permissions or statistics) and whose cookies and data go when the last
 * private tab closes; Visit Normally goes on and does not ask again for the site until Summit's process ends. Private
 * and Tor tabs never ask. The response header `Request-OTR: 1` is not looked at: wpeview gives the app no say between
 * a response and its commit (issue filed). One per process, made by [get].
 */
class OffTheRecord private constructor(private val appContext: Context, private val browser: Browser) {
  companion object {
    private const val TAG = "Summit"
    private const val QUESTION_URL = "about:blank#off-the-record"

    @Volatile private var instance: OffTheRecord? = null

    fun get(browser: Browser, context: Context): OffTheRecord =
      instance ?: synchronized(this) { instance ?: OffTheRecord(context.applicationContext, browser).also { instance = it } }
  }

  private val handler = Handler(Looper.getMainLooper())
  /** The question's token: its links act only for the page Summit made. */
  private val token = java.util.UUID.randomUUID().toString().replace("-", "")
  /** Visit Normally's sites, until the process ends (not saved, as on air/OS). */
  private val declined = HashSet<String>()
  /** The address each tab's question is about. */
  private val pending = HashMap<Long, String>()
  @Volatile private var loaded = false

  init {
    // Off the main thread: the built-in list, then the profile's own (both Brave's format).
    Thread({
      val builtIn = runCatching { appContext.assets.open("request-otr/request-otr.json").use { it.readBytes().decodeToString() } }
        .getOrDefault("")
      var count = OffTheRecordNative.addList(builtIn)
      val own = appContext.filesDir.resolve("profile").resolve("request-otr.json")
      if (own.isFile) count += OffTheRecordNative.addList(runCatching { own.readText() }.getOrDefault(""))
      loaded = true
      Log.i(TAG, "off-the-record list: $count sites")
    }, "Request-OTR list").start()
  }

  /**
   * A normal tab's main-frame navigation to url (Privacy.pageNavigation): true when it was turned down for the question.
   */
  fun intercept(tab: Tab, page: org.wpewebkit.wpeview.WebPage, url: String): Boolean {
    if (tab.private || tab.tor || tab.extensionPage || !loaded) return false
    val site = OffTheRecordNative.listedSite(url).ifEmpty { return false }
    if (site in declined) return false
    pending[tab.id] = url
    Log.i(TAG, "tab ${tab.id}: asking whether to visit a listed site off the record")
    // After this navigation is turned down; under an about: address, so that neither history nor the address field
    // names the site before the answer.
    handler.post { page.loadAlternateHtml(question(site), QUESTION_URL, null) }
    return true
  }

  /**
   * An address Summit loads in a normal tab itself (typed, from another app, a new tab's: Privacy.appNavigation): the
   * question's address instead when url's site is listed (the question replaces it once the load started), else null.
   */
  fun interceptApp(tab: Tab, url: String): String? {
    if (tab.private || tab.tor || tab.extensionPage || !loaded) return null
    val site = OffTheRecordNative.listedSite(url).ifEmpty { return null }
    if (site in declined) return null
    pending[tab.id] = url
    Log.i(TAG, "tab ${tab.id}: asking whether to visit a listed site off the record")
    handler.post { tab.page?.loadAlternateHtml(question(site), QUESTION_URL, null) }
    return QUESTION_URL
  }

  /** The question's links: true when url is one of them. */
  fun pageAction(tab: Tab, url: String): Boolean {
    if (!url.startsWith("summit-otr:")) return false
    val target = pending.remove(tab.id) ?: return true
    when (url) {
      "summit-otr:normal?token=$token" -> {
        OffTheRecordNative.listedSite(target).takeIf { it.isNotEmpty() }?.let { declined += it }
        handler.post { tab.page?.loadUrl(target) }
      }
      "summit-otr:private?token=$token" -> handler.post {
        browser.newTab(target, private = true, after = tab)
        // The normal tab goes back to where it was, or closes when it was opened for this.
        if (tab.canGoBack) tab.page?.goBack() else browser.close(tab)
      }
      else -> pending[tab.id] = target
    }
    return true
  }

  private fun question(site: String): String {
    val s = Html.escapeHtml(site)
    return """<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Visit Off the Record?</title>
<style>
:root{color-scheme:light dark}
body{font:16px/1.5 system-ui,sans-serif;margin:0;padding:12vh 24px;max-width:36em;margin:auto}
h1{font-size:22px;font-weight:600;margin:0 0 12px}
p{color:#666;overflow-wrap:anywhere}
@media (prefers-color-scheme:dark){p{color:#aaa}}
a{display:inline-block;font:inherit;padding:10px 20px;border-radius:20px;margin:12px 8px 0 0;text-decoration:none}
a.otr{background:#6b3fa0;color:#fff}
a.normal{border:1px solid #888;color:inherit}
</style></head><body><h1>Visit $s off the record?</h1>
<p>$s may be visited by people who need to keep the visit from someone with access to this device. Off the record, it
opens in a private tab: Summit keeps no history, session or other record of it, and its cookies and data go when you
close your private tabs.</p>
<p>Off the record is not invisible: your network, and the site, can still see the visit.</p>
<a class="otr" href="summit-otr:private?token=$token">Visit Off the Record</a>
<a class="normal" href="summit-otr:normal?token=$token">Visit Normally</a></body></html>"""
  }
}

/**
 * Private tabs' lock (#479) after Summit was in the background a while (#345's idle lock, as Brave's and Firefox's for
 * Android lock on leaving): Settings › Lock private tabs › after N minutes. 0 locks them as soon as Summit is left.
 */
object PrivateTabLock {
  const val DELAY_MINUTES = "lockPrivateTabsAfterMinutes"
  val CHOICES = listOf(0L, 1L, 5L, 15L, 30L)
  private var leftAt = 0L

  fun delayMinutes(context: Context): Long = AndroidSettings.long(context, DELAY_MINUTES)

  /** Summit was left with private tabs to lock: whether to lock them now. */
  fun left(context: Context): Boolean {
    leftAt = SystemClock.elapsedRealtime()
    return delayMinutes(context) <= 0
  }

  /** Summit is in front again: whether the delay passed while it was away. */
  fun returned(context: Context): Boolean {
    val delay = delayMinutes(context)
    val due = leftAt != 0L && delay > 0 && SystemClock.elapsedRealtime() - leftAt >= delay * 60_000L
    leftAt = 0L
    return due
  }
}
