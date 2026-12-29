package works.airos.summit.browser

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.text.Html
import android.util.Log
import org.wpewebkit.wpeview.WebPage

/** Native side: android/app/src/main/cpp/OffTheRecordJni.cpp. */
object OffTheRecordNative {
  init { System.loadLibrary("summit") }

  @JvmStatic external fun addList(text: String): Int
  @JvmStatic external fun listedSite(url: String): String
  @JvmStatic external fun visitSite(url: String): String
}

/**
 * Request-OTR (#345, #546). Listed sites ask before the request. A main-frame HTTPS response can
 * also ask before commit. A prompt and its choice live only in memory. Visit Normally applies
 * to this host for the life of the app. Each off-the-record visit gets a fresh network session.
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
  private class Question(val target: String, val site: String)

  private val declined = HashSet<String>()
  private val pending = HashMap<Long, Question>()
  @Volatile private var loaded = false

  init {
    Thread({ loadList() }, "Request-OTR list").start()
  }

  // A navigation at startup must not outrun the list read.
  @Synchronized private fun loadList() {
    if (loaded) return
    val builtIn = runCatching { appContext.assets.open("request-otr/request-otr.json").use { it.readBytes().decodeToString() } }
      .getOrDefault("")
    var count = OffTheRecordNative.addList(builtIn)
    val own = Profiles.directory(appContext).resolve("request-otr.json")
    if (own.isFile) count += OffTheRecordNative.addList(runCatching { own.readText() }.getOrDefault(""))
    loaded = true
    Log.i(TAG, "off-the-record list: $count sites")
  }

  private fun host(url: String) = android.net.Uri.parse(url).host.orEmpty().lowercase()

  private fun ask(tab: Tab, page: WebPage?, url: String, header: Boolean): Boolean {
    if (tab.private || tab.extensionPage || (page != null && page !== tab.page)) return false
    if (!loaded) loadList()
    val site = if (header) OffTheRecordNative.visitSite(url) else OffTheRecordNative.listedSite(url)
    if (site.isEmpty() || host(url) in declined) return false
    val request = Question(url, site)
    pending[tab.id] = request
    tab.url = QUESTION_URL
    tab.title = ""
    // Let WebKit cancel the load before replacing the page. Another navigation
    // or a closed tab can already have superseded this question by then.
    handler.post {
      if (pending[tab.id] === request && (page == null || page === tab.page))
        tab.page?.let { show(tab, it, request) }
    }
    return true
  }

  fun intercept(tab: Tab, page: WebPage, url: String) = ask(tab, page, url, header = false)

  fun interceptResponse(tab: Tab, page: WebPage, url: String) = ask(tab, page, url, header = true)

  fun interceptApp(tab: Tab, url: String) =
    if (ask(tab, tab.page, url, header = false)) QUESTION_URL else null

  fun asking(tab: Tab) = pending.containsKey(tab.id)

  /** The address to show for the tab: the site's while its question stands there, which Summit writes nowhere. */
  fun shownAddress(tab: Tab) = pending[tab.id]?.target?.takeIf { tab.url == QUESTION_URL } ?: tab.url

  fun navigationStarted(tab: Tab, url: String) {
    if (url != QUESTION_URL) pending.remove(tab.id)
  }

  fun closed(tab: Tab) { pending.remove(tab.id) }

  fun restoreQuestion(tab: Tab, page: WebPage): Boolean {
    val request = pending[tab.id] ?: return false
    show(tab, page, request)
    return true
  }

  private fun show(tab: Tab, page: WebPage, request: Question) = OwnPages.show(tab, page, QUESTION_URL) { question(request, it) }

  /** A button of the question (OwnPages). */
  internal fun pageAction(tab: Tab, page: WebPage, button: String) {
    val request = pending[tab.id] ?: return
    val normal = button == "summit-otr:normal"
    handler.post {
      if (tab.page !== page || tab.url != QUESTION_URL || pending[tab.id] !== request) return@post
      if (normal) {
        pending.remove(tab.id)
        declined += host(request.target)
        browser.navigateResolved(tab, request.target)
      } else browser.visitOffTheRecord(tab, request.target)
    }
  }

  private fun question(request: Question, token: String): String {
    val s = Html.escapeHtml(request.site)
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
<p>Summit will open $s in a separate session and leave this visit out of history. When the last tab for this visit
closes or leaves $s, Summit discards its cookies and site data.</p>
<p>Your network and the site can still see the visit.</p>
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
    // Closing Android's Picture in Picture window leaves Summit a second time.
    if (leftAt == 0L) leftAt = SystemClock.elapsedRealtime()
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
