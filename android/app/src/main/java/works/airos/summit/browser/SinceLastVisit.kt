package works.airos.summit.browser

import java.util.concurrent.Executors
import org.json.JSONObject
import org.wpewebkit.wpeview.WebPage
import works.airos.summit.core.SummitCore

/** The page script, its messages and the remembered pages (SinceLastVisitJni.cpp). */
object SinceLastVisitNative {
  @JvmStatic external fun script(): String
  @JvmStatic external fun handle(pageURL: String, body: String, unrecorded: Boolean, container: Int): String
  @JvmStatic external fun count(): Long
  @JvmStatic external fun forgetAll()
  @JvmStatic external fun prune(days: Int)
  @JvmStatic external fun forgetSiteData(sitesJson: String, since: Long, keptJson: String)
}

/**
 * Since Last Visit (docs/since-last-visit.md), as air/OS's: when a page is visited again, what is new or changed
 * since the last visit is marked, and a counter at the bottom steps through it. The page script runs in a world of
 * Summit's own, in the top frame of tabs that are recorded (never private, Tor or off-the-record ones); only hashes
 * of the page's text blocks are kept, on this device.
 */
object SinceLastVisit {
  const val WORLD = "summit-since-last-visit"
  const val HANDLER = "summitSinceLastVisit"
  // Files are read and written here, in order, never on the main thread.
  private val worker = Executors.newSingleThreadExecutor { Thread(it, "SinceLastVisit").apply { isDaemon = true } }
  private val script by lazy { SinceLastVisitNative.script() }

  fun unrecorded(tab: Tab) = tab.private || tab.tor || tab.visit != null

  fun attach(tab: Tab, page: WebPage) {
    // Installed while the feature is off too: the script asks first and does nothing more then.
    if (unrecorded(tab) || tab.extensionPage) return
    page.addWorldScript(WORLD, HANDLER, script) { body, reply ->
      val url = tab.url
      val unrecorded = unrecorded(tab)
      worker.execute {
        // A container's tabs remember pages apart from the others (their cookies are apart too).
        val outcome = try { JSONObject(SinceLastVisitNative.handle(url, body, unrecorded, tab.container?.id ?: 0)) }
          catch (e: org.json.JSONException) { JSONObject() }
        reply.reply(outcome.optString("reply", "{}"))
        // Turn Off for <site>, from the counter's menu.
        if (outcome.optBoolean("turnedOff")) SummitCore.save()
      }
    }
  }

  /** The number of pages remembered, on the worker; then [done] on that thread. */
  fun count(done: (Long) -> Unit) = worker.execute { done(SinceLastVisitNative.count()) }
  fun forgetAll(done: () -> Unit = {}) = worker.execute { SinceLastVisitNative.forgetAll(); done() }
  fun prune(days: Int) = worker.execute { SinceLastVisitNative.prune(days) }

  /**
   * The remembered pages are site data as the cookies are (a page's scripts can see what is marked on it): clearing
   * the sites' cookies forgets them. The [sites] given (registrable domains), else those visited since [since]
   * (seconds; 0 for all), but not the [kept] sites'. [wait]: before returning (quitting).
   */
  fun forgetSiteData(sites: Collection<String> = emptyList(), since: Long = 0, kept: Collection<String> = emptyList(),
    wait: Boolean = false) {
    val sitesJson = org.json.JSONArray(sites.toList()).toString()
    val keptJson = org.json.JSONArray(kept.toList()).toString()
    val task = worker.submit { SinceLastVisitNative.forgetSiteData(sitesJson, since, keptJson) }
    if (wait) runCatching { task.get(5, java.util.concurrent.TimeUnit.SECONDS) }
  }
}
