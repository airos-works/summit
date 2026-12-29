package works.airos.summit.browser

import android.app.ApplicationExitInfo
import android.content.Context
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WebContext
import works.airos.summit.core.SummitCore
import java.util.Locale

/** libsummit's ContentBlockerJni.cpp: the shared ContentBlockerService (src/core) on the WPE engine. */
object ContentBlockerNative {
  @JvmStatic external fun start(assets: android.content.res.AssetManager, directory: String, level: String, languages: String,
    memory: Long, mayHaveFailed: Boolean): Boolean
  @JvmStatic external fun setLevel(level: String)
  @JvmStatic external fun applyWebFonts()
  @JvmStatic external fun setSessionSitePolicy(session: Long, policy: String, site: String, value: Int)
  @JvmStatic external fun setPrivateSessions(open: Boolean)
  @JvmStatic external fun status(): String
  @JvmStatic external fun lists(): String
  @JvmStatic external fun setListEnabled(name: String, enabled: Boolean)
  @JvmStatic external fun addList(url: String): String
  @JvmStatic external fun addListFile(path: String): String
  @JvmStatic external fun removeList(name: String)
  @JvmStatic external fun switchOn(name: String): Boolean
  @JvmStatic external fun setSwitch(name: String, on: Boolean)
  @JvmStatic external fun myFilters(): String
  @JvmStatic external fun setMyFilters(text: String)
  @JvmStatic external fun addMyFilter(rule: String): Boolean
  @JvmStatic external fun problems(text: String): String
  @JvmStatic external fun updateNow()
  @JvmStatic external fun whyBlocked(url: String, identifier: String): String
  @JvmStatic external fun regionalOffer(): String
  @JvmStatic external fun answerRegionalOffer(accept: Boolean)
  @JvmStatic external fun pageStarted(page: Long, url: String)
  @JvmStatic external fun pageProtections(page: Long): String
  @JvmStatic external fun embedsScript(): String
  @JvmStatic external fun embedsStopped(site: String, privateTab: Boolean): Boolean
  @JvmStatic external fun allowEmbeds(site: String, always: Boolean, frames: Array<String>): Boolean
  @JvmStatic external fun forgetEmbeds(site: String)
  @JvmStatic external fun pageBlocked(url: String, kind: Int): String?
  @JvmStatic external fun setPageAllowed(url: String, kind: Int, allowed: Boolean)
  @JvmStatic external fun frameStopped(page: Long, url: String, list: String): Int

  /** The lists stopped another request of a page (stopped: its count now), on the main thread. */
  @JvmStatic fun onEvent(page: Long, stopped: Int) {
    ContentBlocker.instance?.onEvent(page, stopped)
  }
}

/**
 * Summit's built-in ad and tracker blocker (#318, #346), as on air/OS: the
 * same filter lists (EasyList, EasyPrivacy, uBlock Origin's, Brave's CNAME
 * list, the cookie notice list; built into the APK, updated in the
 * background), converted by the shared core into WebKit content rule lists
 * that the engine compiles once and every web process maps. The level
 * (Off/Standard/Aggressive) and each site's shields come from the shared
 * profile; the engine applies them per navigation.
 *
 * Per page, what was stopped is counted for the shield in the page menu.
 */
class ContentBlocker(private val context: Context, private val browser: Browser) {
  companion object {
    private const val TAG = "Summit"
    @Volatile var instance: ContentBlocker? = null
      private set
  }

  private var started = false
  private var running = false
  // The engine contexts' sessions the choices go to, by handle: true for those that take only what raises protection
  // (#558, #463: private and Tor sessions; the engine also blocks there at least at Standard).
  private val sessions = mutableMapOf<Long, Boolean>()

  /**
   * A new engine context (before its first page): the blocker starts with the first one, applying the lists compiled
   * at an earlier start (they cover every context's pages); each gets the level and the sites' choices of its own.
   */
  fun contextCreated(context: WebContext, raiseOnly: Boolean) {
    start()
    val session = context.networkSessionHandle
    sessions[session] = raiseOnly
    if (running) giveSitePolicies(session, raiseOnly)
    if (raiseOnly) privateSessionsChanged()
  }

  /** A private or Tor context is about to be destroyed. */
  fun contextEnded(context: WebContext) {
    if (sessions.remove(context.networkSessionHandle) == true) privateSessionsChanged()
  }

  // Private and Tor sessions block at least at Standard (#463), also at Off (#559): the lists are in use while one
  // exists, and the normal session's "*" 0 leaves them off for its pages.
  private fun privateSessionsChanged() {
    if (running) ContentBlockerNative.setPrivateSessions(sessions.values.any { it })
  }

  private fun start() {
    if (started) return
    started = true
    instance = this
    val directory = Profiles.directory(context).resolve("ContentBlocker").apply { mkdirs() }
    val languages = android.os.LocaleList.getDefault().let { list ->
      (0 until list.size()).joinToString(",") { list[it].toLanguageTag().replace('-', '_') }
    }.ifEmpty { Locale.getDefault().toLanguageTag() }
    if (!ContentBlockerNative.start(context.assets, directory.absolutePath, level(), languages, browser.deviceMemory, mayHaveFailed())) {
      Log.w(TAG, "content blocker: not started")
      return
    }
    running = true
    ContentBlockerNative.applyWebFonts()
    privateSessionsChanged()
  }

  /**
   * Whether Summit may have ended because of what it did itself (#1000): preparing the filter lists can take more memory
   * than there is. False when Android says that the person or an update ended it.
   */
  private fun mayHaveFailed(): Boolean {
    val activities = context.getSystemService(android.app.ActivityManager::class.java)
    val last = runCatching { activities.getHistoricalProcessExitReasons(null, 0, 0) }.getOrNull()
      ?.firstOrNull { it.processName == context.packageName } ?: return true
    return when (last.reason) {
      ApplicationExitInfo.REASON_USER_REQUESTED, ApplicationExitInfo.REASON_USER_STOPPED, ApplicationExitInfo.REASON_EXIT_SELF,
      ApplicationExitInfo.REASON_PACKAGE_UPDATED, ApplicationExitInfo.REASON_PACKAGE_STATE_CHANGE,
      ApplicationExitInfo.REASON_PERMISSION_CHANGE -> false
      else -> true
    }
  }

  fun canPick() = running && level() != "off"

  fun level(): String = SummitCore.setting("contentBlocking").ifEmpty { "standard" }

  /** Settings › Trackers and ads › Web fonts (#639): "allow" or "third-party", from each page's next load. */
  fun setWebFonts(choice: String) {
    if (!SummitCore.setSetting("webFonts", choice)) return
    SummitCore.save()
    if (running) ContentBlockerNative.applyWebFonts()
  }

  /** Settings › Privacy › Block trackers and ads. */
  fun setLevel(level: String) {
    if (!SummitCore.setSetting("contentBlocking", level)) return
    SummitCore.save()
    ContentBlockerNative.setLevel(level)
    for (session in sessions.keys) ContentBlockerNative.setSessionSitePolicy(session, "content-blocker", "*", levelValue(level))
  }

  private fun levelValue(level: String) = when (level) { "off" -> 0; "aggressive" -> 2; else -> 1 }

  // What a private or Tor session takes of a site's choice (#463): only what raises protection (Aggressive); the rest
  // is forgotten there.
  private fun raised(policy: String, value: Int) = if (policy == "content-blocker" && value == 2) 2 else -1

  // Sites removed on another device must also lose their overrides in
  // existing sessions. The private-session rules in giveSitePolicies apply.
  private val given = mutableSetOf<Pair<String, String>>()
  fun refreshPolicies() {
    if (!running) return
    ContentBlockerNative.setLevel(level())
    ContentBlockerNative.applyWebFonts()
    for (session in sessions.keys) for ((policy, site) in given)
      ContentBlockerNative.setSessionSitePolicy(session, policy, site, -1)
    given.clear()
    for ((session, raiseOnly) in sessions) giveSitePolicies(session, raiseOnly)
  }

  /** The default level and every site's choices for a session, as air/OS's GiveCrossSiteSettings gives them. */
  private fun giveSitePolicies(session: Long, raiseOnly: Boolean) {
    ContentBlockerNative.setSessionSitePolicy(session, "content-blocker", "*", levelValue(level()))
    val all = JSONArray(SummitCore.shieldPolicies())
    for (i in 0 until all.length()) {
      val entry = all.getJSONArray(i)
      val policy = entry.getString(1)
      // Fingerprinting's are given by Fingerprinting (core SitePolicies covers the shields).
      if (policy == "fingerprinting" || policy == "hardened" || policy == "extensions") continue
      given += policy to entry.getString(0)
      val value = if (raiseOnly) raised(policy, entry.getInt(2)) else entry.getInt(2)
      if (value >= 0) ContentBlockerNative.setSessionSitePolicy(session, policy, entry.getString(0), value)
    }
  }

  /**
   * A change from the shield panel (core ApplyShieldChange: "shields" 0 down / -1 up, "content-blocker" 0 off,
   * 1 Standard, 2 Aggressive, -1 default, "cookie-notices" 0 shown / -1 hidden, "forget"), saved and given
   * to the engine; the page then loads again.
   */
  fun changeShield(url: String, permission: String, state: Int): Boolean {
    val answer = JSONObject(SummitCore.changeShield(url, permission, state))
    val site = answer.optString("site")
    if (site.isEmpty()) return false
    SummitCore.save()
    // Forget This Site forgets "Always for this site" of the embeds too (#469).
    // ... and "Visit This Site Anyway" (#636).
    if (permission == "forget") {
      ContentBlockerNative.forgetEmbeds(site)
      ContentBlockerNative.setPageAllowed(site, kind = 0, allowed = false)
    }
    if (running && (permission == "web-fonts" || permission == "forget")) ContentBlockerNative.applyWebFonts()
    val policies = answer.optJSONArray("policies") ?: JSONArray()
    for (i in 0 until policies.length()) {
      val entry = policies.getJSONArray(i)
      // Fingerprinting protection keeps its own choices per session (#350).
      if (entry.getString(0) == "fingerprinting") browser.fingerprinting.applyShieldPolicy(site, entry.getInt(1))
      // Hardened mode is given per session (#519).
      else if (entry.getString(0) == "hardened") browser.hardened.applyShieldPolicy(site, entry.getInt(1))
      // Compatibility mode (#628): no extension runs on the site.
      else if (entry.getString(0) == "extensions") browser.extensions.setOffForSite(site, entry.getInt(1) == 0)
      else for ((session, raiseOnly) in sessions) {
        val policy = entry.getString(0)
        if (entry.getInt(1) >= 0) given += policy to site else given -= policy to site
        ContentBlockerNative.setSessionSitePolicy(session, policy, site, if (raiseOnly) raised(policy, entry.getInt(1)) else entry.getInt(1))
      }
    }
    return true
  }

  fun shieldChoices(url: String): JSONObject = JSONObject(SummitCore.shieldChoices(url))

  // ----------------------------------------------------------------- per page

  /** A list that blocks a whole page (#636). */
  class PageBlock(val list: String, val text: String, val dangerous: Boolean)

  /**
   * The list that stops the page or frame at url before it is requested, as Linux's stopBlockedPage asks; null where
   * the blocker is off: the level, the site's blocker or its shields.
   */
  fun pageBlock(tab: Tab, url: String): PageBlock? {
    if (!running) return null
    val found = JSONObject(ContentBlockerNative.pageBlocked(url, tab.kind) ?: return null)
    val choices = shieldChoices(url)
    if (!tab.private && !tab.tor && (choices.optBoolean("off") || choices.optBoolean("blockerOff"))) return null
    return PageBlock(found.getString("list"), found.getString("text"), found.optBoolean("dangerous"))
  }

  fun allowPage(tab: Tab, url: String) = ContentBlockerNative.setPageAllowed(url, tab.kind, allowed = true)

  /** A frame that pageBlock stopped. */
  fun frameStopped(tab: Tab, url: String, block: PageBlock) {
    val id = browser.extensions.pageIdOf(tab)
    val stopped = if (id == 0L) -1 else ContentBlockerNative.frameStopped(id, url, block.list)
    if (stopped >= 0) onEvent(id, stopped)
  }

  private val embedsScript by lazy { ContentBlockerNative.embedsScript() }

  /**
   * Click to load (#469), as on air/OS and Linux: air/OS's placeholder script runs in Summit's own world of each page
   * (the page cannot reach it) and asks here whether the page's embeds are stopped; a placeholder's Load lets its frame
   * through on this site until Summit quits, "Always for this site" saves the site (a private tab loads the page's
   * embeds only). The page goes ahead once the engine has the new exceptions.
   */
  fun attachEmbeds(tab: Tab, page: org.wpewebkit.wpeview.WebPage) {
    page.addWorldScript("summit-embeds", "summitEmbeds", embedsScript) { body, reply ->
      val message = try { JSONObject(body) } catch (e: org.json.JSONException) { null }
      val url = tab.url
      val choices = if (url.startsWith("http")) shieldChoices(url) else JSONObject()
      val site = choices.optString("site")
      val type = message?.optString("type").orEmpty()
      if (message == null || site.isEmpty() || !started) {
        reply.reply("off")
      } else if (type == "load" || type == "always") {
        val list = message.optJSONArray("frames") ?: JSONArray()
        val frames = Array(minOf(list.length(), 50)) { list.optString(it) }
        Thread {
          reply.reply(if (ContentBlockerNative.allowEmbeds(site, type == "always" && !tab.private, frames)) "ok" else "no")
        }.start()
      } else {
        reply.reply(if (!choices.optBoolean("off") && ContentBlockerNative.embedsStopped(site, tab.private || tab.tor)) "on" else "off")
      }
    }
  }

  /** A new main-frame load of the tab's page starts its count again. */
  fun pageStarted(tab: Tab, url: String) {
    val id = browser.extensions.pageIdOf(tab)
    if (id == 0L || !started) return
    ContentBlockerNative.pageStarted(id, url)
    PrivacyReport.get(context).pageStarted(id, tab)
    tab.stoppedRequests = 0
    tab.protectionsVersion++
  }

  /** A page that goes (its tab closed or discarded). */
  fun pageClosed(id: Long) {
    tabOfPage.remove(id)
    if (id != 0L && started) ContentBlockerNative.pageStarted(id, "")
    PrivacyReport.instanceOrNull()?.pageClosed(id)
  }

  // The tab of each page the engine reported on, checked again with one lookup: finding it by asking every tab's
  // page for its id (a call into the engine each) at every stopped request cost the UI thread ~50 ms a news page
  // with 70 tabs open.
  private val tabOfPage = HashMap<Long, Tab>()

  internal fun onEvent(page: Long, stopped: Int) {
    // Its page's id still being this one is the check (a closed tab's page is gone); browser.tabs is a snapshot
    // list, whose every read costs more than the lookup.
    val known = tabOfPage[page]?.takeIf { browser.extensions.pageIdOf(it) == page }
    val tab = known ?: browser.preview?.takeIf { browser.extensions.pageIdOf(it) == page }
      ?: browser.tabs.firstOrNull { browser.extensions.pageIdOf(it) == page }
    if (tab == null) {
      tabOfPage.remove(page)
      return
    }
    if (known == null) {
      if (tabOfPage.size >= 256) tabOfPage.clear()
      tabOfPage[page] = tab
    }
    tab.stoppedRequests = stopped
    tab.protectionsVersion++
  }

  /** What the shield panel shows for the tab's page (core PageProtections as JSON). */
  fun protections(tab: Tab): JSONObject {
    val id = browser.extensions.pageIdOf(tab)
    return JSONObject(if (id == 0L || !started) "{}" else ContentBlockerNative.pageProtections(id))
  }

  // ----------------------------------------------------------------- settings

  data class ListState(val name: String, val title: String, val category: String, val enabled: Boolean, val rules: Int,
    val updated: Long, val version: String, val error: String, val leftOut: String, val custom: Boolean, val source: String)

  fun lists(): List<ListState> {
    val array = JSONArray(ContentBlockerNative.lists())
    return (0 until array.length()).map { array.getJSONObject(it) }.map {
      ListState(it.getString("name"), it.optString("title"), it.optString("category"), it.optBoolean("enabled"), it.optInt("rules"),
        it.optLong("updated"), it.optString("version"), it.optString("error"), it.optString("leftOut"), it.optBoolean("custom"), it.optString("source"))
    }
  }

  fun status(): JSONObject = JSONObject(ContentBlockerNative.status())

  /** Turned on or off by the person: pages loaded from now on follow it. */
  fun setListEnabled(name: String, on: Boolean) = ContentBlockerNative.setListEnabled(name, on)
  fun switchOn(name: String) = ContentBlockerNative.switchOn(name)
  fun setSwitch(name: String, on: Boolean) = ContentBlockerNative.setSwitch(name, on)
  fun myFilters() = ContentBlockerNative.myFilters()
  fun setMyFilters(text: String) = ContentBlockerNative.setMyFilters(text)
  fun updateNow() = ContentBlockerNative.updateNow()

  /** "" when added, else why not. */
  fun addList(url: String): String = JSONObject(ContentBlockerNative.addList(url)).optString("error")
  fun removeList(name: String) = ContentBlockerNative.removeList(name)

  /** (line, reason) for the lines of My filters Summit does not apply. */
  fun problems(text: String): List<Pair<Int, String>> {
    val array = JSONArray(ContentBlockerNative.problems(text))
    return (0 until array.length()).map { array.getJSONObject(it) }.map { it.getInt("line") to it.getString("reason") }
  }
}
