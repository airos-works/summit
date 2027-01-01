package works.airos.summit.core

import org.json.JSONArray
import org.json.JSONObject

/**
 * Summit's shared core (src/core), the same C++ air/OS's Summit is built from,
 * through libsummit's JNI bridge (android/app/src/main/cpp/SummitCoreJni.cpp).
 * The profile lives in native memory; call [save] to write profile.json.
 */
object SummitCore {
  init {
    System.loadLibrary("summit")
  }

  /** [text] (UTF-8) in the encoding a bookmark keyword asks for, null when it has none of the name or a character is missing in it. */
  @JvmStatic fun inCharset(text: ByteArray, charset: ByteArray): ByteArray? = runCatching {
    val encoded = java.nio.charset.Charset.forName(String(charset)).newEncoder().encode(java.nio.CharBuffer.wrap(String(text)))
    ByteArray(encoded.remaining()).also { encoded.get(it) }
  }.getOrNull()

  @JvmStatic external fun browserProfiles(directory: String, add: ByteArray): String
  @JvmStatic external fun beginDeletingProfile(directory: String, id: String): String
  @JvmStatic external fun eraseProfile(directory: String, id: String, folders: Array<String>, keysGone: Boolean): Boolean
  /** Opens <directory>/profile.json, restoring a backup when it is damaged. */
  @JvmStatic external fun open(directory: String, syncHelper: String, containers: String): String
  @JvmStatic external fun syncTick(): Int
  @JvmStatic external fun savedSignIns(): String?
  @JvmStatic external fun forgetSignIn(handle: Long): Boolean
  @JvmStatic external fun mediaControls(): String
  @JvmStatic external fun systemMediaControls(): String
  @JvmStatic external fun detailScript(passwords: Boolean): ByteArray
  @JvmStatic external fun offerDetails(url: ByteArray, secure: Boolean, passwords: Boolean, body: ByteArray): String?
  @JvmStatic external fun answerDetails(id: Long, choice: Int, url: ByteArray, secure: Boolean): String?
  @JvmStatic external fun syncAuthorization(): String?
  @JvmStatic external fun syncResume()
  @JvmStatic external fun syncPage(reset: Boolean): String?
  @JvmStatic external fun syncPress(revision: Long, index: Int, values: Array<ByteArray>, confirmed: Boolean): Boolean
  /** Queues a snapshot. Wait for disk and report write errors at durability boundaries. */
  @JvmStatic external fun save(wait: Boolean = false): String
  /** tabs: [{"url", "title", "name", "icon", "state"}]. */
  @JvmStatic external fun recordClosedTab(tabs: String, index: Int)
  @JvmStatic external fun recordClosedWindow(tabs: String)
  @JvmStatic external fun recentlyClosed(limit: Int): String
  /** The session as chrome.sessions has it, and "names" for each of its tabs ({"name", "icon"}), not for extensions. */
  @JvmStatic external fun closedSessions(): String
  @JvmStatic external fun takeClosedSession(id: String): String
  @JvmStatic external fun updateTabHighlight(members: LongArray, active: Long, target: Long, highlight: Boolean,
    activateHighlight: Boolean, keepLast: Boolean): LongArray
  /** Where the bundled !bang list is (assets/bangs, #624): read when a bang is first typed. */
  @JvmStatic external fun useAssets(assets: android.content.res.AssetManager)
  @JvmStatic external fun resolveAddress(input: String, privateMode: Boolean, container: Int): String
  @JvmStatic external fun isExtensionPageURL(url: String): Boolean
  @JvmStatic external fun resolveExternalAddress(input: String): String
  @JvmStatic external fun addressToTryAgain(asked: String, failed: String): String
  @JvmStatic external fun secureHostText(url: String, demands: Boolean): String
  @JvmStatic external fun webActionURL(text: String): String
  @JvmStatic external fun previewTarget(link: String, from: Long, selected: Long, current: Long, canShare: Boolean): String
  @JvmStatic external fun finishPreview(source: Long, current: Long, requested: Long, keep: Boolean): Long
  @JvmStatic external fun searchOnce(id: String, text: String, privateMode: Boolean): String
  @JvmStatic external fun stepRecentTab(order: LongArray, eligible: LongArray, current: Long, reverse: Boolean): Long
  @JvmStatic external fun matchAddress(typed: String, limit: Int, complete: Boolean, tabs: String, privateMode: Boolean,
    tor: Boolean, supported: String, page: Boolean, site: Boolean, container: Int): String
  @JvmStatic external fun visit(url: String, title: String, container: Int): Long
  @JvmStatic external fun setVisitTitle(url: String, time: Long, title: String, container: Int)
  @JvmStatic external fun hasOwnHistory(container: Int): Boolean
  @JvmStatic external fun setOwnHistory(container: Int, on: Boolean, merge: Boolean): String
  @JvmStatic external fun history(limit: Int, source: Int): String
  @JvmStatic external fun readerLook(): String
  @JvmStatic external fun setReaderLook(look: String): String
  @JvmStatic external fun withReaderLook(html: String): String
  @JvmStatic external fun removeHistory(url: String, container: Int)
  @JvmStatic external fun clearOwnHistory(container: Int, since: Long)
  /** Called by the profile's writer, on its thread: why saving fails, once, and "" when it works again (#837). */
  @JvmStatic fun savingTrouble(reason: String) {
    android.os.Handler(android.os.Looper.getMainLooper()).post { works.airos.summit.browser.Browser.instanceOrNull()?.savingTrouble(reason) }
  }
  /** The first word of a list of sites that is none, as a sentence (#839), or "". */
  @JvmStatic external fun siteListProblem(sites: String): String
  /** core/NetworkSettings' ProxyToOfferForHttps (#875). */
  @JvmStatic external fun proxyToOfferForHttps(): String
  @JvmStatic external fun isBookmarked(url: String): Boolean
  @JvmStatic external fun toggleBookmark(url: String, title: String): Boolean

  /** The labels of a site's own user agents and web font choices (#639). */
  @JvmStatic external fun siteChoices(): String
  /** The user agent chosen for url's site, or null. */
  @JvmStatic external fun siteUserAgent(url: String): String?
  /** Reader view's scripts (#639, browser/Reader.kt). */
  @JvmStatic external fun readerProbe(library: String): String
  @JvmStatic external fun readerExtraction(readability: String, purify: String, extract: String): String
  /** Copy as Markdown (#644): "[title](url)", escaped. */
  @JvmStatic external fun markdownLink(title: String, url: String, originalURL: String): String
  /** url with a text directive (Copy Link with Highlight), or null for one that is not a directive. */
  @JvmStatic external fun linkWithTextDirective(url: String, directive: String): String?

  // Extensions' chrome.history and chrome.bookmarks (core/ExtensionBrowserData, as on air/OS).
  @JvmStatic external fun browserData(kind: String, method: String, arguments: String): String
  @JvmStatic external fun bookmarkChanges(): String
  @JvmStatic external fun historyItem(url: String): String
  @JvmStatic external fun extensionSearch(method: String, arguments: String): String
  @JvmStatic external fun detectLanguage(text: String): String
  @JvmStatic external fun bookmarks(): String
  @JvmStatic external fun readingList(): String
  @JvmStatic external fun addToReadingList(url: String, title: String)
  @JvmStatic external fun session(): String
  @JvmStatic external fun sidebar(): String
  @JvmStatic external fun editSidebar(request: ByteArray): String
  @JvmStatic external fun sidebarLocation(): String
  @JvmStatic external fun importSidebar(path: String, shown: String, previewId: Long, asOpen: Boolean): String
  @JvmStatic external fun discardSidebar(previewId: Long)
  @JvmStatic external fun undoSidebar()
  @JvmStatic external fun setSession(session: String)
  @JvmStatic external fun webRTCPolicy(privateTab: Boolean): Int
  @JvmStatic external fun extensionPrivacy(regular: String, incognito: String): String
  @JvmStatic external fun setting(key: String): String
  /** Memory Saver (#735): the ids of the tabs to unload now, and the setting's choices on this device. */
  @JvmStatic external fun memorySaverTabs(tabs: String, now: Long, used: Long, ram: Long, most: Int, shortage: Long, severe: Boolean): String
  @JvmStatic external fun memorySaverModes(ram: Long, most: Int): String
  /** Answers true when the person changed a field of the page. */
  @JvmStatic external fun editedFormScript(): String
  @JvmStatic external fun forgetExtensionSearchEngine(identifier: String): Boolean
  @JvmStatic external fun setSetting(key: String, value: String): Boolean
  /** Page zoom, kept for each site; 1 is 100 %. */
  @JvmStatic external fun pageZoom(url: String): Double
  @JvmStatic external fun setPageZoom(url: String, zoom: Double)
  @JvmStatic external fun nextZoom(zoom: Double, direction: Int): Double
  @JvmStatic external fun zoomLabel(zoom: Double): String
  @JvmStatic external fun compatibilitySites(): String
  /** The body of an async function for [org.wpewebkit.wpeview.WebPage.callAsyncJavascriptInWorld]; see src/core/ScriptTask.h. */
  @JvmStatic external fun scriptInOwnTask(statements: String, expression: String): String
  @JvmStatic external fun translationTarget(locale: String, privateTab: Boolean, manual: Boolean): String
  @JvmStatic external fun pageTranslation(text: ByteArray, address: String, language: String, registry: String): String
  @JvmStatic external fun neverTranslate(url: String, never: Boolean)
  @JvmStatic external fun searchEngines(): String
  /** Summit's own connections (#625): {"enabled", "notice", "list"}; their switches ("" the master one) and the answer to the notice. */
  @JvmStatic external fun ownConnections(updates: Boolean): String
  @JvmStatic external fun setOwnConnection(id: String, on: Boolean)
  @JvmStatic external fun answerOwnConnections(allow: Boolean)
  /** "" when Summit may make the connection, or why not. */
  @JvmStatic external fun ownConnectionOff(id: String): String
  /** While all open tabs are Tor tabs, scheduled requests wait (#831): the seconds until they look again, 0 when they need not. */
  @JvmStatic external fun setOnlyTorTabs(only: Boolean)
  @JvmStatic external fun scheduledConnectionWait(): Long
  @JvmStatic external fun userAgentPresets(): String
  @JvmStatic external fun backgroundUserAgent(): String
  @JvmStatic external fun updateCheckDelaySeconds(first: Boolean): Int
  /** Signed latest-android release for this ABI. Blocks on HTTPS. */
  @JvmStatic external fun androidUpdate(): String?
  @JvmStatic external fun cancelAndroidDownload(cancel: Boolean)
  @JvmStatic external fun downloadAndroidUpdate(name: String, sha256: String, path: String): Boolean
  @JvmStatic external fun mobileUserAgent(): String
  @JvmStatic external fun shortAddress(url: String): String
  @JvmStatic external fun displayAddress(url: String): String
  @JvmStatic external fun hostForRoom(authority: String, fits: java.util.function.Predicate<String>): String
  @JvmStatic external fun riskyToOpen(name: String): Boolean
  /** Settings › Proxy (#484): {"mode": "system" | "none" | "manual", "http", "https", "socks", "bypass"}. */
  @JvmStatic external fun proxyForLoad(private: Boolean, url: String): String
  @JvmStatic external fun proxySettings(): String
  @JvmStatic external fun setPrivateProxy(server: String): String
  /** "" or why the settings were refused. */
  @JvmStatic external fun setProxySettings(settings: String): String
  /** Settings › Secure DNS (#484): {"mode", "provider", "nextDNSId", "customURL", "providers", "inUse"}. */
  @JvmStatic external fun secureDnsSettings(nameServersJson: String): String
  /** "" or why the settings were refused. */
  @JvmStatic external fun setSecureDnsSettings(settings: String): String
  /**
   * Gives a network session (WebContext's handle) the profile's network settings. forProcess: also as those of the
   * network process, whose secure DNS is one for all sessions.
   */
  @JvmStatic external fun applyNetworkSettings(session: Long, isPrivate: Boolean, forProcess: Boolean, nameServersJson: String,
                                              ctLogList: String, roots: String, vpnZone: String): Boolean
  /**
   * What the ordinary and the private tabs' sessions have now, for Summit's own requests: the proxies as
   * ExtensionsNative.applyProxy takes them (null: not known yet, requests wait), the one without an extension, and the
   * network's name servers.
   */
  @JvmStatic external fun setRequestNetwork(ordinary: String?, privateTabs: String?, withoutExtension: String,
                                             nameServersJson: String)
  /** The person's answer to a proxy that asks for a name and password: kept in memory for Summit's own requests. */
  @JvmStatic external fun proxySignedIn(private: Boolean, host: String, port: Int, user: ByteArray, password: ByteArray)
  @JvmStatic external fun forgetPrivateProxySignIns()
  /** A language file (TranslationFiles), checked; blocks for the network. */
  @JvmStatic external fun downloadTranslationFile(url: String, size: Long, sha256: String, path: String, private: Boolean): Boolean
  @JvmStatic external fun cancelTranslationDownload(cancel: Boolean)
  @JvmStatic external fun exitTimeZone(country: String, latitude: Double, longitude: Double): String
  /** "allow", "deny" or "" for a permission (notifications, geolocation, camera, microphone, ...) and an origin. */
  @JvmStatic external fun sitePermission(permission: String, origin: String): String
  @JvmStatic external fun setSitePermission(permission: String, origin: String, answer: String): Boolean
  @JvmStatic external fun sitePermissions(): String
  @JvmStatic external fun describeLoadFailure(kind: String, url: String, description: String): String
  // Fingerprinting protection (core/Fingerprinting, #350): the engine's choices [[site, value]], a site's switch
  // ({"site", "value"}) and the sites it is off for.
  @JvmStatic external fun fingerprintingPolicies(): String
  @JvmStatic external fun setFingerprintingSiteOff(url: String, off: Boolean): String
  @JvmStatic external fun fingerprintingSitesOff(): String
  // The shields (#319, #346): a site's choices, a change to them ({"site", "policies"} for the engine), and every
  // site's policies at start ([[site, policy, state]]).
  @JvmStatic external fun shieldChoices(url: String): String
  @JvmStatic external fun changeShield(url: String, permission: String, state: Int): String
  @JvmStatic external fun shieldPolicies(): String
  @JvmStatic external fun familiarHosts(): String
  @JvmStatic external fun shieldSites(): String

  data class Resolved(val url: String, val search: Boolean, val error: String, val terms: String = "",
    /** For a name typed without a scheme, its http address (#1016), and whether the history knows the host with https. */
    val http: String = "", val secure: Boolean = false)
  data class Page(val url: String, val title: String, val visited: Long = 0, val bookmark: Boolean = false,
    val tabID: Long = 0, val label: String = "",
    /** A browser command's id, or "=" for a calculation (AddressCommands); Enter runs the [preferred] row. */
    val command: String = "", val preferred: Boolean = false,
    /** The site of a typed e-mail address (#722). */
    val site: Boolean = false,
    /** The search engine's (#825); [label] says which. */
    val search: Boolean = false, val container: Int = 0)
  /** A !bang being typed ("!g" offers "!gh"): [fill] is the text with it in place. */
  data class Bang(val trigger: String, val name: String, val host: String, val fill: String)
  /** [go] names the address or search shown for Enter. A preferred page or command takes its place. */
  data class Matches(val fillText: String, val fillUrl: String, val pages: List<Page>, val engines: List<Choice>,
    val engine: String, val go: Pair<String, String>?, val bangs: List<Bang>, val late: Int)
  data class Choice(val id: String, val name: String)
  /** A bookmark (url) or a folder (children, url empty). */
  data class BookmarkItem(val id: Long, val title: String, val url: String, val children: List<BookmarkItem> = emptyList()) {
    val folder get() = url.isEmpty()
    /** Every bookmark in it, at any depth. */
    fun pages(): List<BookmarkItem> = children.flatMap { if (it.folder) it.pages() else listOf(it) }
  }

  /** Typed text's address; [privateMode] searches with private tabs' engine. */
  fun resolve(input: String, privateMode: Boolean = false, container: Int = 0): Resolved {
    val o = JSONObject(resolveAddress(input, privateMode, container))
    return Resolved(o.optString("url"), o.optBoolean("search"), o.optString("error"), o.optString("terms"), o.optString("http"), o.optBoolean("secure"))
  }

  /** An address another app gave (#478): an http(s) address or a search, never a file, extension or summit: page. */
  fun resolveExternal(input: String): Resolved {
    val o = JSONObject(resolveExternalAddress(input))
    return Resolved(o.optString("url"), o.optBoolean("search"), o.optString("error"), "", o.optString("http"), o.optBoolean("secure"))
  }

  fun match(typed: String, limit: Int = 8, complete: Boolean = true, tabs: String = "[]",
    privateMode: Boolean = false, tor: Boolean = false, supported: String = "{}", page: Boolean = false, site: Boolean = false, container: Int = 0): Matches {
    val o = JSONObject(matchAddress(typed, limit, complete, tabs, privateMode, tor, supported, page, site, container))
    val fill = o.getJSONObject("fill")
    val engine = o.optString("engine")
    val go = o.optJSONObject("bang")?.let {
      it.getString("name") to (it.getString("terms").takeIf(String::isNotEmpty)?.let { terms -> "Search $engine · $terms" }
        ?: ("Bang · " + it.getString("address")))
    } ?: when {
      o.has("go") -> "Go to " + o.getString("go") to ""
      o.has("search") -> typed to "Search " + o.getString("search")
      else -> null
    }
    val bangs = o.getJSONArray("bangs")
    return Matches(fill.optString("text"), fill.optString("url"), pages(o.getJSONArray("pages")), choices(o.getJSONArray("engines")),
      engine, go, (0 until bangs.length()).map { bangs.getJSONObject(it) }.map {
        Bang(it.getString("trigger"), it.getString("name"), it.getString("host"), it.getString("fill")) }, o.optInt("late", o.getJSONArray("pages").length()))
  }

  fun historyPages(limit: Int, source: Int): List<Page> = pages(JSONArray(history(limit, source)))

  fun readingListPages(): List<Page> = pages(JSONArray(readingList()))

  fun engines(): List<Choice> = choices(JSONArray(searchEngines()))

  fun flag(key: String): Boolean = setting(key) == "true"

  /** A number setting ("verticalTabsWidth", "minimumFontSize"); 0 when unset or unknown. */
  fun number(key: String): Int = setting(key).toIntOrNull() ?: 0

  /** The Bookmarks Bar and Other Bookmarks with all in them (folders keep their children; no separators). */
  fun bookmarkFolders(): List<BookmarkItem> {
    fun item(node: JSONObject): BookmarkItem? = when {
      node.has("children") -> {
        val children = node.getJSONArray("children")
        BookmarkItem(node.optLong("id"), node.optString("title"), "",
          (0 until children.length()).mapNotNull { item(children.getJSONObject(it)) })
      }
      node.has("url") -> BookmarkItem(node.optLong("id"), node.optString("title"), node.getString("url"))
      else -> null // a separator
    }
    val tree = JSONObject(bookmarks())
    return listOfNotNull(item(tree.getJSONObject("bar")), item(tree.getJSONObject("other")))
  }

  /** The folders from the outermost to the item of that id, itself included; empty when there is none. */
  fun bookmarkPath(items: List<BookmarkItem>, id: Long): List<BookmarkItem> {
    for (item in items) {
      if (item.id == id) return listOf(item)
      val rest = bookmarkPath(item.children, id)
      if (rest.isNotEmpty()) return listOf(item) + rest
    }
    return emptyList()
  }

  fun findBookmark(id: Long): BookmarkItem? = bookmarkPath(bookmarkFolders(), id).lastOrNull()

  /** The Bookmarks Bar folder's items, as the desktop's bar shows them. */
  fun barBookmarks(): List<BookmarkItem> = bookmarkFolders().first().children

  private fun choices(array: JSONArray) =
    (0 until array.length()).map { array.getJSONObject(it) }.map { Choice(it.getString("id"), it.getString("name")) }

  private fun pages(array: JSONArray): List<Page> = (0 until array.length()).map {
    val p = array.getJSONObject(it)
    Page(p.optString("url"), p.optString("title"), p.optLong("visited"), p.optBoolean("bookmark"),
      p.optLong("tabID"), p.optString("label"), command = p.optString("command"), preferred = p.optBoolean("preferred"),
      site = p.optBoolean("site"), search = p.optBoolean("search"), container = p.optInt("container"))
  }
}
