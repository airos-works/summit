package works.airos.summit.browser

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WebsiteDataType
import works.airos.summit.core.SummitCore
import java.io.File
import java.util.EnumSet
import java.util.concurrent.atomic.AtomicInteger

/**
 * The privacy decisions air/OS and Linux make in src/core (#529), through libsummit's PrivacyJni.cpp: clearing and
 * forgetting, bounce tracking, link tracking protection and HTTPS-Only / Block scripts.
 */
object PrivacyNative {
  init {
    System.loadLibrary("summit")
  }

  @JvmStatic external fun loadSafeBrowsing(directory: String): Long
  @JvmStatic external fun stopSafeBrowsingUpdate(stop: Boolean)
  @JvmStatic external fun updateSafeBrowsing(directory: String): Boolean
  @JvmStatic external fun revocationCheckDelay(directory: String, refresh: Boolean): Long
  @JvmStatic external fun safeBrowsingThreat(url: String): String?
  @JvmStatic external fun settings(): String
  @JvmStatic external fun setSetting(key: String, value: String): Boolean
  @JvmStatic external fun forgetHistorySince(since: Long): Int
  @JvmStatic external fun forgetSite(url: String): String
  @JvmStatic external fun scrubBackups(profileJson: String, kind: String, argument: String)
  @JvmStatic external fun keptSites(): String
  @JvmStatic external fun siteOf(url: String): String
  @JvmStatic external fun domainOf(url: String): String
  @JvmStatic external fun shieldSitesOf(domain: String): String
  @JvmStatic external fun loadBounces(path: String)
  @JvmStatic external fun navigationDecided(source: String, target: String, redirect: Boolean, userGesture: Boolean,
    formSubmission: Boolean, browserInitiated: Boolean)
  @JvmStatic external fun interacted(url: String)
  @JvmStatic external fun dueBounces(openUrlsJson: String): String
  @JvmStatic external fun waitingBounces(): Int
  @JvmStatic external fun saveBounces(path: String): Boolean
  @JvmStatic external fun loadLinkRules(directory: String, builtInQuery: String, builtInClean: String, builtInDebounce: String,
    summitQuery: String): Int
  @JvmStatic external fun linkListsUpdated(directory: String): Long
  @JvmStatic external fun updateLinkLists(directory: String): String
  @JvmStatic external fun filterNavigation(url: String, source: String, isPrivate: Boolean): String
  @JvmStatic external fun cleanForSharing(url: String): String
  @JvmStatic external fun copiedAddress(url: String, remove: Boolean, privateOrTor: Boolean): String
  @JvmStatic external fun httpsOnlyAddress(url: String, isPrivate: Boolean): String
  @JvmStatic external fun allowHttp(url: String)
  @JvmStatic external fun scriptsOff(url: String): Boolean
  @JvmStatic external fun describeHttpsOnly(url: String): String
  @JvmStatic external fun siteChoices(url: String): String
}

/**
 * Clearing and forgetting (#529, as air/OS's and Linux's): Clear Browsing Data for a time range, Forget This Site,
 * clearing when Summit quits, and forgetting the sites pages only bounce through; link tracking protection (Brave's
 * lists, updated weekly); HTTPS-Only's page. One per process, made by [get] for the browser.
 */
class Privacy private constructor(private val appContext: Context, private val browser: Browser) {
  companion object {
    private const val TAG = "Summit"
    /** Link privacy's lists are fetched again when a week old, as on air/OS and Linux. */
    private const val LINK_LIST_INTERVAL_S = 7 * 24 * 3600L
    /** Bounces are looked at every ten minutes (SUMMIT_TEST_BOUNCE_SWEEP: seconds, for tests). */
    private val BOUNCE_SWEEP_MS = (System.getenv("SUMMIT_TEST_BOUNCE_SWEEP")?.toLongOrNull()?.takeIf { it > 0 } ?: 600L) * 1000

    /** The ranges Clear Browsing Data offers, as air/OS's Preferences and Linux's: seconds back from now, 0 all time. */
    val RANGES = listOf(3600L to "The last hour", 86400L to "The last 24 hours", 7 * 86400L to "The last 7 days",
      28 * 86400L to "The last 4 weeks", 0L to "All time")

    @Volatile private var instance: Privacy? = null

    fun get(browser: Browser, context: Context): Privacy =
      instance ?: synchronized(this) {
        instance ?: Privacy(context.applicationContext, browser).also {
          instance = it
          it.start()
        }
      }

    fun instanceOrNull(): Privacy? = instance
  }

  /** What Clear Browsing Data and the quit clearing remove. */
  data class Choices(val history: Boolean, val cookies: Boolean, val cache: Boolean, val downloads: Boolean) {
    val empty: Boolean get() = !history && !cookies && !cache && !downloads
  }

  private val handler = Handler(Looper.getMainLooper())
  private val profileDir = Profiles.directory(appContext)
  private val profileJson = profileDir.resolve("profile.json").absolutePath
  private val bouncesFile = profileDir.resolve("bounce-sites.json").absolutePath
  private val linkListDir = profileDir.resolve("link-privacy").absolutePath
  /** Cookies and data still to clear from a quit that ended before the engine finished (types, kept sites). */
  private val pendingQuitFile = profileDir.resolve("clear-on-quit.json")
  private val bounceSweep = object : Runnable {
    override fun run() {
      sweepBounces()
      handler.postDelayed(this, BOUNCE_SWEEP_MS)
    }
  }
  private var started = false
  /** The token of HTTPS-Only's page: its link acts only for the page Summit made. */
  private val httpsPageToken = java.util.UUID.randomUUID().toString().replace("-", "")

  /** Once, after the profile is open and before pages load: link rules, bounce records, an unfinished quit clearing. */
  private fun start() {
    if (started) return
    started = true
    loadLinkRules()
    // Off-the-record visits' list (#345), read in the background before the first navigation.
    OffTheRecord.get(browser, appContext)
    handler.postDelayed({ updateLinkLists() }, 180_000)
    PrivacyNative.loadBounces(bouncesFile)
    handler.postDelayed(bounceSweep, BOUNCE_SWEEP_MS)
    // Before the restored tabs load (the engine's requests follow the clearing in order): what the last quit could
    // not finish, as when Android ended the engine's processes with the removed task.
    resumeQuitClearing()
  }

  // ---------------------------------------------------------------- settings

  fun settings(): JSONObject = JSONObject(PrivacyNative.settings())

  fun setSetting(key: String, value: Boolean) {
    if (PrivacyNative.setSetting(key, value.toString())) SummitCore.save()
  }

  /** Settings › When Summit quits, clear: "history", "cookies", "cache", "downloads". */
  fun quitChoices(): Set<String> {
    val list = settings().optJSONArray("clearOnQuit") ?: JSONArray()
    return (0 until list.length()).map { list.getString(it) }.toSet()
  }

  fun setQuitChoices(choices: Set<String>) {
    if (PrivacyNative.setSetting("clearOnQuit", JSONArray(choices.toList()).toString())) SummitCore.save()
    QuitWatch.update(appContext, choices.isNotEmpty())
  }

  // ---------------------------------------------------------------- clearing

  private fun dataTypes(cookies: Boolean, cache: Boolean): Set<WebsiteDataType> {
    val types = EnumSet.noneOf(WebsiteDataType::class.java)
    if (cookies) types += EnumSet.complementOf(EnumSet.of(WebsiteDataType.Cache))
    if (cache) types += WebsiteDataType.Cache
    return types
  }

  /**
   * Clear Browsing Data (#529): what changed in the last [seconds] (0: all time). History takes the recently closed
   * tabs of that time with it, and for all time the pages' icons and tracking prevention's records of the sites
   * visited (as air/OS's clearing of history). The downloads list is cleared whole, as on Linux. done: on the main
   * thread once the engine finished.
   */
  fun clearBrowsingData(seconds: Long, choices: Choices, done: () -> Unit = {}) {
    val sinceMillis = if (seconds > 0) System.currentTimeMillis() - seconds * 1000 else 0
    val since = sinceMillis / 1000
    if (choices.history) {
      PrivacyNative.forgetHistorySince(since)
      browser.hardened.refreshFamiliarHosts()
      // The privacy statistics go with the history, for the days the range touches (#342).
      PrivacyReport.get(appContext).forgetSince(since)
      saveAndScrub("history", since.toString())
    }
    if (choices.downloads) browser.downloads.clearFinished()
    // Since Last Visit's pages are site data, as the cookies are.
    if (choices.cookies) SinceLastVisit.forgetSiteData(since = since)
    val pending = AtomicInteger(1)
    val finished = { if (pending.decrementAndGet() == 0) done() }
    val types = dataTypes(choices.cookies, choices.cache)
    for (context in browser.persistentContexts()) {
      if (choices.history && since == 0L) {
        context.clearFavicons()
        pending.incrementAndGet()
        context.clearTrackingPreventionData { finished() }
      }
      if (types.isNotEmpty()) {
        pending.incrementAndGet()
        context.clearWebsiteData(types, sinceMillis) { cleared ->
          if (!cleared) Log.w(TAG, "clearing website data did not finish")
          finished()
        }
      }
    }
    finished()
  }

  /** Saves the profile, then makes its backup copies forget the same (#425): a copy made by this save is scrubbed too. */
  private fun saveAndScrub(kind: String, argument: String) {
    val error = SummitCore.save(wait = true)
    if (error.isNotEmpty()) Log.w(TAG, "saving the profile: $error")
    PrivacyNative.scrubBackups(profileJson, kind, argument)
  }

  /**
   * Forget This Site (#529, as air/OS's and Linux's): its cookies, storage, cache and tracking records, its history and
   * downloads, and every choice and permission the profile keeps for it. Its open normal tabs load again once its data
   * is gone. Private and Tor tabs keep none of it. Returns the site, or "" for an address without one.
   */
  fun forgetSite(url: String, done: () -> Unit = {}): String {
    // The registrable domain, every host under it, as the profile and Linux forget a site.
    val site = PrivacyNative.domainOf(url)
    if (site.isEmpty()) return ""
    // The shields' choices of each of its hosts, for the engine too (the blocker's and fingerprinting's).
    val hosts = JSONArray(PrivacyNative.shieldSitesOf(site))
    for (i in 0 until hosts.length()) browser.contentBlocker.changeShield("https://${hosts.getString(i)}/", "forget", 0)
    PrivacyNative.forgetSite("https://$site/")
    browser.hardened.refreshFamiliarHosts()
    PrivacyReport.get(appContext).forgetSite(site)
    saveAndScrub("site", site)
    browser.downloads.items.removeAll { it.state != "active" && PrivacyNative.domainOf(it.url) == site }
    val all = EnumSet.allOf(WebsiteDataType::class.java)
    val sessions = browser.persistentContexts()
    val pending = AtomicInteger(sessions.size)
    for (context in sessions) context.clearWebsiteDataForSite("https://$site/", all) {
      if (pending.decrementAndGet() != 0) return@clearWebsiteDataForSite
      // Sooner, its pages read the old cookies and storage, and a page that writes as it loads stores them again.
      for (tab in browser.tabs.toList()) {
        if (!tab.private && !tab.tor && PrivacyNative.domainOf(tab.url) == site) tab.page?.reload()
      }
      done()
    }
    Log.i(TAG, "forgot $site")
    return site
  }

  // ---------------------------------------------------------------- quitting

  /**
   * Clears what Settings › When Summit quits says (#529, #328 on air/OS): from the page menu's Quit (offered while
   * something is to be cleared, as Firefox for Android's "Delete browsing data on quit" and Brave's "Clear data on
   * exit" do), or when Summit's task is removed from the recent apps. Sites kept signed in keep their cookies and
   * data. done: once the engine finished, or after ten seconds; what it had not cleared then is cleared at the
   * next start.
   */
  fun clearOnQuit(deferEngine: Boolean = false, done: () -> Unit) {
    val choices = quitChoices()
    if (choices.isEmpty()) return done()
    if ("history" in choices) {
      PrivacyNative.forgetHistorySince(0)
      browser.hardened.refreshFamiliarHosts()
      saveAndScrub("history", "0")
    }
    if ("downloads" in choices) browser.downloads.clearFinished()
    val types = dataTypes("cookies" in choices, "cache" in choices)
    val trackingRecords = "history" in choices || "cookies" in choices
    if (types.isEmpty() && !trackingRecords) return done()
    val kept = JSONArray(PrivacyNative.keptSites())
    val keptUrls = (0 until kept.length()).map { "https://${kept.getString(it)}/" }.toSet()
    // Written first: what the engine has not finished when the process ends is cleared at the next start.
    runCatching {
      pendingQuitFile.writeText(JSONObject().put("types", JSONArray(types.map { it.name }))
        .put("trackingRecords", trackingRecords).put("kept", JSONArray(keptUrls.toList())).toString())
    }
    // A removed task's engine processes were ended before Android said so (and the engine would still answer that it
    // cleared): the next start clears.
    if (deferEngine) {
      Log.i(TAG, "website data is cleared at the next start")
      return done()
    }
    var finished = false
    val pending = AtomicInteger(1)
    val failed = java.util.concurrent.atomic.AtomicBoolean(false)
    val finish = {
      if (!finished && pending.decrementAndGet() <= 0) {
        finished = true
        // The engine's processes can end first (Android ends them with a removed task): then the next start clears.
        if (failed.get()) Log.i(TAG, "website data is cleared at the next start")
        else {
          Log.i(TAG, "cleared what quitting clears")
          pendingQuitFile.delete()
        }
        done()
      }
    }
    runQuitClearing(types, trackingRecords, keptUrls, pending, failed, finish)
    handler.postDelayed({
      if (!finished) {
        finished = true
        Log.i(TAG, "website data is cleared at the next start")
        done()
      }
    }, 10_000)
  }

  /**
   * The page menu's Quit (#529): saves the session, clears what Settings says, then closes Summit's task and ends its
   * process (as Firefox for Android's Quit), which ends its private and Tor tabs and the http pages allowed.
   */
  fun quit(activity: android.app.Activity) {
    browser.saveSession(wait = true)
    save()
    // Not again for the task's removal.
    QuitWatch.update(appContext, false)
    // Gone from the screen and the recent apps at once; the process ends when the engine finished clearing (that
    // takes seconds with a big cache).
    activity.finishAndRemoveTask()
    clearOnQuit {
      handler.postDelayed({ android.os.Process.killProcess(android.os.Process.myPid()) }, 300)
    }
  }

  private fun runQuitClearing(types: Set<WebsiteDataType>, trackingRecords: Boolean, keptUrls: Set<String>,
    pending: AtomicInteger, failed: java.util.concurrent.atomic.AtomicBoolean, finish: () -> Unit) {
    val clearIcons = "history" in quitChoices()
    // Since Last Visit's pages go with the cookies, the kept sites' stay.
    if (WebsiteDataType.Cookies in types)
      SinceLastVisit.forgetSiteData(kept = keptUrls.map { PrivacyNative.domainOf(it) }, wait = true)
    for (context in browser.persistentContexts()) {
      if (clearIcons) context.clearFavicons()
      if (trackingRecords) {
        pending.incrementAndGet()
        context.clearTrackingPreventionData { finish() }
      }
      if (types.isNotEmpty()) {
        pending.incrementAndGet()
        context.clearWebsiteDataExcept(types, keptUrls) { cleared ->
          if (cleared != true) failed.set(true)
          finish()
        }
      }
    }
    finish()
  }

  private fun resumeQuitClearing() {
    val text = runCatching { pendingQuitFile.readText() }.getOrNull() ?: return
    val saved = runCatching { JSONObject(text) }.getOrNull()
    if (saved == null) {
      pendingQuitFile.delete()
      return
    }
    val names = saved.optJSONArray("types") ?: JSONArray()
    val types = (0 until names.length()).mapNotNull { i ->
      WebsiteDataType.values().firstOrNull { it.name == names.getString(i) }
    }.toSet()
    val kept = saved.optJSONArray("kept") ?: JSONArray()
    val keptUrls = (0 until kept.length()).map { kept.getString(it) }.toSet()
    Log.i(TAG, "clearing what the last quit left")
    val pending = AtomicInteger(1)
    val failed = java.util.concurrent.atomic.AtomicBoolean(false)
    runQuitClearing(types, saved.optBoolean("trackingRecords"), keptUrls, pending, failed) {
      if (pending.decrementAndGet() <= 0 && !failed.get()) pendingQuitFile.delete()
    }
  }

  // ---------------------------------------------------------------- bounce tracking

  /**
   * A normal tab's main-frame navigation (#326): from the page at source to target. Not for private or Tor tabs,
   * whose data goes when they close.
   */
  fun navigationDecided(tab: Tab, source: String, target: String, redirect: Boolean, userGesture: Boolean,
    browserInitiated: Boolean) {
    if (tab.private || tab.tor) return
    PrivacyNative.navigationDecided(source, target, redirect, userGesture, false, browserInitiated)
  }

  /** The user touched or typed in the page of a normal tab. */
  fun interacted(tab: Tab?) {
    if (tab == null || tab.private || tab.tor || !tab.url.startsWith("http")) return
    PrivacyNative.interacted(tab.url)
  }

  private fun sweepBounces() {
    val open = JSONArray(browser.tabs.filter { !it.private && !it.tor }.map { it.url })
    val due = JSONArray(PrivacyNative.dueBounces(open.toString()))
    if (due.length() > 0) {
      val all = EnumSet.allOf(WebsiteDataType::class.java)
      val contexts = browser.persistentContexts()
      for (i in 0 until due.length()) {
        val site = due.getString(i)
        Log.i(TAG, "forgetting $site (a site only bounced through)")
        for (context in contexts) context.clearWebsiteDataForSite("https://$site/", all, null)
      }
    }
    PrivacyNative.saveBounces(bouncesFile)
  }

  /** Before the process may end (the app goes to the background). */
  fun save() {
    PrivacyNative.saveBounces(bouncesFile)
  }

  // ---------------------------------------------------------------- navigations

  /**
   * A navigation of a tab's page (WebPageClient.shouldOverrideUrlLoading): the HTTPS-Only page's link; for the main
   * frame, bounce tracking's record, then link tracking protection and HTTPS-Only, which send it elsewhere. True when
   * the navigation was taken over.
   */
  fun pageNavigation(tab: Tab, page: org.wpewebkit.wpeview.WebPage, url: String, method: String, mainFrame: Boolean,
    gesture: Boolean, redirect: Boolean): Boolean {
    if (httpsPageAction(tab, url)) return true
    val offTheRecord = OffTheRecord.get(browser, appContext)
    if (mainFrame && offTheRecord.pageAction(tab, page, url)) return true
    if (!mainFrame || !url.startsWith("http")) return false
    // A site on the Request-OTR list asks first (#345).
    if (offTheRecord.intercept(tab, page, url)) return true
    val current = tab.committedUrl
    // A server redirect comes from where the navigation it follows went.
    val source = if (redirect) tab.lastNavigationTarget.ifEmpty { current } else current
    navigationDecided(tab, source, url, redirect, gesture, browserInitiated = false)
    var target = url
    if (method == "GET") {
      filterNavigation(tab, url, current)?.let { target = it }
      // Not where a server sends the page: two sites that each send to the other would never end.
      if (!redirect) browser.linkRules.rewrite(target)?.let { target = it }
    }
    httpsOnlyAddress(tab, target)?.let { target = it }
    tab.lastNavigationTarget = target
    if (target == url) {
      applyScripts(tab, page, url)
      return false
    }
    Log.i(TAG, "navigation of tab ${tab.id} goes to another address (link privacy or HTTPS-Only)")
    page.loadUrl(target)
    return true
  }

  /**
   * An address Summit loads in a tab itself (typed, from another app, a bookmark): where it loads, cleaned and over
   * https as the page's own navigations are (from outside, so parameters go even on the same site).
   */
  fun appNavigation(tab: Tab, url: String): String {
    if (!url.startsWith("http")) return url
    // A site on the Request-OTR list asks first (#345).
    OffTheRecord.get(browser, appContext).interceptApp(tab, url)?.let { return it }
    var target = url
    filterNavigation(tab, url, "")?.let { target = it }
    browser.linkRules.rewrite(target)?.let { target = it }
    httpsOnlyAddress(tab, target)?.let { target = it }
    navigationDecided(tab, tab.url, target, redirect = false, userGesture = false, browserInitiated = true)
    tab.lastNavigationTarget = target
    return target
  }

  // ---------------------------------------------------------------- link tracking protection

  private fun asset(name: String): String =
    runCatching { appContext.assets.open("link-privacy/$name").use { it.readBytes().decodeToString() } }.getOrDefault("")

  /**
   * Off the main thread, one load after another (navigations are decided on the main thread, on the way to the first
   * paint): until the rules are in, navigations go through uncleaned (the native side has no rules yet), never waiting.
   */
  private val linkRulesLoader = java.util.concurrent.Executors.newSingleThreadExecutor { Thread(it, "Link privacy rules") }

  private fun loadLinkRules() {
    linkRulesLoader.execute {
      val started = System.nanoTime()
      val count = PrivacyNative.loadLinkRules(linkListDir, asset("query-filter.json"), asset("clean-urls.json"),
        asset("debounce.json"), asset("summit-query-filter.json"))
      Log.i(TAG, "link privacy: $count rules (${(System.nanoTime() - started) / 1_000_000} ms, off the main thread)")
    }
  }

  /** Brave's lists, fetched again when a week old (as Linux's and air/OS's LinkPrivacyService); off the main thread. */
  private fun updateLinkLists() {
    val now = System.currentTimeMillis() / 1000
    val updated = PrivacyNative.linkListsUpdated(linkListDir)
    if (updated > 0 && now >= updated && now - updated < LINK_LIST_INTERVAL_S) {
      val wait = minOf(LINK_LIST_INTERVAL_S - (now - updated) + 60, 24 * 3600L)
      handler.postDelayed({ updateLinkLists() }, wait * 1000)
      return
    }
    Thread({
      val error = PrivacyNative.updateLinkLists(linkListDir)
      handler.post {
        if (error.isEmpty()) {
          Log.i(TAG, "link privacy lists updated")
          loadLinkRules()
          handler.postDelayed({ updateLinkLists() }, 24 * 3600 * 1000L)
        } else {
          Log.i(TAG, "link privacy lists not updated: $error")
          handler.postDelayed({ updateLinkLists() }, 6 * 3600 * 1000L)
        }
      }
    }, "Link privacy lists").start()
  }

  /**
   * A tab's main-frame navigation to url from the page at source ("" for one Summit started): where it should go instead
   * (a known tracking redirector skipped, tracking parameters removed: Settings › Privacy, always in private and Tor
   * tabs), or null to let it go.
   */
  fun filterNavigation(tab: Tab, url: String, source: String): String? =
    PrivacyNative.filterNavigation(url, source, tab.private || tab.tor).ifEmpty { null }
      ?.also { PrivacyReport.get(appContext).parametersStripped(tab) }

  /** Copy Clean Link: the address without the tracking parameters the lists know, whatever the setting. */
  fun cleanLink(url: String): String = if (url.startsWith("http")) PrivacyNative.cleanForSharing(url) else url

  /**
   * An address as every other command copies or sends it (#822, the core's CopiedAddress, as on Linux): clean while
   * Remove tracking parameters is on and always from private and Tor tabs, else character for character as it is.
   */
  fun copiedAddress(tab: Tab?, url: String): String =
    PrivacyNative.copiedAddress(url, settings().optBoolean("removeTrackingParameters", true), tab != null && (tab.private || tab.tor))

  /** The other one of the two, where they differ: what the command is called, and the address. */
  fun otherAddress(tab: Tab?, url: String): Pair<Boolean, String>? {
    if (copiedAddress(tab, url) != url) return true to url
    return cleanLink(url).takeIf { it != url }?.let { false to it }
  }

  // ---------------------------------------------------------------- HTTPS-Only and Block scripts

  /**
   * HTTPS-Only (#343, Settings or the site's shield): the https address a main-frame navigation to the http address url
   * goes to instead, or null. The tab remembers it: if it fails, the HTTPS-Only page offers the http page.
   */
  fun httpsOnlyAddress(tab: Tab, url: String): String? {
    if (tab.tor) return null
    val secure = PrivacyNative.httpsOnlyAddress(url, tab.private).ifEmpty { return null }
    tab.httpsOnlyUrl = secure
    return secure
  }

  /**
   * The failed load of tab's https address that HTTPS-Only chose, with its page shown instead (true); false for any
   * other failure. Its certificate failing is the certificate's error page, not this one.
   */
  fun showHttpsOnlyPage(tab: Tab, url: String, certificateError: Boolean): Boolean {
    if (tab.httpsOnlyUrl.isEmpty() || tab.httpsOnlyUrl != url) return false
    tab.httpsOnlyUrl = ""
    if (certificateError) return false
    val http = "http://" + url.removePrefix("https://")
    val text = JSONObject(PrivacyNative.describeHttpsOnly(http))
    tab.httpsOnlyHttpUrl = http
    tab.page?.loadAlternateHtml(ErrorPage.html(text.optString("title"), text.optString("explanation"),
      "Continue to the http Page" to "summit-https:continue?token=$httpsPageToken"), url, url)
    tab.loading = false
    return true
  }

  /** The HTTPS-Only page's link: true when it was this one's (the http page then loads, until Summit closes). */
  fun httpsPageAction(tab: Tab, url: String): Boolean {
    if (!url.startsWith("summit-https:")) return false
    val http = tab.httpsOnlyHttpUrl
    if (url == "summit-https:continue?token=$httpsPageToken" && http.isNotEmpty()) {
      tab.httpsOnlyHttpUrl = ""
      PrivacyNative.allowHttp(http)
      // After this navigation is turned down: a load started inside its decision was cancelled with it.
      handler.post { tab.page?.loadUrl(http) }
    }
    return true
  }

  /** Block scripts (the site's shield): whether url's site runs no JavaScript. */
  fun scriptsOff(url: String): Boolean = url.startsWith("http") && PrivacyNative.scriptsOff(url)

  /**
   * Block scripts for the page about to load url in tab (before it commits, as Linux swaps its settings when the
   * navigation is decided on). It raises protection, so private tabs keep the site's choice too (#463). An extension's
   * page keeps its scripts.
   */
  fun applyScripts(tab: Tab, page: org.wpewebkit.wpeview.WebPage, url: String) {
    if (tab.extensionPage) return
    val on = !scriptsOff(url)
    if (page.settings.javaScriptEnabled != on) page.settings.javaScriptEnabled = on
  }
}
