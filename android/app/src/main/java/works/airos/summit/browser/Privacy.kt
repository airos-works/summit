package works.airos.summit.browser

import android.app.ApplicationExitInfo
import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpe.WPERuntime
import org.wpewebkit.wpeview.WebContext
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
  @JvmStatic external fun forgetHistorySince(since: Long, until: Long, includeContainers: Boolean = true): Int
  @JvmStatic external fun siteUses(visited: String, until: Long): String
  @JvmStatic external fun sitesToClear(uses: String, found: String, since: Long, until: Long, usedBefore: Boolean): String
  @JvmStatic external fun forgetSite(url: String): String
  @JvmStatic external fun forgetForms(since: Long, until: Long): Int
  @JvmStatic external fun formsSyncedText(): String
  @JvmStatic external fun scrubBackups(profileJson: String, kind: String, argument: String)
  @JvmStatic external fun removeCertificate(name: String)
  @JvmStatic external fun scrubWhenSaved(profileJson: String)
  @JvmStatic external fun quitWork(): String
  @JvmStatic external fun quitNoteBegin(path: String): String
  @JvmStatic external fun quitNoteCleared()
  @JvmStatic external fun quitNoteEnd()
  @JvmStatic external fun clearingsBegin(path: String): String
  @JvmStatic external fun clearingStarted(forget: String, kinds: String, since: Long, until: Long): Long
  @JvmStatic external fun clearingFinished(number: Long)
  @JvmStatic external fun siteOf(url: String): String
  @JvmStatic external fun domainOf(url: String): String
  @JvmStatic external fun shieldSitesOf(domain: String): String
  @JvmStatic external fun loadBounces(path: String)
  @JvmStatic external fun navigationDecided(source: String, target: String, redirect: Boolean, userGesture: Boolean,
    formSubmission: Boolean, browserInitiated: Boolean)
  @JvmStatic external fun interacted(url: String)
  @JvmStatic external fun dueBounces(openUrlsJson: String): String
  @JvmStatic external fun waitingBounces(): Int
  @JvmStatic external fun clearBounces(since: Long, withData: String)
  @JvmStatic external fun saveBounces(path: String): Boolean
  @JvmStatic external fun loadLinkRules(directory: String, builtInQuery: String, builtInClean: String, builtInDebounce: String,
    summitQuery: String): Int
  @JvmStatic external fun linkListsUpdated(directory: String): Long
  @JvmStatic external fun updateLinkLists(directory: String): String
  @JvmStatic external fun filterNavigation(url: String, source: String, isPrivate: Boolean): String
  @JvmStatic external fun cleanForSharing(url: String): String
  @JvmStatic external fun copiedAddress(url: String, remove: Boolean, privateOrTor: Boolean): String
  @JvmStatic external fun httpsOnlyAddress(url: String, isPrivate: Boolean, kind: Int): String
  /** False: the site keeps sending the page back to http. */
  @JvmStatic external fun httpsOnlyAnother(tab: Long, https: String): Boolean
  /** A page arrived (an error page too), the person started a load, or the tab closed. */
  @JvmStatic external fun httpsOnlyReset(tab: Long)
  /** SecureFiles.kt. */
  @JvmStatic external fun fileStart(file: Long, url: String, isPrivate: Boolean, kind: Int): String
  @JvmStatic external fun fileAgain(file: Long): String
  @JvmStatic external fun fileMayFallBack(file: Long): Boolean
  @JvmStatic external fun fileFailed(file: Long, stopped: Boolean): String
  @JvmStatic external fun fileRedirect(file: Long, url: String): Boolean
  @JvmStatic external fun fileAllow(file: Long)
  @JvmStatic external fun fileDone(file: Long)
  @JvmStatic external fun allowHttp(url: String, kind: Int)
  /** The last Tor tab closed: what its HTTPS-Only pages allowed is forgotten. */
  @JvmStatic external fun tabsClosed(kind: Int)
  @JvmStatic external fun scriptsOff(url: String): Boolean
  @JvmStatic external fun describeHttpsOnly(url: String): String
  @JvmStatic external fun siteChoices(url: String, kind: Int): String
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
    /** Pages that still wait for the last run's data to go say so. */
    private const val CLEARING_SAID_MS = 10_000L
    /** What a site keeps itself: not the engine's own records about it. */
    private val OWN_DATA = EnumSet.complementOf(EnumSet.of(WebsiteDataType.Cache, WebsiteDataType.HSTS, WebsiteDataType.TrackingPrevention))
    /** So long Quit waits for what was to be cleared just before. */
    private const val QUIT_WAITS_MS = 2000L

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

    /** Android gives the window of an earlier process back (#819). Before the first [get]. */
    var taskRestored = false

    private fun noteFile(context: Context) = Profiles.directory(context).resolve("clear-on-quit.json")

    private fun clearingsFile(context: Context) = Profiles.directory(context).resolve("clear-at-start.json")

    /** The last run may have left something to clear: that goes before anything of the profile is shown. */
    fun mayHaveLeftOver(context: Context) = noteFile(context).exists() || clearingsFile(context).exists()
  }

  /** What Clear Browsing Data and the quit clearing remove. */
  data class Choices(val history: Boolean, val cookies: Boolean, val cache: Boolean, val downloads: Boolean,
    /** For a time range: the cookies and data of sites used before it too. */
    val usedBefore: Boolean = false) {
    val empty: Boolean get() = !history && !cookies && !cache && !downloads

    /** As the note has them, with Linux' names. */
    fun names() = listOf(history, cookies, cache, downloads, usedBefore).zip(KINDS).filter { it.first }.map { it.second }

    companion object {
      val KINDS = listOf("history", "cookies", "cache", "downloads", "used-before")
      fun of(names: Set<String>) = KINDS.map { it in names }.let { Choices(it[0], it[1], it[2], it[3], it[4]) }
    }
  }

  private val handler = Handler(Looper.getMainLooper())
  private val profileDir = Profiles.directory(appContext)
  private val profileJson = profileDir.resolve("profile.json").absolutePath
  private val bouncesFile = profileDir.resolve("bounce-sites.json").absolutePath
  private val linkListDir = profileDir.resolve("link-privacy").absolutePath
  private val bounceSweep = object : Runnable {
    override fun run() {
      sweepBounces()
      handler.postDelayed(this, BOUNCE_SWEEP_MS)
    }
  }
  private var started = false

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
    if (!AndroidSettings.flag(appContext, AndroidSettings.ICONS_CLEARED)) handler.post {
      clearIcons()
      AndroidSettings.setFlag(appContext, AndroidSettings.ICONS_CLEARED, true)
    }
    // Before the restored tabs load, which wait for it (Browser.loadWaiting).
    clearLeftOver()
    clearUnfinished()
  }

  // ---------------------------------------------------------------- settings

  fun settings(): JSONObject = JSONObject(PrivacyNative.settings())

  fun setSetting(key: String, value: Boolean) {
    if (PrivacyNative.setSetting(key, value.toString())) SummitCore.save()
  }

  /**
   * Settings › When Summit quits, clear: "history", "forms", "cookies", "cache", "downloads". The profile has "forms"
   * under a name of its own: an older version would drop it from the list.
   */
  fun quitChoices(): Set<String> {
    val settings = settings()
    val list = settings.optJSONArray("clearOnQuit") ?: JSONArray()
    return (0 until list.length()).map { list.getString(it) }.toSet() +
      (if (settings.optBoolean("clearFormsOnQuit")) setOf("forms") else emptySet())
  }

  fun setQuitChoices(choices: Set<String>) {
    PrivacyNative.setSetting("clearFormsOnQuit", ("forms" in choices).toString())
    if (PrivacyNative.setSetting("clearOnQuit", JSONArray((choices - "forms").toList()).toString())) SummitCore.save()
    watchQuit()
  }

  /** Android tells of a removal from the recent apps while something is to be cleared then, or is being cleared. */
  fun watchQuit() = QuitWatch.update(appContext, clearings.isNotEmpty() || quitChoices().isNotEmpty())

  // ---------------------------------------------------------------- clearing

  private fun dataTypes(cookies: Boolean, cache: Boolean): Set<WebsiteDataType> {
    val types = EnumSet.noneOf(WebsiteDataType::class.java)
    if (cookies) types += EnumSet.complementOf(EnumSet.of(WebsiteDataType.Cache))
    if (cache) types += WebsiteDataType.Cache
    return types
  }

  /**
   * What was asked for here, from its note on (core/QuitClearing.h): written before anything goes, as Android can end
   * Summit at any moment, and gone once the engine has cleared all of it. What does not get done is done again a second
   * later, twice, and then by the next start, before a page loads. [engine] is the engine's part. Main thread only.
   */
  private inner class Clearing(private val number: Long, private val engine: (Clearing) -> Unit, private var done: () -> Unit,
    /** The bounce records from then on go too, once the rest has gone; null for none. */
    private val bouncesSince: Long? = null) {
    private var tries = 0
    private var open = 0
    private var whole = true
    private var networkEnds = 0

    init {
      clearings += this
      watchQuit()
    }

    fun run() {
      tries++
      open = 1
      whole = true
      networkEnds = WPERuntime.getInstance().networkProcessEnds
      engine(this)
      answered(true)
    }

    /** Something that is waited for: call what this returns once, with whether it was done. */
    fun step(): (Boolean?) -> Unit {
      open++
      return ::answered
    }

    private fun answered(cleared: Boolean?) {
      if (cleared != true) whole = false
      if (--open > 0) return
      if (!whole) return again()
      if (bouncesSince != null) clearBounces(bouncesSince) { if (it) finish() else again() } else finish()
    }

    private fun finish() {
      tellDone()
      PrivacyNative.saveBounces(bouncesFile)
      PrivacyReport.get(appContext).saveNow {
        // Whether the engine's process had ended comes a moment after its answer.
        handler.postDelayed({ if (WPERuntime.getInstance().networkProcessEnds == networkEnds) end(true) else again() }, 500)
      }
    }

    private fun again() {
      if (tries < 3) handler.postDelayed(::run, 1000) else {
        Log.w(TAG, "something was not cleared: the next start does it")
        tellDone()
        end(false)
      }
    }

    private fun tellDone() {
      done()
      done = {}
    }

    private fun end(cleared: Boolean) {
      if (cleared) PrivacyNative.clearingFinished(number)
      clearings -= this
      watchQuit()
    }
  }

  private val clearings = HashSet<Clearing>()

  /**
   * The bounce records go with the history and the cookies, after them: a site that still has data stays known as used,
   * so that a page that redirects through it does not sign the person out (core/SiteForgetting's ClearSince).
   */
  internal fun clearBounces(since: Long, done: (Boolean) -> Unit) {
    val withData = JSONArray()
    val pending = AtomicInteger(1)
    var whole = true
    fun answered() {
      if (pending.decrementAndGet() > 0) return
      if (whole) {
        PrivacyNative.clearBounces(since, withData.toString())
        PrivacyNative.saveBounces(bouncesFile)
      }
      done(whole)
    }
    for (context in browser.persistentContexts()) {
      pending.incrementAndGet()
      context.getSiteUses(OWN_DATA) { list, complete ->
        whole = whole && complete
        for (use in list) withData.put(use.key)
        answered()
      }
    }
    answered()
  }

  /**
   * Clear Browsing Data (#529): what changed in the last [seconds] (0: all time). History takes the recently closed
   * tabs of that time and what was typed into forms and last used then (#1321) with it, and for all time tracking
   * prevention's records of the sites visited (as air/OS's clearing of history). The pages' icons go whole with any
   * range, as on Linux: the engine keeps each page's address beside its icon and no time. The cache and the downloads
   * list go whole too. Cookies and website data of a time range go by site (#1007): a site first used within it loses
   * all of it, one used before keeps all. done: on the main thread once the engine finished.
   */
  fun clearBrowsingData(seconds: Long, choices: Choices, done: () -> Unit = {}) {
    val until = System.currentTimeMillis() / 1000
    val since = if (seconds > 0) until - seconds else 0
    clear(PrivacyNative.clearingStarted("", JSONArray(choices.names()).toString(), since, until), since, until, choices, "[]", done)
  }

  /** What comes after [until] stays, where that can be told. [visited]: the history's sites of that time, if it is gone. */
  private fun clear(number: Long, since: Long, until: Long, choices: Choices, visited: String, done: () -> Unit) {
    // What the history says of the sites, before it goes.
    val uses = if (choices.cookies && since > 0) PrivacyNative.siteUses(visited, until) else null
    if (choices.history) {
      PrivacyNative.forgetHistorySince(since, until)
      PrivacyNative.forgetForms(since, until)
      browser.clearTabLists()
      browser.searchSuggestions.stop(forget = true)
      browser.hardened.refreshFamiliarHosts()
      // The privacy statistics go with the history, for the days the range touches (#342).
      PrivacyReport.get(appContext).forgetSince(since)
      // At the start the tabs may not be there yet.
      if (browser.tabs.isNotEmpty()) browser.saveSession()
      saveAndScrub("history", "$since $until")
    }
    if (choices.downloads) browser.downloads.clearFinished()
    Clearing(number, { clearing -> clearEngine(clearing, since, until, choices, uses) }, done,
      bouncesSince = since.takeIf { choices.history || choices.cookies }).run()
  }

  private fun clearEngine(clearing: Clearing, since: Long, until: Long, choices: Choices, uses: String?) {
    // Since Last Visit's pages are site data, as the cookies are.
    if (choices.cookies && uses == null) clearing.step().let { SinceLastVisit.forgetSiteData(then = { it(true) }) }
    val kinds = listOf(dataTypes(choices.cookies && uses == null, false), dataTypes(false, choices.cache)).filter { it.isNotEmpty() }
    if (uses != null) clearSitesSince(since, until, choices.usedBefore, uses, clearing)
    for (context in browser.persistentContexts()) {
      if (choices.history) context.clearFavicons()
      // Off, there are none, and the engine says false.
      if (choices.history && since == 0L && context.isTrackingPreventionEnabled) context.clearTrackingPreventionData(clearing.step())
      for (types in kinds) context.clearWebsiteData(types, clearing.step())
    }
  }

  /** One decision for the ordinary tabs' data and every container's. */
  private fun clearSitesSince(since: Long, until: Long, usedBefore: Boolean, uses: String, clearing: Clearing) {
    val done = clearing.step()
    val types = dataTypes(cookies = true, cache = false)
    val sessions = browser.persistentContexts()
    val found = JSONArray()
    val pending = AtomicInteger(sessions.size)
    var whole = true
    for (context in sessions) context.getSiteUses(types) { list, complete ->
      whole = whole && complete
      for (use in list) found.put(JSONArray().put(use.key).put(use.value))
      if (pending.decrementAndGet() != 0) return@getSiteUses
      // Without the cookies' dates a site used before may look new.
      if (!whole) {
        Log.w(TAG, "the sites' data could not be read: nothing of it is cleared")
        return@getSiteUses done(false)
      }
      val sites = JSONArray(PrivacyNative.sitesToClear(uses, found.toString(), since, until, usedBefore)).let { all -> List(all.length()) { all.getString(it) } }
      SummitCore.save()
      if (sites.isEmpty()) return@getSiteUses done(true)
      clearing.step().let { SinceLastVisit.forgetSiteData(sites, then = { it(true) }) }
      val urls = sites.map { "https://$it/" }
      for (session in sessions) {
        for (url in urls) session.forgetSignInsOfSite(url)
        session.clearWebsiteDataForSites(urls, types, clearing.step())
      }
      done(true)
    }
  }

  /** What was typed into forms and last used from [since] on (seconds since 1970; 0 for all), for extensions. */
  fun clearForms(since: Long) = PrivacyNative.forgetForms(since, Long.MAX_VALUE)

  /** Beside a choice that clears form values (#1321): that sync deletes them on the other devices too, or "". */
  fun formsSyncedText(): String = PrivacyNative.formsSyncedText()

  /** One page of the history. */
  fun removeHistory(url: String, container: Int) {
    SummitCore.removeHistory(url, container)
    if (container != 0) {
      SummitCore.save(wait = true)
      return
    }
    browser.hardened.refreshFamiliarHosts()
    browser.saveSession()
    saveAndScrub("page", url)
    clearIcons()
  }

  /** Clear only the history chosen in the Library. Other browsing data stays. */
  fun clearHistoryOf(source: Int, seconds: Long) {
    val since = if (seconds > 0) System.currentTimeMillis() / 1000 - seconds else 0
    if (source > 0) SummitCore.clearOwnHistory(source, since)
    else {
      PrivacyNative.forgetHistorySince(since, Long.MAX_VALUE, includeContainers = false)
      browser.hardened.refreshFamiliarHosts()
      saveAndScrub("history", since.toString())
    }
    browser.searchSuggestions.stop(forget = true)
  }

  /** An extension removed pages from the history. */
  fun historyRemoved(all: Boolean) {
    if (all) {
      browser.clearTabLists()
      browser.saveSession()
      saveAndScrub("history", "0")
      clearBounces(0) {}
    }
    clearIcons()
  }

  /** They come back with their pages. */
  internal fun clearIcons() = browser.persistentContexts().forEach { it.clearFavicons() }

  /** Saving works again: what was forgotten meanwhile goes from the backup copies too (#837). */
  internal fun savedAgain() = PrivacyNative.scrubWhenSaved(profileJson)

  /** Saves the profile, then makes its backup copies forget the same (#425): a copy made by this save is scrubbed too. */
  private fun saveAndScrub(kind: String, argument: String) {
    val error = SummitCore.save(wait = true)
    if (error.isNotEmpty()) Log.w(TAG, "saving the profile: $error")
    PrivacyNative.scrubBackups(profileJson, kind, argument)
  }

  /** A certificate accepted for a host (#938) is refused again. */
  fun removeCertificate(host: String, sha256: String) {
    PrivacyNative.removeCertificate("$host $sha256")
    saveAndScrub("certificate", "$host $sha256")
  }

  /**
   * Forget This Site (#529, as air/OS's and Linux's): its cookies, storage, cache and tracking records, its history,
   * what was typed into its forms, its downloads, and every choice and permission the profile keeps for it. Its open
   * normal tabs load again once its data is gone. Private and Tor tabs keep none of it. Returns the site, or "" for an
   * address without one.
   */
  fun forgetSite(url: String, done: () -> Unit = {}): String {
    // The registrable domain, every host under it, as the profile and Linux forget a site.
    val site = PrivacyNative.domainOf(url)
    if (site.isEmpty()) return ""
    forget(PrivacyNative.clearingStarted(site, "[]", 0, System.currentTimeMillis() / 1000), site, done)
    return site
  }

  private fun forget(number: Long, site: String, done: () -> Unit) {
    // The shields' choices of each of its hosts, for the engine too (the blocker's and fingerprinting's).
    val hosts = JSONArray(PrivacyNative.shieldSitesOf(site))
    for (i in 0 until hosts.length()) browser.contentBlocker.changeShield("https://${hosts.getString(i)}/", "forget", 0)
    PrivacyNative.forgetSite("https://$site/")
    browser.hardened.refreshFamiliarHosts()
    PrivacyReport.get(appContext).forgetSite(site)
    browser.clearTabLists(site)
    if (browser.tabs.isNotEmpty()) browser.saveSession()
    saveAndScrub("site", site)
    clearIcons()
    browser.downloads.remove { PrivacyNative.domainOf(it.url) == site }
    browser.siteStopping.whileStopped(site, { cleared -> Clearing(number, { clearData(site, it) }, cleared).run() }) {
      Log.i(TAG, "a site was forgotten")
      done()
    }
  }

  /** What of the site's pages still runs or is kept, then its data and the sign-ins typed for it. */
  private fun clearData(site: String, clearing: Clearing) {
    val url = "https://$site/"
    val sessions = browser.persistentContexts()
    val done = clearing.step()
    // The engine keeps nothing under a host such as "intranet", and says false.
    val keeps = WebContext.getWebsiteDataSite(url).isNotEmpty()
    val pending = AtomicInteger(sessions.size * 2)
    val stopped = { _: Boolean? ->
      if (pending.decrementAndGet() == 0) {
        for (context in sessions) {
          context.forgetSignInsOfSite(url)
          if (keeps) context.clearWebsiteDataForSite(url, EnumSet.allOf(WebsiteDataType::class.java), clearing.step())
        }
        done(true)
      }
    }
    for (context in sessions) {
      context.dropKeptPages(stopped)
      context.clearWebsiteDataForSite(url, EnumSet.of(WebsiteDataType.ServiceWorkers), stopped)
    }
  }

  // ---------------------------------------------------------------- quitting

  /** What Settings › When Summit quits says, and the sites kept signed in, which keep their cookies and data. */
  private class QuitWork(json: JSONObject) {
    val choices = strings(json.getJSONArray("choices"))
    val kept = strings(json.getJSONArray("kept"))

    private fun strings(list: JSONArray) = (0 until list.length()).map { list.getString(it) }.toSet()
  }

  /** The last run's cookies and site data, which go when Summit quits, are still there. */
  internal var clearingQuit = false
    private set

  /** Unfinished clearings of the last run that this start still does. */
  private var unfinished = 0

  /** No ordinary page loads yet. */
  internal val clearing get() = clearingQuit || unfinished > 0

  private fun cleared() {
    if (!clearingQuit) return
    clearingQuit = false
    Log.i(TAG, "the last run's cookies and site data are gone")
    // Also when the engine answers at once, while the browser is still being made.
    handler.post { browser.loadWaiting() }
  }

  /** What the last run was to clear is still being cleared: it stays noted when Summit quits meanwhile. */
  private var leftOver = false

  /**
   * Clears what Settings › When Summit quits says (#529, #328 on air/OS): from the page menu's Quit (offered while
   * something is to be cleared, as Firefox for Android's "Delete browsing data on quit" and Brave's "Clear data on
   * exit" do); [quitWithTask] is for a removal from the recent apps. done: once the engine finished, or after ten
   * seconds. What it had not cleared then stays noted and is cleared at the next start.
   */
  private fun clearOnQuit(done: () -> Unit) {
    val work = QuitWork(JSONObject(PrivacyNative.quitWork()))
    if (work.choices.isEmpty()) return done()
    var finished = false
    val whole = !leftOver
    clearOwn(work)
    clearChosen(work) { cleared ->
      if (finished) return@clearChosen
      finished = true
      // The engine's processes can end first (Android ends them with a removed task): then the next start clears.
      if (cleared && whole) PrivacyNative.quitNoteEnd()
      Log.i(TAG, if (cleared) "cleared what quitting clears" else "website data is cleared at the next start")
      done()
    }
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
    browser.pageWatch.interrupt()
    browser.saveSession(wait = true)
    save()
    // Not again for the task's removal.
    QuitWatch.update(appContext, false)
    // Gone from the screen and the recent apps at once; the process ends when the engine finished clearing (that
    // takes seconds with a big cache).
    activity.finishAndRemoveTask()
    clearOnQuit { endWhenCleared(SystemClock.uptimeMillis() + QUIT_WAITS_MS) }
  }

  /** What was asked for just before gets a moment. What is left then is the next start's. */
  private fun endWhenCleared(until: Long) {
    handler.postDelayed({
      if (clearings.isEmpty() || SystemClock.uptimeMillis() >= until) android.os.Process.killProcess(android.os.Process.myPid())
      else endWhenCleared(until)
    }, 300)
  }

  /**
   * The task was removed from the recent apps. The engine's processes were ended before Android said so (and the engine
   * would still answer that it cleared): the next start clears their part. Android can leave this process running, and
   * Summit opened again soon would go on in it, with nothing cleared: so it ends here.
   */
  fun quitWithTask() {
    val work = QuitWork(JSONObject(PrivacyNative.quitWork()))
    if (work.choices.isEmpty() && clearings.isEmpty()) return
    browser.saveSession(wait = true)
    clearOwn(work)
    save()
    Log.i(TAG, "website data is cleared at the next start")
    android.os.Process.killProcess(android.os.Process.myPid())
  }

  /** History, form values and the downloads list, which are Summit's own. */
  private fun clearOwn(work: QuitWork) {
    if ("forms" in work.choices) PrivacyNative.forgetForms(0, Long.MAX_VALUE)
    if ("history" in work.choices) {
      PrivacyNative.forgetHistorySince(0, Long.MAX_VALUE)
      browser.clearTabLists()
      if (browser.tabs.isNotEmpty()) browser.saveSession()
      browser.searchSuggestions.stop(forget = true)
      browser.hardened.refreshFamiliarHosts()
      PrivacyReport.get(appContext).forgetSince(0)
      saveAndScrub("history", "0")
    }
    if ("downloads" in work.choices) browser.downloads.clearFinished()
  }

  /** done: whether the engine cleared all of its part. sitesDone: whether it cleared the cookies and site data. */
  private fun clearChosen(work: QuitWork, sitesDone: (Boolean) -> Unit = {}, done: (Boolean) -> Unit) {
    val history = "history" in work.choices
    // The cache, which can take seconds, apart from what a page could still send.
    val kinds = listOf(dataTypes("cookies" in work.choices, false), dataTypes(false, "cache" in work.choices)).filter { it.isNotEmpty() }
    // Since Last Visit's pages go with the cookies, the kept sites' stay.
    val cookies = "cookies" in work.choices
    if (cookies) SinceLastVisit.forgetSiteData(kept = work.kept.toList(), wait = true)
    val keptUrls = work.kept.map { "https://$it/" }.toSet()
    val pending = AtomicInteger(1)
    var whole = true
    fun finish() {
      if (pending.decrementAndGet() == 0) done(whole)
    }
    val sites = AtomicInteger(1)
    var sitesGone = true
    fun siteDone() {
      if (sites.decrementAndGet() > 0) return
      if (!sitesGone || !history && !cookies) return sitesDone(sitesGone)
      // Before a page loads that has data anew.
      pending.incrementAndGet()
      clearBounces(0) { cleared ->
        if (!cleared) whole = false
        sitesDone(true)
        finish()
      }
    }
    if (kinds.isNotEmpty() || history) for (context in browser.persistentContexts()) {
      if (history) context.clearFavicons()
      if (history || cookies) {
        pending.incrementAndGet()
        context.clearTrackingPreventionData { finish() }
      }
      for (types in kinds) {
        val ofSites = WebsiteDataType.Cookies in types
        pending.incrementAndGet()
        if (ofSites) sites.incrementAndGet()
        context.clearWebsiteDataExcept(types, keptUrls) { cleared ->
          if (cleared != true) whole = false
          if (ofSites) {
            if (cleared != true) sitesGone = false
            siteDone()
          }
          finish()
        }
      }
    }
    siteDone()
    finish()
  }

  /**
   * The start (#819): a last run that did not get to clear, as after a crash or a removal from the recent apps that
   * Summit was not told of, has it cleared now, before the restored tabs load.
   */
  private fun clearLeftOver() {
    val left = PrivacyNative.quitNoteBegin(noteFile(appContext).path).ifEmpty { return }
    if (taskRestored && endedByAndroid()) return PrivacyNative.quitNoteCleared()
    Log.i(TAG, "clearing what the last run was to clear when it quit")
    leftOver = true
    val work = QuitWork(JSONObject(left))
    val test = clearingTest()
    if ("cookies" in work.choices && "nohold" !in test) {
      clearingQuit = true
      handler.postDelayed({ if (clearing) browser.sayWaiting() }, CLEARING_SAID_MS)
    }
    clearOwn(work)
    when {
      "never" in test -> Unit
      "delay" in test -> handler.postDelayed({ clearAtStart(work) }, test.filter { it.isDigit() }.toLongOrNull() ?: 3000)
      else -> clearAtStart(work)
    }
  }

  /** What was asked for in the last run and is not all gone: before the restored tabs load too. */
  private fun clearUnfinished() {
    val noted = JSONObject(PrivacyNative.clearingsBegin(clearingsFile(appContext).path))
    if (noted.getBoolean("givenUp")) handler.postDelayed({
      browser.toast("Some website data you asked Summit to clear is still there. To try once more, open Settings and clear it there.",
        android.widget.Toast.LENGTH_LONG)
    }, 2000)
    val left = noted.getJSONArray("left")
    if (left.length() == 0) return
    Log.i(TAG, "clearing what the last run did not finish")
    unfinished = left.length()
    handler.postDelayed({ if (clearing) browser.sayWaiting() }, CLEARING_SAID_MS)
    val done = {
      unfinished--
      if (!clearing) handler.post { browser.loadWaiting() }
    }
    // Once the tabs are there, whose lists may lead to what goes.
    handler.post {
      for (i in 0 until left.length()) {
        val item = left.getJSONObject(i)
        val number = item.getLong("number")
        val kinds = item.getJSONArray("kinds").let { all -> (0 until all.length()).map { all.getString(it) }.toSet() }
        when {
          item.getBoolean("forget") && item.getJSONArray("sites").length() == 1 -> forget(number, item.getJSONArray("sites").getString(0), done)
          !item.getBoolean("forget") && Choices.KINDS.containsAll(kinds) ->
            clear(number, item.getLong("since"), item.getLong("until"), Choices.of(kinds), item.getJSONArray("visited").toString(), done)
          // Another version's: not known what it would clear.
          else -> {
            PrivacyNative.clearingFinished(number)
            done()
          }
        }
      }
    }
  }

  private fun clearAtStart(work: QuitWork, tries: Int = 3) {
    clearChosen(work, sitesDone = { gone ->
      when {
        gone -> cleared()
        tries > 1 -> handler.postDelayed({ clearAtStart(work, tries - 1) }, 1000)
        else -> browser.sayWaiting()
      }
    }) { cleared ->
      if (!cleared) return@clearChosen
      leftOver = false
      PrivacyNative.quitNoteCleared()
    }
  }

  /** Debug builds: "delay8000" clears eight seconds late, "never" not at all, "nohold" lets the pages load at once. */
  private fun clearingTest(): String {
    if (!works.airos.summit.BuildConfig.DEBUG) return ""
    return runCatching { ProcessBuilder("getprop", "debug.summit.clearing").start().inputStream.bufferedReader().readText().trim() }.getOrDefault("")
  }

  /**
   * Android ends an app in the background when it needs the memory, and brings its task back when the person returns:
   * that is no quit. A crash, a forced stop and an update are.
   */
  private fun endedByAndroid(): Boolean {
    val activities = appContext.getSystemService(android.app.ActivityManager::class.java)
    val last = runCatching { activities.getHistoricalProcessExitReasons(null, 0, 0) }.getOrNull()
      ?.firstOrNull { it.processName == appContext.packageName } ?: return true
    return when (last.reason) {
      ApplicationExitInfo.REASON_LOW_MEMORY, ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE, ApplicationExitInfo.REASON_FREEZER,
      ApplicationExitInfo.REASON_DEPENDENCY_DIED, ApplicationExitInfo.REASON_PERMISSION_CHANGE, ApplicationExitInfo.REASON_OTHER,
      ApplicationExitInfo.REASON_UNKNOWN -> true
      // How an Android that cannot tell reports the end for memory.
      ApplicationExitInfo.REASON_SIGNALED -> !android.app.ActivityManager.isLowMemoryKillReportSupported()
      else -> false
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
    tab.byForgetting.used()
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
    val offTheRecord = OffTheRecord.get(browser, appContext)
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
    httpsOnlyAddress(tab, target)?.let {
      // A form is not sent over http, and not to another address either: the page asks. So it does where https leads back
      // to http again and again.
      if (method != "GET" || !PrivacyNative.httpsOnlyAnother(tab.id, it)) {
        tab.httpsOnlyUrl = ""
        // After this navigation is turned down, as below.
        handler.post { if (tab.page === page) offerHttp(tab, url, url) }
        return true
      }
      target = it
    }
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
    PrivacyNative.httpsOnlyReset(tab.id)
    httpsOnlyAddress(tab, target)?.let {
      PrivacyNative.httpsOnlyAnother(tab.id, it)
      target = it
    }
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
    val wait = SummitCore.scheduledConnectionWait()
    if (wait > 0) {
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
   * HTTPS-Only (#343, Settings or the site's shield, always in Tor tabs): the https address a main-frame navigation to
   * the http address url goes to instead, or null. The tab remembers it: if it fails, the HTTPS-Only page offers the http page.
   */
  fun httpsOnlyAddress(tab: Tab, url: String): String? {
    val secure = PrivacyNative.httpsOnlyAddress(url, tab.private, tab.kind).ifEmpty { return null }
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
    offerHttp(tab, url, "http://" + url.removePrefix("https://"))
    return true
  }

  /** The HTTPS-Only page at [address], which offers the page at [http]. */
  private fun offerHttp(tab: Tab, address: String, http: String) {
    val text = JSONObject(PrivacyNative.describeHttpsOnly(http))
    PrivacyNative.httpsOnlyReset(tab.id)
    tab.httpsOnlyHttpUrl = http
    tab.page?.let {
      ErrorPage.show(tab, it, address, text.optString("title"), text.optString("explanation"), "Continue to the http Page" to "summit-https:continue")
    }
    tab.loading = false
  }

  /** The HTTPS-Only page's button: the http page loads, until Summit closes; in a private or Tor tab, until the last one closes. */
  fun httpsPageAction(tab: Tab) {
    val http = tab.httpsOnlyHttpUrl.ifEmpty { return }
    tab.httpsOnlyHttpUrl = ""
    PrivacyNative.allowHttp(http, tab.kind)
    // After this navigation is turned down: a load started inside its decision was cancelled with it.
    handler.post { tab.page?.loadUrl(http) }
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
