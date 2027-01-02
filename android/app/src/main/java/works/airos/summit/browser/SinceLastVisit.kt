package works.airos.summit.browser

import java.util.concurrent.Executors
import org.json.JSONObject
import org.wpewebkit.wpeview.WebPage

/** The page script, its messages and the remembered pages (SinceLastVisitJni.cpp). */
object SinceLastVisitNative {
  @JvmStatic external fun script(): String
  @JvmStatic external fun trackScript(): String
  @JvmStatic external fun handle(pageURL: String, body: String, unrecorded: Boolean, container: Int): String
  @JvmStatic external fun canTrack(pageURL: String, unrecorded: Boolean): Boolean
  @JvmStatic external fun isTracked(pageURL: String, container: Int): Boolean
  @JvmStatic external fun track(pageURL: String, result: String, unrecorded: Boolean, container: Int): Boolean
  @JvmStatic external fun untrack(pageURL: String, container: Int)
  @JvmStatic external fun pages(): String
  @JvmStatic external fun untrackKey(key: String)
  @JvmStatic external fun count(): Long
  @JvmStatic external fun forgetAll()
  @JvmStatic external fun prune(days: Int)
  @JvmStatic external fun forgetSiteData(sitesJson: String, since: Long, keptJson: String)
}

/**
 * Since Last Visit (docs/since-last-visit.md), as air/OS's: the menu's Track Changes keeps a page's text blocks as
 * they are; when the page is visited again, what is new or changed since then is marked, and a counter at the bottom
 * steps through it, with Keep Tracking and Stop Tracking. The page script runs in a world of Summit's own, in the top
 * frame of tabs that are recorded (never private, Tor or off-the-record ones), and reads only tracked pages; only
 * hashes of the page's text blocks are kept, on this device.
 */
object SinceLastVisit {
  const val WORLD = "summit-since-last-visit"
  const val HANDLER = "summitSinceLastVisit"
  // Files are read and written here, in order, never on the main thread.
  private val worker = Executors.newSingleThreadExecutor { Thread(it, "SinceLastVisit").apply { isDaemon = true } }
  private val script by lazy { SinceLastVisitNative.script() }
  private val trackScript by lazy { SinceLastVisitNative.trackScript() }

  fun unrecorded(tab: Tab) = tab.private || tab.tor || tab.visit != null

  /** The page the script runs in: the one on show, not one that was entered and is still on its way. */
  private fun address(tab: Tab) = if (tab.hasPage) tab.committedUrl else tab.url

  fun attach(tab: Tab, page: WebPage) {
    // Installed while the feature is off too: the script asks first and does nothing more then.
    if (unrecorded(tab) || tab.extensionPage) return
    page.addWorldScript(WORLD, HANDLER, script) { body, reply ->
      val url = address(tab)
      val unrecorded = unrecorded(tab)
      worker.execute {
        // A container's tabs remember pages apart from the others (their cookies are apart too).
        val outcome = try { JSONObject(SinceLastVisitNative.handle(url, body, unrecorded, tab.container?.id ?: 0)) }
          catch (e: org.json.JSONException) { JSONObject() }
        reply.reply(outcome.optString("reply", "{}"))
      }
    }
  }

  /** Whether the menu offers Track Changes (or Stop Tracking Changes) for the tab's page. */
  fun canTrack(tab: Tab) = !tab.extensionPage && tab.page != null && SinceLastVisitNative.canTrack(address(tab), unrecorded(tab))
  fun isTracked(tab: Tab) = SinceLastVisitNative.isTracked(address(tab), tab.container?.id ?: 0)

  /**
   * Track Changes: the page's blocks as they are now, read in the script's own world (the page's scripts see nothing
   * of it), become what later visits compare with. [done] (on the main thread) gets what to tell the person.
   */
  fun track(tab: Tab, done: (String) -> Unit) {
    val page = tab.page ?: return
    val url = address(tab)
    val unrecorded = unrecorded(tab)
    val container = tab.container?.id ?: 0
    val main = android.os.Handler(android.os.Looper.getMainLooper())
    page.evaluateJavascriptInWorld(WORLD, trackScript) { result ->
      if (result.isEmpty() || result == "null" || address(tab) != url) {
        main.post { done("Summit couldn’t read this page to track its changes") }
        return@evaluateJavascriptInWorld
      }
      worker.execute {
        val tracked = SinceLastVisitNative.track(url, result, unrecorded, container)
        main.post { done(if (tracked) "Tracking changes: your next visit shows what changed" else "Summit couldn’t track this page’s changes") }
      }
    }
  }

  fun untrack(tab: Tab, done: (String) -> Unit) {
    val url = address(tab)
    val container = tab.container?.id ?: 0
    worker.execute {
      SinceLastVisitNative.untrack(url, container)
      android.os.Handler(android.os.Looper.getMainLooper()).post { done("Stopped tracking changes on this page") }
    }
  }

  /** A tracked page: its store key, address and container (0: none). */
  data class TrackedPage(val key: String, val address: String, val container: Int)

  /** The tracked pages, the last visited first, read on the worker; then [done] on the main thread. */
  fun pages(done: (List<TrackedPage>) -> Unit) = worker.execute {
    val list = try { org.json.JSONArray(SinceLastVisitNative.pages()) } catch (e: org.json.JSONException) { org.json.JSONArray() }
    val pages = List(list.length()) { index ->
      val page = list.optJSONObject(index) ?: JSONObject()
      TrackedPage(page.optString("key"), page.optString("address"), page.optInt("container"))
    }
    android.os.Handler(android.os.Looper.getMainLooper()).post { done(pages) }
  }

  fun untrackKey(key: String, done: () -> Unit) = worker.execute {
    SinceLastVisitNative.untrackKey(key)
    android.os.Handler(android.os.Looper.getMainLooper()).post { done() }
  }

  /** The number of pages tracked, on the worker; then [done] on that thread. */
  fun count(done: (Long) -> Unit) = worker.execute { done(SinceLastVisitNative.count()) }
  fun forgetAll(done: () -> Unit = {}) = worker.execute { SinceLastVisitNative.forgetAll(); done() }
  fun prune(days: Int, done: () -> Unit = {}) = worker.execute { SinceLastVisitNative.prune(days); done() }

  /**
   * The remembered pages are site data as the cookies are (a page's scripts can see what is marked on it): clearing
   * the sites' cookies forgets them. The [sites] given (registrable domains), else those visited since [since]
   * (seconds; 0 for all), but not the [kept] sites'. [wait]: before returning (quitting). [then]: on the main thread, once they
   * are gone.
   */
  fun forgetSiteData(sites: Collection<String> = emptyList(), since: Long = 0, kept: Collection<String> = emptyList(),
    wait: Boolean = false, then: (() -> Unit)? = null) {
    val sitesJson = org.json.JSONArray(sites.toList()).toString()
    val keptJson = org.json.JSONArray(kept.toList()).toString()
    val task = worker.submit {
      SinceLastVisitNative.forgetSiteData(sitesJson, since, keptJson)
      if (then != null) android.os.Handler(android.os.Looper.getMainLooper()).post(then)
    }
    if (wait) runCatching { task.get(5, java.util.concurrent.TimeUnit.SECONDS) }
  }
}
