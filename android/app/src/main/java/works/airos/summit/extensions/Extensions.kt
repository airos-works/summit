package works.airos.summit.extensions

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.os.Handler
import android.os.SystemClock
import android.os.Looper
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WebPage
import org.wpewebkit.wpeview.WebPageChromeClient
import org.wpewebkit.wpeview.WebsiteDataType
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Profiles
import works.airos.summit.browser.Tab
import works.airos.summit.browser.VpnTimeZone
import works.airos.summit.core.SummitCore
import java.io.File

/** The engine's WebExtensions API and the shared catalog (SummitExtensionsJni.cpp). */
object ExtensionsNative {
  init {
    System.loadLibrary("summit")
  }

  @JvmStatic external fun initialize(session: Long, storage: String, catalogDirectory: String): Boolean
  @JvmStatic external fun request(json: String): String
  @JvmStatic external fun pageId(webView: Long): Long
  @JvmStatic external fun attachPrivateSession(session: Long)
  @JvmStatic external fun setPrivateAccess(identifier: String, allowed: Boolean): String
  @JvmStatic external fun catalog(): String
  @JvmStatic external fun stage(source: String): String
  @JvmStatic external fun installStaged(entry: String): String
  @JvmStatic external fun discardStaged()
  @JvmStatic external fun forget(identifier: String): String
  @JvmStatic external fun packageOf(identifier: String): String
  @JvmStatic external fun removePackage(pkg: String): String
  @JvmStatic external fun startupURL(manifest: String): String
  @JvmStatic external fun mayHaveBlockingRules(permissions: String): Boolean
  @JvmStatic external fun blockingSoonText(names: String, delay: Int): String
  @JvmStatic external fun pagesWaitForRules(sinceStart: Long, sinceLoaded: Long, compiling: Int): Boolean
  @JvmStatic external fun rulesTurn(last: Long, now: Long): Long
  @JvmStatic external fun blockingDelay(sinceStart: Long, sinceLoaded: Long, compiling: Int): Int
  @JvmStatic external fun blockingNoticeAfter(): Long
  @JvmStatic external fun blockingFaultText(names: String, faults: String, earlier: BooleanArray): String
  @JvmStatic external fun blockingFaultReason(fault: String, earlier: Boolean): String
  @JvmStatic external fun isStartupPage(url: String, startupURL: String): Boolean
  @JvmStatic external fun mayOverrideStartup(): Boolean
  @JvmStatic external fun updateSearchProvider(identifier: String, manifest: String, baseURL: String): String
  @JvmStatic external fun identity(manifest: String, localIdentity: String, verifiedCRX: String): String
  @JvmStatic external fun packageProblem(store: String, identity: String, verifiedCRX: String, packagePath: String,
    xpiSignature: String, xpiSigner: String, xpiError: String, storeSignatureRequired: Boolean): String
  @JvmStatic external fun storeItem(url: String): String
  @JvmStatic external fun storeItemName(title: String): String
  @JvmStatic external fun storeOfferScript(offer: String): String
  @JvmStatic external fun storeTitleShowsExtension(title: String): Boolean
  @JvmStatic external fun parseStoreOfferLink(url: String): String
  @JvmStatic external fun resolveFirefoxItem(url: String): String
  @JvmStatic external fun downloadStoreItem(url: String, temporaryDirectory: String): String
  @JvmStatic external fun cancelStoreDownload()
  @JvmStatic external fun setPageZoom(webView: Long, zoom: Double): Boolean
  @JvmStatic external fun applyProxy(session: Long, value: String, unknown: Boolean, privateTab: Boolean): String
  @JvmStatic external fun managementInfo(identifier: String, running: Boolean, baseURL: String): String
  @JvmStatic external fun permissionWarnings(identifier: String, manifest: String): String
  @JvmStatic external fun setEnabled(identifier: String, enabled: Boolean): String
  @JvmStatic external fun setUninstallURL(identifier: String, url: String): String
  @JvmStatic external fun themeFramePath(arguments: String): String
  @JvmStatic external fun packageFile(identifier: String, name: String): ByteArray?
  // Updates (#481): core/ExtensionUpdateCheck, as air/OS's ExtensionUpdater.
  @JvmStatic external fun updateSource(manifest: String, identity: String, verifiedCRX: String): String
  @JvmStatic external fun checkUpdate(identifier: String, temporaryDirectory: String): String
  @JvmStatic external fun compareVersions(a: String, b: String): Int
  @JvmStatic external fun discardUpdate(identifier: String)
  @JvmStatic external fun accessBeyond(identifier: String, permissions: String, origins: String, previousStartupURL: String, nextStartupURL: String): String
  @JvmStatic external fun updateGrants(identifier: String, permissions: String, origins: String, access: String): String
  @JvmStatic external fun replaceInstalled(identifier: String, entry: String): String
  @JvmStatic external fun modifyInstalled(identifier: String, changes: String): String
  @JvmStatic external fun siteAccessMode(requested: String, granted: String): String
  @JvmStatic external fun permissionText(permission: String): String
  @JvmStatic external fun displayText(text: String): String
  @JvmStatic external fun siteGrantPatterns(requested: String, host: String): String

  /** Engine events (JSON), on the main thread. */
  @JvmStatic fun onEvent(json: String) {
    // An exception would otherwise end silently in the engine's JNI call.
    try {
      Extensions.instance?.onEvent(JSONObject(json))
    } catch (e: Exception) {
      Log.e("Summit", "engine event ${json.take(200)}", e)
    }
  }
}

/**
 * Summit's WebExtensions on Android: the same engine implementation and the
 * same messages as air/OS's Summit (UIProcess/API/haiku/WebKitContext.h
 * documents them), with the app as the browser that answers them.
 */
class Extensions(private val context: Context, private val browser: Browser) {
  companion object {
    private const val TAG = "Summit"
    /** Out of the page's reach (#789): its own functions could otherwise read the links' token. */
    private const val STORE_OFFER_WORLD = "summit-store-offer"
    private const val BROWSER_TARGET = "1"
    private const val ACTION_TARGET = "2"
    // ExtensionActionPopupWPE.h: summitPopupShowWPE ('wxps'), summitPopupCloseWPE ('wxpc').
    private val POPUP_SHOW = fourCharCode("wxps")
    private val POPUP_CLOSE = fourCharCode("wxpc")
    // ExtensionActionPopupWPE.h: summitNotificationWPE ('wxno').
    private val NOTIFICATION = fourCharCode("wxno")
    private val CONTEXT_MENU_REFRESH = fourCharCode("wxcm")
    private fun fourCharCode(code: String): Long = code.fold(0L) { value, c -> (value shl 8) or c.code.toLong() }
    private const val REPLY_TARGET = "3"
    // Extensions' downloads (ExtensionActionPopupWPE.h: downloadsTargetWPE, summitDownloadOpenWPE 'wxdo').
    private const val DOWNLOADS_TARGET = "4"
    private val DOWNLOAD_OPEN = fourCharCode("wxdo")
    // permissions.request() (WebKitExtensionPermission.h).
    private const val PERMISSION_TARGET = "5"
    // downloads.cancel() of a page's download (summitDownloadCancelWPE), and proxy.settings changed
    // (summitProxyChangedWPE, to the browser target).
    private val DOWNLOAD_CANCEL = fourCharCode("wxdc")
    private val PROXY_CHANGED = fourCharCode("wxpx")
    private val PRIVACY_CHANGED = fourCharCode("wxpv")
    /** The engine keeps an extension's compiled blocking rules between starts: a list, and what describes it (#1072). */
    private const val KEPT_RULES = "DeclarativeNetRequestContentRuleList.data."
    private const val RULES_LOOK_MS = 50L
    private const val STARTUP_LOADS_AT_ONCE = 4
    private val everySite = setOf("<all_urls>", "*://*/*", "http://*/*", "https://*/*")
    // Regular and private tab lists have separate window IDs. Each popup has its own ID.
    const val WINDOW = 1L
    private const val PRIVATE_WINDOW = 2L
    private const val POPUP_WINDOWS = 1000L

    var instance: Extensions? = null
      private set
  }

  /** An installed extension, as the catalog records it, and whether it runs. */
  class Installed(val identifier: String, val name: String, val version: String, val path: String, val entry: JSONObject) {
    var autoUpdate by mutableStateOf(entry.optBoolean("autoUpdate", true))
    var allowPrivateBrowsing by mutableStateOf(entry.optBoolean("allowPrivateBrowsing"))
    var startupURL = ""
    var loaded by mutableStateOf(false)
    var error by mutableStateOf<String?>(null)
    /** Turned off (management.setEnabled): it stays installed and does not load. */
    var enabled by mutableStateOf(entry.optBoolean("enabled", true))
    /** Why its blocking rules are not in force (#1276); null when they are, or are still to come. */
    var blockingFault by mutableStateOf<BlockingFault?>(null)
    val blockingFaultReason get() = blockingFault?.takeIf { enabled && error == null }?.let { ExtensionsNative.blockingFaultReason(it.reason, it.earlierRulesApply) }.orEmpty()
    /** Its pages' address (chrome-extension://ID/ ...), once loaded. */
    var baseURL = ""
  }

  /** The engine's word for it ("too-many"), and whether earlier rules of the extension still block. */
  data class BlockingFault(val reason: String, val earlierRulesApply: Boolean)

  /** An extension's toolbar action (browser_action, action, page_action). */
  class Action(val extension: String, val name: String, val loadIdentifier: String, val hasPopup: Boolean, val badge: String)

  /** A package waiting for the person to approve its permissions. */
  class Pending(val token: String, val name: String, val version: String, val permissions: List<String>, val origins: List<String>,
    val details: JSONObject, val pkg: String, val order: Long, val androidNote: String = "") {
    val startupURL = ExtensionsNative.startupURL(details.string("manifest_json"))
  }

  /** An extension asks to remove one (management.uninstall, or uninstallSelf with showConfirmDialog). */
  class RemovalPrompt(val question: String, val answer: (remove: Boolean) -> Unit)

  class ToolbarTheme(val colors: Map<String, Int> = emptyMap(), val frame: Bitmap? = null)
  private var globalTheme by mutableStateOf(ToolbarTheme())
  private val windowThemes = mutableStateMapOf<Long, ToolbarTheme>()

  fun themeFor(tab: Tab?): ToolbarTheme {
    val window = tab?.windowTarget ?: WINDOW
    return if (tab?.isolated == true) globalTheme else windowThemes[window] ?: globalTheme
  }

  var removalPrompt by mutableStateOf<RemovalPrompt?>(null)

  val installed = mutableStateListOf<Installed>()
  val actions = mutableStateListOf<Action>()
  var pending by mutableStateOf<Pending?>(null)
    private set
  var status by mutableStateOf<String?>(null)

  private var ready = false
  private var nextRequest = 1L
  private val replies = HashMap<Long, (JSONObject) -> Unit>()
  private val handler = Handler(Looper.getMainLooper())
  // ---------------------------------------------------------------- chrome.idle

  private var lastActivityReport = 0L

  /**
   * The person touched the app or pressed a key: chrome.idle's "active". Reported at most every 5 s (the shortest
   * interval an extension can ask about is 15 s). Summit sees only its own input: while another app is used, Summit's
   * extensions see "idle", as they would on a computer whose browser is not used.
   */
  /** An extension's item of a long-press menu: a separator, a submenu (items) or an item to perform (token). */
  class MenuItem(val title: String, val separator: Boolean, val enabled: Boolean, val checkable: Boolean,
    val checked: Boolean, val token: Long, val items: List<MenuItem>, val icon: Bitmap?)

  /** The items of one extension in the long-press menu (menus / contextMenus). */
  class ExtensionMenu(val name: String, val items: List<MenuItem>)

  private fun menuIcon(encoded: String): Bitmap? {
    if (encoded.isEmpty()) return null
    val bytes = try {
      android.util.Base64.decode(encoded, android.util.Base64.DEFAULT)
    } catch (_: IllegalArgumentException) {
      return null
    }
    return BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
  }

  private fun parseMenuItems(array: org.json.JSONArray?): List<MenuItem> = buildList {
    if (array == null) return@buildList
    for (i in 0 until array.length()) {
      val o = array.optJSONObject(i) ?: continue
      add(MenuItem(o.optString("title"), o.optBoolean("separator"), o.optBoolean("enabled", true),
        o.optBoolean("checkable"), o.optBoolean("checked"), o.optLong("token"), parseMenuItems(o.optJSONArray("items")),
        menuIcon(o.optString("iconPNG"))))
    }
  }

  private fun parseMenus(array: org.json.JSONArray?): List<ExtensionMenu> = buildList {
    if (array == null) return@buildList
    for (i in 0 until array.length()) {
      val o = array.optJSONObject(i) ?: continue
      add(ExtensionMenu(o.optString("name"), parseMenuItems(o.optJSONArray("items"))))
    }
  }

  /** The extensions' items of the long-press menu that just opened (the engine made them as it opened). */
  fun contextMenuItems(): List<ExtensionMenu> {
    if (!ready) return emptyList()
    return parseMenus(call(JSONObject().put("op", "contextMenuItems")).optJSONArray("menus"))
  }

  /** The person chose an extension's item (menus.onClicked). */
  fun performContextMenuItem(token: Long) {
    if (ready && token > 0) call(JSONObject().put("op", "performContextMenuItem").put("token", token))
  }

  /** The long-press menu closed (menus.onHidden). */
  fun contextMenuClosed() {
    if (ready) call(JSONObject().put("op", "contextMenuClosed"))
  }

  fun noteUserActivity() {
    if (!ready) return
    val now = android.os.SystemClock.uptimeMillis()
    if (now - lastActivityReport < 5000) return
    lastActivityReport = now
    call(JSONObject().put("op", "userActivity"))
  }

  /** chrome.idle's "locked": the screen goes off; unlocking (or a screen without a lock coming on) is activity. */
  private fun watchScreenLock() {
    val receiver = object : android.content.BroadcastReceiver() {
      override fun onReceive(receiverContext: Context, intent: android.content.Intent) {
        val keyguard = receiverContext.getSystemService(android.app.KeyguardManager::class.java)
        val locked = when (intent.action) {
          android.content.Intent.ACTION_SCREEN_OFF -> true
          android.content.Intent.ACTION_SCREEN_ON -> keyguard?.isKeyguardLocked ?: false
          else -> false // ACTION_USER_PRESENT: unlocked
        }
        lastActivityReport = 0
        call(JSONObject().put("op", "userActivity").put("locked", locked))
      }
    }
    val filter = android.content.IntentFilter().apply {
      addAction(android.content.Intent.ACTION_SCREEN_OFF)
      addAction(android.content.Intent.ACTION_SCREEN_ON)
      addAction(android.content.Intent.ACTION_USER_PRESENT)
    }
    androidx.core.content.ContextCompat.registerReceiver(context.applicationContext, receiver, filter,
      androidx.core.content.ContextCompat.RECEIVER_NOT_EXPORTED)
  }

  private val notifications = ExtensionNotifications(context,
    clicked = { extension, notification, button ->
      val request = JSONObject().put("op", "notificationClicked").put("extension", extension).put("notification", notification)
      if (button != null) request.put("button", button)
      if (ready) call(request)
    },
    closed = { extension, notification ->
      if (ready) call(JSONObject().put("op", "notificationClosed").put("extension", extension).put("notification", notification)
        .put("byUser", true))
    },
    iconFile = { extension, path -> ExtensionsNative.packageFile(extension, path) })

  /** Starts extensions for the session; call before the first page is made with it. */
  fun start(sessionHandle: Long) {
    if (ready) return
    instance = this
    // Settings › Proxy until an extension sets one (#484).
    normalSession = sessionHandle
    applyProxy(sessionHandle, false)
    reapplyNetwork()
    val storage = File(Profiles.files(context), "extensions/storage").apply { mkdirs() }
    val catalog = File(Profiles.files(context), "extensions/catalog").apply { mkdirs() }
    ready = ExtensionsNative.initialize(sessionHandle, storage.absolutePath, catalog.absolutePath)
    if (!ready) return
    call(JSONObject().put("op", "askPermissions"))
    // Rules this engine refused are not tried again at each start (#1276). It comes with the app.
    val installedAt = runCatching { context.packageManager.getPackageInfo(context.packageName, 0).lastUpdateTime }.getOrDefault(0L)
    if (installedAt != 0L) call(JSONObject().put("op", "rulesVersion").put("version", "${works.airos.summit.BuildConfig.VERSION_NAME} $installedAt"))
    updateWebRTCPolicy()
    if (privateSession != 0L) ExtensionsNative.attachPrivateSession(privateSession)
    watchScreenLock()
    // Pages' own downloads in chrome.downloads, and downloads.setUiOptions.
    browser.downloads.onPageDownload = { event, item -> pageDownload(event, item) }
    browser.downloads.showToasts = { downloadUIHidden.isEmpty() }
    // Package copies that builds before November 29, 2026 staged in the cache directory, one per extension per
    // run, never removed: the engine stages under extensions/ExtensionStaging now and removes what earlier runs left.
    Thread {
      context.cacheDir.listFiles { file -> file.name.startsWith("WebKitPackage-") }?.forEach { it.deleteRecursively() }
    }.apply { priority = Thread.MIN_PRIORITY }.start()
    // Compatibility mode's sites (#628): no extension runs there.
    val compatible = JSONArray(SummitCore.compatibilitySites())
    for (i in 0 until compatible.length()) setOffForSite(compatible.getString(i), true)
    reloadCatalog()
    // The bookmarks as they are now; their later changes are reported.
    SummitCore.bookmarkChanges()
    // One turned off (management.setEnabled) stays installed and unloaded.
    val enabled = installed.filter { it.enabled }
    // One installed before Summit noted permissions: by the rules kept from the last run.
    for (extension in enabled) expectRules(extension, atStart = true, kept = File(storage, extension.identifier).list().orEmpty().any {
      it.startsWith(KEPT_RULES) && it.endsWith(".json")
    })
    // Those that block first: the first pages wait for them.
    startupQueue.addAll(enabled.sortedBy { it.identifier !in rulesPending })
    loadNextAtStartup()
    handler.postDelayed(updateTick, SummitCore.updateCheckDelaySeconds(true) * 1000L)
  }

  private fun reloadCatalog() {
    val list = JSONArray(ExtensionsNative.catalog())
    val previous = installed.associateBy { it.identifier }
    installed.clear()
    for (i in 0 until list.length()) {
      val e = list.getJSONObject(i)
      val id = e.optString("identifier")
      installed += previous[id] ?: Installed(id, e.optString("name"), e.optString("version"), e.optString("path"), e)
    }
  }

  private fun call(request: JSONObject, reply: ((JSONObject) -> Unit)? = null): JSONObject {
    if (reply != null) {
      val id = nextRequest++
      replies[id] = reply
      request.put("id", id.toString())
    }
    if (!tabsWanted && request.optString("op") == "load") {
      // Before the first extension runs it has to find every tab.
      tabsWanted = true
      syncTabs()
    }
    return JSONObject(ExtensionsNative.request(request.toString()))
  }

  /**
   * An extension runs, or did in this run of Summit: the tabs without a live page get placeholders to be found by.
   * Each is a page of the engine (1.3 ms of the main thread on a POCO C95 Pro), made at every start for each tab.
   */
  private var tabsWanted = false

  // ---------------------------------------------------------------- installing

  /**
   * Installs a package (.xpi, .crx or .zip, or a Safari extension's app as an .ipa or a zipped .app): prepared first,
   * then the person approves its permissions.
   */
  fun install(source: File) {
    if (!ready) {
      status = "Extensions are not available in this build"
      return
    }
    val staged = JSONObject(ExtensionsNative.stage(source.absolutePath))
    if (staged.optString("staged").isEmpty()) {
      status = "Could not read the package: ${staged.optString("error")}"
      return
    }
    status = "Checking ${source.name}…"
    prepareStaged(staged)
  }

  /**
   * A staged package (stage() or downloadStoreItem()) checked by the engine and
   * offered for approval. A store's package must be the item its page shows,
   * and a Chrome Web Store package must carry a valid CRX3 signature, as
   * air/OS's ExtensionInstaller requires.
   */
  private fun prepareStaged(staged: JSONObject) {
    val path = staged.optString("staged")
    val pkg = staged.optString("package")
    val order = staged.optLong("order")
    val expectedIdentity = staged.optString("expectedIdentity")
    val store = staged.optString("store")
    call(JSONObject().put("op", "prepare").put("path", path)) { reply ->
      fun refuse(message: String) {
        call(JSONObject().put("op", "discard").put("token", reply.string("token")))
        ExtensionsNative.discardStaged()
        status = message
      }
      if (reply.error() != 0) {
        ExtensionsNative.discardStaged()
        status = "Not a valid extension: ${reply.string("description").ifEmpty { "error ${reply.error()}" }}"
        return@call
      }
      val identity = ExtensionsNative.identity(reply.string("manifest_json"), "summit-$pkg", reply.string("verified_crx_id"))
      if (expectedIdentity.isNotEmpty() && identity != expectedIdentity) {
        refuse("The downloaded extension's identity does not match the selected store item.")
        return@call
      }
      // The store's signature for this identity, and Mozilla's for this add-on (core, as on air/OS, #443).
      val problem = ExtensionsNative.packageProblem(
        when (store) { "Chrome Web Store" -> "chrome"; "Firefox Add-ons" -> "firefox"; else -> "" },
        identity, reply.string("verified_crx_id"), path,
        reply.string("xpi_signature"), reply.string("xpi_signer"), reply.string("xpi_signature_error"),
        // Outside extension developer mode only the stores' signed packages install (#443).
        !SummitCore.flag("extensionDeveloperMode"))
      if (problem.isNotEmpty()) {
        refuse(problem.replace("Preferences › Developer", "Settings › Developer"))
        return@call
      }
      status = null
      pending = Pending(reply.string("token"), reply.string("name"), reply.string("version"),
        // File access is the person's choice per extension (as on air/OS), not part of adding it.
        reply.strings("permission"), reply.strings("origin").filterNot { it.startsWith("file:") }, reply, pkg, order,
        androidNote(reply.string("manifest_json")))
    }
  }

  fun approve(allow: Boolean) {
    val p = pending ?: return
    pending = null
    if (!allow) {
      call(JSONObject().put("op", "discard").put("token", p.token))
      ExtensionsNative.discardStaged()
      return
    }
    // The identity and installation as air/OS's installer gives them.
    val identifier = ExtensionsNative.identity(p.details.string("manifest_json"), "summit-${p.pkg}", p.details.string("verified_crx_id"))
    if (installed.any { it.identifier == identifier }) {
      call(JSONObject().put("op", "discard").put("token", p.token))
      ExtensionsNative.discardStaged()
      status = "${p.name} is already added"
      return
    }
    val load = JSONObject().put("op", "load").put("token", p.token).put("purpose", "approved")
      .put("uniqueIdentifier", identifier).put("expectedFingerprint", p.details.string("fingerprint"))
      .put("permissions", JSONArray(p.permissions)).put("origins", JSONArray(p.origins))
      .put("installation", p.pkg).put("order", p.order.toString())
    call(load) { reply ->
      if (reply.error() != 0) {
        ExtensionsNative.discardStaged()
        status = "${p.name} could not be loaded: ${reply.string("description").ifEmpty { "error ${reply.error()}" }}"
        return@call
      }
      val entry = JSONObject().put("identifier", identifier).put("name", p.name).put("version", p.version)
        .put("package", p.pkg).put("installationOrder", p.order)
        .put("fingerprint", p.details.string("fingerprint")).put("permissions", JSONArray(p.permissions))
        .put("origins", JSONArray(p.origins))
        // Where its updates come from (#481): its store, by the identity its package proves.
        .put("source", ExtensionsNative.updateSource(p.details.string("manifest_json"), identifier, p.details.string("verified_crx_id")))
      val error = ExtensionsNative.installStaged(entry.toString())
      if (error.isNotEmpty()) Log.w(TAG, "recording ${p.name}: $error")
      reloadCatalog()
      installed.firstOrNull { it.identifier == identifier }?.let {
        it.loaded = true
        it.baseURL = reply.string("base_url")
        reportActionPlacement(identifier)
        expectRules(it)
        it.startupURL = p.startupURL
        val requested = ExtensionsNative.updateSearchProvider(identifier, p.details.string("manifest_json"), it.baseURL)
        if (requested.isNotEmpty()) {
          val fingerprint = entry.optString("fingerprint")
          browser.ask(Browser.Question("Search engine", "Use $requested as your default search engine?", "Use Search Engine", "Keep Current") { yes ->
            if (yes && installed.any { current -> current.identifier == identifier && current.loaded && current.entry.optString("fingerprint") == fingerprint }) {
              SummitCore.setSetting("searchEngine", "extension:$identifier")
              SummitCore.save()
            }
          })
        }
        reportExtensionChange("installed", it)
      }
      // Its chrome.notifications are Android notifications, which need the person's leave.
      if ("notifications" in p.permissions) browser.requestSystemPermission("notifications")
      // userScripts has a switch of its own, off until the person turns it on (#446), as on air/OS.
      siteAccess.remove(identifier)
      if ("userScripts" in p.permissions) setUserScriptsAllowed(identifier, false)
      // The stores' cards now offer to manage it.
      browser.tabs.forEach { updateStoreOffer(it) }
      status = "${p.name} was added"
      refreshActions()
    }
  }

  // An installed extension, as air/OS's ExtensionController loads one: its saved
  // state brings back the origins granted; the permissions are the package's
  // current ones, covered by the consent recorded for this fingerprint.
  /**
   * The installed extensions load a few at a time: the engine holds at most 8 packages being prepared or
   * prepared, and answers any more with an error (B_BUSY), so loading them all at once left the ninth and later
   * unloaded, "The package could not be read". air/OS's ExtensionController loads one at a time.
   */
  private val startupQueue = ArrayDeque<Installed>()
  private var startupLoading = 0

  /** An extension that may block, until its rules work (core/BlockingRules.h): times of SystemClock.uptimeMillis(). */
  private class PendingRules(val since: Long, var pagesWait: Boolean) {
    var loaded = 0L // when it had loaded; 0 while it loads at a start
    var waited = 0L // since then, without the time in which the main thread was blocked
    var looked = 0L
    var compiling = -1 // 1 or 0; -1 when the engine does not say
    var lastTurn = 0L // when its time was over: what then waited for the main thread goes first
    var turnOver = false
    val sinceLoaded get() = if (loaded != 0L) waited else -1L
  }
  private val rulesPending = LinkedHashMap<String, PendingRules>()
  private var rulesLooked = false
  /** Earlier rules are in force, and what becomes of the newest is still to come (#1276). */
  private val rulesFollowed = mutableSetOf<String>()
  private var dismissedFaults = emptyMap<String, BlockingFault>()
  private var faultsLooked = 0L

  private fun mayBlock(extension: Installed) =
    ExtensionsNative.mayHaveBlockingRules((extension.entry.optJSONArray("permissions") ?: JSONArray()).toString())

  private fun expectRules(extension: Installed, atStart: Boolean = false, kept: Boolean = false) {
    if (!kept && !mayBlock(extension)) return
    val now = SystemClock.uptimeMillis()
    val rules = rulesPending.getOrPut(extension.identifier) { PendingRules(now, atStart) }
    if (!atStart) hasLoaded(rules, now)
    if (rulesLooked) return
    rulesLooked = true
    handler.postDelayed(::lookForRules, RULES_LOOK_MS)
  }

  private fun hasLoaded(rules: PendingRules, now: Long) {
    if (rules.loaded != 0L) return
    rules.loaded = now
    rules.looked = now
  }

  internal fun popupPreparingRules(identifier: String): Boolean {
    val answer = call(JSONObject().put("op", "rulesInForce").put("extension", identifier))
    return !answer.has("rulesFailed") && (answer.optBoolean("rulesCompiling") || answer.optBoolean("rulesChanging"))
  }

  private fun askForRules(extension: Installed): JSONObject {
    val answer = call(JSONObject().put("op", "rulesInForce").put("extension", extension.identifier))
    val reason = answer.optString("rulesFailed")
    val fault = if (reason.isEmpty()) null else BlockingFault(reason, answer.optBoolean("earlierRulesApply"))
    if (fault == null) dismissedFaults = dismissedFaults - extension.identifier
    else if (fault != extension.blockingFault) Log.w(TAG, "an extension's blocking rules are not in force" +
      (if (fault.earlierRulesApply) ", earlier ones are" else "") + ": $reason")
    extension.blockingFault = fault
    return answer
  }

  private fun followRules() {
    rulesFollowed.removeAll { identifier ->
      val extension = installed.firstOrNull { it.identifier == identifier }
      extension == null || !extension.enabled || extension.error != null || !askForRules(extension).optBoolean("rulesChanging")
    }
  }

  /** A page came: an extension may have changed its rules since. Asked every few seconds at most. */
  fun lookForBlockingFaults() {
    val now = SystemClock.uptimeMillis()
    if (!ready || faultsLooked != 0L && now - faultsLooked < 5000) return
    faultsLooked = now
    for (extension in installed) if (extension.enabled && extension.loaded && extension.error == null && mayBlock(extension)) askForRules(extension)
    updateBlockingNotice()
  }

  /** The person closed the notice: for this run, until there is another fault. */
  fun dismissBlockingFaults() {
    dismissedFaults = installed.mapNotNull { extension -> extension.blockingFault?.let { extension.identifier to it } }.toMap()
    updateBlockingNotice()
  }

  /** For the shield's panel, also when the notice was closed. */
  fun blockingFaultText(privateTab: Boolean) = blockingFaultText(installed.filter { !privateTab || it.allowPrivateBrowsing })

  private fun blockingFaultText(of: List<Installed>): String {
    val faults = of.filter { it.enabled && it.error == null }.mapNotNull { extension -> extension.blockingFault?.let { extension.name to it } }
    if (faults.isEmpty()) return ""
    return ExtensionsNative.blockingFaultText(JSONArray(faults.map { it.first }).toString(), JSONArray(faults.map { it.second.reason }).toString(),
      faults.map { it.second.earlierRulesApply }.toBooleanArray())
  }

  private fun checkRules() {
    val now = SystemClock.uptimeMillis()
    rulesPending.entries.removeAll { (identifier, rules) ->
      val extension = installed.firstOrNull { it.identifier == identifier }
      if (extension == null || !extension.enabled || extension.error != null) return@removeAll true
      if (rules.loaded != 0L) {
        rules.waited += ExtensionsNative.rulesTurn(rules.looked, now)
        rules.looked = now
      }
      val answer = askForRules(extension)
      if (answer.optBoolean("rulesInForce") && answer.optBoolean("rulesChanging")) rulesFollowed += identifier
      // An older engine does not know the question, or not whether it compiles them.
      val inForce = answer.optBoolean("rulesInForce") || answer.has("rulesFailed") || answer.has("error")
      if (answer.has("rulesCompiling")) rules.compiling = if (answer.optBoolean("rulesCompiling")) 1 else 0
      if (inForce && extension.blockingFault == null) Log.i(TAG, "an extension's rules work ${now - rules.since} ms after the extensions began to load")
      else if (!inForce && rules.pagesWait) rules.pagesWait = pagesStillWait(rules, now)
      inForce
    }
  }

  private fun pagesStillWait(rules: PendingRules, now: Long): Boolean {
    if (ExtensionsNative.pagesWaitForRules(now - rules.since, rules.sinceLoaded, rules.compiling)) return true
    // That can take minutes (#1072).
    if (rules.compiling == 1) {
      Log.i(TAG, "an extension's rules are being compiled; pages load without them")
      return false
    }
    // Its rules may work already, with the news still behind other work: that is done first, for a second at most,
    // and then the engine asked again.
    if (rules.lastTurn == 0L) {
      rules.lastTurn = now
      Looper.myQueue().addIdleHandler {
        rules.turnOver = true
        false
      }
    }
    if (!rules.turnOver && now - rules.lastTurn < 1000) return true
    Log.i(TAG, "an extension's rules are not ready " + (if (rules.loaded != 0L) "${now - rules.loaded} ms after it loaded"
      else "and it has not loaded in ${now - rules.since} ms") + "; pages load without them")
    return false
  }

  /** After a start, pages wait for the blocking rules of the extensions, for a limited time (summit::PagesWaitForRules, #1314). */
  fun rulesAwaited(privateTab: Boolean): Boolean {
    if (rulesPending.values.none { it.pagesWait }) return false
    checkRules()
    return rulesPending.any { (identifier, rules) ->
      rules.pagesWait && (!privateTab || installed.any { it.identifier == identifier && it.allowPrivateBrowsing })
    }
  }

  private fun lookForRules() {
    followRules()
    checkRules()
    updateBlockingNotice()
    browser.loadWaiting()
    rulesLooked = rulesPending.isNotEmpty() || rulesFollowed.isNotEmpty()
    if (rulesLooked) handler.postDelayed(::lookForRules, if (rulesPending.values.any { it.pagesWait }) RULES_LOOK_MS else 500)
  }

  private fun updateBlockingNotice() {
    val now = SystemClock.uptimeMillis()
    // Why each does not block yet; those with the first of the reasons are named.
    val delayed = rulesPending.filterValues { !it.pagesWait && now - it.since >= ExtensionsNative.blockingNoticeAfter() }
      .mapNotNull { (identifier, rules) ->
        installed.firstOrNull { it.identifier == identifier }
          ?.let { it to ExtensionsNative.blockingDelay(now - rules.since, rules.sinceLoaded, rules.compiling) }
      }
    fun text(shown: (Installed) -> Boolean): String {
      blockingFaultText(installed.filter { shown(it) && it.blockingFault != dismissedFaults[it.identifier] }).let { if (it.isNotEmpty()) return it }
      val some = delayed.filter { (extension, _) -> shown(extension) }
      val delay = some.minOfOrNull { it.second } ?: return ""
      return ExtensionsNative.blockingSoonText(JSONArray(some.filter { it.second == delay }.map { it.first.name }).toString(), delay)
    }
    browser.blockingNotice = text { true } to text { it.allowPrivateBrowsing }
  }

  private var openAtStartup: ((String) -> Unit)? = null

  fun withStartupPage(open: (String) -> Unit) {
    if (!ready || !ExtensionsNative.mayOverrideStartup()) {
      open("")
      return
    }
    openAtStartup = open
    finishStartup()
  }

  private fun finishStartup() {
    val open = openAtStartup ?: return
    if (startupLoading != 0 || startupQueue.isNotEmpty()) return
    openAtStartup = null
    val winner = installed.filter { it.loaded && it.startupURL.isNotEmpty() }
      .maxByOrNull { it.entry.optLong("installationOrder") }
    open(winner?.startupURL.orEmpty())
  }

  /** Debug builds: `setprop debug.summit.extensions` "delay8000": the extensions start that much later. */
  private val startDelay: Long by lazy {
    if (!works.airos.summit.BuildConfig.DEBUG) 0L else runCatching {
      ProcessBuilder("getprop", "debug.summit.extensions").start().inputStream.bufferedReader().readText().filter { it.isDigit() }.toLong()
    }.getOrDefault(0L)
  }
  private var startDelayed = false

  /** No extension runs on the site, or they do again (Compatibility mode, #628). */
  internal fun setOffForSite(site: String, off: Boolean) {
    if (ready && site.isNotEmpty()) call(JSONObject().put("op", "setExtensionsOffForSite").put("site", site).put("off", off))
  }

  private fun loadNextAtStartup() {
    if (startDelay > 0 && !startDelayed) {
      startDelayed = true
      handler.postDelayed(::loadNextAtStartup, startDelay)
      return
    }
    // After what the last one reported (PROXY_CHANGED), which is on its way.
    if (startupLoading == 0 && startupQueue.isEmpty()) handler.post { extensionProxiesKnown() }
    while (startupLoading < STARTUP_LOADS_AT_ONCE && startupQueue.isNotEmpty()) {
      val extension = startupQueue.removeFirst()
      startupLoading++
      loadInstalled(extension) {
        startupLoading--
        rulesPending[extension.identifier]?.let { hasLoaded(it, SystemClock.uptimeMillis()) }
        loadNextAtStartup()
        finishStartup()
      }
    }
  }

  private fun loadInstalled(extension: Installed, done: () -> Unit) {
    call(JSONObject().put("op", "prepare").put("path", extension.path)) { prepared ->
      val e = extension.entry
      if (prepared.error() != 0) {
        extension.error = "The package could not be read"
        done()
        return@call
      }
      // Installed before Summit for Android updated extensions (#481): where its updates come from.
      if (e.optString("source").isEmpty()) {
        val source = ExtensionsNative.updateSource(prepared.string("manifest_json"), extension.identifier, prepared.string("verified_crx_id"))
        if (source.isNotEmpty()) {
          ExtensionsNative.modifyInstalled(extension.identifier, JSONObject().put("source", source).toString())
          e.put("source", source)
        }
      }
      if (prepared.string("fingerprint") != e.optString("fingerprint")) {
        call(JSONObject().put("op", "discard").put("token", prepared.string("token")))
        extension.error = "The installed package has changed and requires new approval."
        done()
        return@call
      }
      val load = JSONObject().put("op", "load").put("token", prepared.string("token"))
        .put("purpose", "startup")
        .put("uniqueIdentifier", extension.identifier)
        .put("expectedFingerprint", e.optString("fingerprint"))
        // Not userScripts, which stays as the person left it (#446).
        .put("permissions", JSONArray(prepared.strings("permission").filter { it != "userScripts" }))
        .put("installation", e.optString("package")).put("order", e.optLong("installationOrder").toString())
        .put("allowFileURLs", e.optBoolean("allowFileURLs"))
        .put("allowPrivateBrowsing", e.optBoolean("allowPrivateBrowsing"))
      call(load) { reply ->
        extension.loaded = reply.error() == 0
        extension.baseURL = if (extension.loaded) reply.string("base_url") else ""
        extension.startupURL = if (extension.loaded) ExtensionsNative.startupURL(prepared.string("manifest_json")) else ""
        ExtensionsNative.updateSearchProvider(extension.identifier, prepared.string("manifest_json"), extension.baseURL)
        if (extension.loaded) reportActionPlacement(extension.identifier)
        extension.error = if (extension.loaded) null
          else "Could not be loaded: ${reply.string("description").ifEmpty { "error ${reply.error()}" }}"
        refreshActions()
        done()
      }
    }
  }

  /**
   * Removes an extension as air/OS's ExtensionController does: unloaded, forgotten by the catalog, then what it kept
   * (its storage, its website data and its unpacked package), and last its package.
   */
  fun remove(extension: Installed, done: ((removed: Boolean) -> Unit)? = null) {
    if (options?.extension == extension.identifier) closeOptions()
    call(JSONObject().put("op", "unload").put("extension", extension.identifier)) {
      ExtensionsNative.updateSearchProvider(extension.identifier, "", "")
      val pkg = JSONObject(ExtensionsNative.packageOf(extension.identifier))
      // runtime.setUninstallURL's page, opened once it is gone (as air/OS).
      val uninstallURL = catalogEntry(extension.identifier)?.optString("uninstallURL").orEmpty()
      val forgotten = ExtensionsNative.forget(extension.identifier)
      reloadCatalog()
      refreshActions()
      updateBlockingNotice()
      if (forgotten.isNotEmpty()) {
        status = "${extension.name} could not be removed: $forgotten"
        done?.invoke(false)
        return@call
      }
      if (SummitCore.forgetExtensionSearchEngine(extension.identifier)) SummitCore.save()
      downloadUIHidden.remove(extension.identifier)
      waitingUpdates.remove(extension.identifier)
      if (waitingPaths.remove(extension.identifier) != null) ExtensionsNative.discardUpdate(extension.identifier)
      updateNotes.remove(extension.identifier)
      call(JSONObject().put("op", "extensionsChanged").put("event", "uninstalled").put("extension", extension.identifier)
        .put("json", JSONObject.quote(extension.identifier)))
      if (uninstallURL.startsWith("https://") || uninstallURL.startsWith("http://")) browser.openTab(uninstallURL, true)
      done?.invoke(true)
      call(JSONObject().put("op", "removeData").put("extension", extension.identifier).put("package", pkg.optString("path"))) { removed ->
        val error = when {
          removed.error() != 0 -> "Some of the saved data of ${extension.name} could not be deleted (error ${removed.error()})"
          pkg.optString("package").isEmpty() -> ""
          else -> ExtensionsNative.removePackage(pkg.optString("package")).let {
            if (it.isEmpty()) "" else "The package of ${extension.name} could not be deleted: $it"
          }
        }
        if (error.isNotEmpty()) {
          Log.w(TAG, error)
          status = error
        } else status = "${extension.name} was removed"
      }
    }
  }

  // ---------------------------------------------------------------- tabs and actions

  /** Report a private window or popup as empty when its last tab closes. */
  private val reportedWindows = HashSet<Long>()

  private val Tab.windowTarget: Long get() = when {
    extensionWindow != 0L -> extensionWindow
    private -> PRIVATE_WINDOW
    else -> WINDOW
  }

  private var actionWindow = 0L
  /** Windows whose type and state extensions were told (setWindowProperties). */
  private val reportedWindowProperties = HashSet<Long>()
  private var nextPopupWindow = POPUP_WINDOWS
  /** A window of its own, for an app from the Home screen (#951). */
  internal fun newWindow() = nextPopupWindow++

  private fun reportDiscarded(tab: Tab, id: Long, state: String) {
    val reply = call(JSONObject().put("op", "setTabDiscarded").put("page", id.toString()).put("discarded", tab.page == null)
      .put("url", tab.url).put("title", tab.title))
    if (reply.has("error")) Log.w(TAG, "setTabDiscarded: ${reply.optString("error")}")
    else tab.reportedDiscarded = state
  }

  /**
   * Tells the engine which regular, private and popup window owns each tab.
   */
  fun syncTabs(moved: Tab? = null) {
    windowThemes.keys.removeAll { id -> id != WINDOW && browser.tabs.none { !it.isolated && it.windowTarget == id } }
    if (!ready) return
    val windows = LinkedHashMap<Long, JSONArray>().apply { put(WINDOW, JSONArray()) }
    val active = HashMap<Long, Long>()
    val highlighted = HashMap<Long, JSONArray>()
    val replacements = mutableListOf<Triple<Tab, Long, String>>()
    var focused = WINDOW
    var movedWindow = 0L
    var movedPage = 0L
    for (tab in browser.tabs.filter { !it.isolated }) {
      // Tabs without a live page are tabs too (Tab.placeholder).
      if (tabsWanted) browser.ensurePlaceholder(tab)
      val id = pageIdOf(tab)
      if (id == 0L) continue
      // As air/OS's SetBrowserTabDiscarded: a placeholder shows the tab's address and title.
      val discarded = if (tab.page == null) "$id\n${tab.url}\n${tab.title}" else ""
      if (discarded != tab.reportedDiscarded) {
        // A newly opened idle tab needs its address and title for onCreated. For a live
        // tab's replacement, onUpdated needs the new page registered in the window first.
        when {
          tab.reportedDiscarded == "" -> replacements.add(Triple(tab, id, discarded))
          tab.reportedDiscarded == null && tab.live -> tab.reportedDiscarded = ""
          else -> reportDiscarded(tab, id, discarded)
        }
      }
      // SetBrowserTabPinned, for each page the tab has had (a discarded tab's placeholder is another page).
      val pinned = "$id/${tab.pinned}"
      if (pinned != tab.reportedPinned) {
        if (tab.pinned || tab.reportedPinned.isNotEmpty())
          call(JSONObject().put("op", "setTabPinned").put("page", id.toString()).put("pinned", tab.pinned))
        tab.reportedPinned = pinned
      }
      val window = tab.windowTarget
      windows.getOrPut(window) { JSONArray() }.put(id.toString())
      if (tab.highlighted) highlighted.getOrPut(window) { JSONArray() }.put(id.toString())
      if (tab === moved) {
        movedWindow = window
        movedPage = id
      }
      active.putIfAbsent(window, id)
      if (tab.activeInWindow) active[window] = id
      if (tab === browser.selected) {
        active[window] = id
        focused = window
      }
    }
    // An empty list tells the engine the window has closed.
    for (gone in reportedWindows - windows.keys) windows[gone] = JSONArray()
    for ((window, pages) in windows) {
      val movedPages = JSONArray()
      if (movedPage != 0L && movedWindow == window) movedPages.put(movedPage.toString())
      call(JSONObject().put("op", "setWindowTabs").put("window", window.toString()).put("pages", pages).put("moved", movedPages)
        .put("highlighted", highlighted[window] ?: JSONArray()).put("active", (active[window] ?: 0L).toString()).put("focused", window == focused && pages.length() > 0))
      // BWebKitContext::SetBrowserWindowProperties: the app's window fills the screen; a sign-in popup is a popup.
      if (pages.length() > 0 && window !in reportedWindowProperties) {
        call(JSONObject().put("op", "setWindowProperties").put("window", window.toString())
          .put("type", if (window < POPUP_WINDOWS) "normal" else "popup").put("state", if (window < POPUP_WINDOWS) "maximized" else "normal"))
        reportedWindowProperties.add(window)
      }
    }
    for ((tab, id, state) in replacements) reportDiscarded(tab, id, state)
    reportedWindowProperties.retainAll(windows.filter { it.value.length() > 0 }.keys)
    reportedWindows.clear()
    reportedWindows.addAll(windows.filter { it.key != WINDOW && it.value.length() > 0 }.keys)
    if (actionWindow != selectedActionWindow()) refreshActions()
  }

  // ---------------------------------------------------------------- the stores

  /** The secret the store card's links carry, so that only they count (core/StoreOffer). */
  private val storeOfferToken = java.util.UUID.randomUUID().toString().replace("-", "") // hex, as ParseStoreOfferLink wants
  /** Firefox Add-ons slugs and their add-on IDs (null while being looked up). */
  private val firefoxItems = HashMap<String, JSONObject?>()
  private val storeWorker = java.util.concurrent.Executors.newSingleThreadExecutor()

  /**
   * After a page loaded: on an extension's page in the Chrome Web Store or on
   * Firefox Add-ons, the card air/OS's Summit shows (Install, or Manage once
   * installed); elsewhere none.
   */
  fun updateStoreOffer(tab: Tab) {
    val page = tab.page ?: return
    if (!ready || tab.private) return
    val item = ExtensionsNative.storeItem(tab.url).takeIf { it.isNotEmpty() }?.let { JSONObject(it) }
    // An error page of Summit's own has the store's address, and a title that is no extension's.
    if (item == null || tab.storeOfferDismissed == tab.url || tab.failedLoad.isNotEmpty()) {
      if (tab.storeOfferShown) page.evaluateJavascriptInWorld(STORE_OFFER_WORLD, ExtensionsNative.storeOfferScript(""), null)
      tab.storeOfferShown = false
      return
    }
    var name = ExtensionsNative.storeItemName(tab.title)
    var identity = item.optString("identifier")
    if (item.optString("store") == "firefox") {
      val slug = identity
      if (!firefoxItems.containsKey(slug)) {
        firefoxItems[slug] = null
        val url = tab.url
        storeWorker.execute {
          val resolved = JSONObject(ExtensionsNative.resolveFirefoxItem(url))
          if (resolved.has("error")) Log.w(TAG, "Firefox Add-ons item $slug: ${resolved.optString("error")}")
          handler.post {
            firefoxItems[slug] = resolved
            browser.tabs.filter { it.url == url }.forEach { updateStoreOffer(it) }
          }
        }
      }
      val resolved = firefoxItems[slug]
      if (resolved != null && !resolved.has("error")) {
        if (!resolved.optBoolean("extension", true)) return
        identity = resolved.optString("identifier")
        name = resolved.optString("name").ifEmpty { name }
      } else {
        // Until (or unless) Mozilla's API answers, the page's title tells an
        // extension from a theme, so the dialog comes up with the page; not
        // when an installed extension has the same name (the API will tell).
        val installedName = name.isNotEmpty() && installed.any { it.name == name }
        if (!ExtensionsNative.storeTitleShowsExtension(tab.title) || (installedName && resolved == null)) return
        identity = ""
      }
    }
    val installedItem = if (identity.isEmpty()) null else installed.firstOrNull { it.identifier == identity }
    val firefox = item.optString("store") == "firefox"
    val offer = JSONObject().put("name", name.ifEmpty { installedItem?.name.orEmpty() })
      .put("installed", installedItem != null).put("disabled", false).put("token", storeOfferToken)
      .put("item", item.optString("identifier")).put("store", if (firefox) "Firefox Add-ons" else "Chrome Web Store")
    page.evaluateJavascriptInWorld(STORE_OFFER_WORLD, ExtensionsNative.storeOfferScript(offer.toString()), null)
    tab.storeOfferShown = true
  }

  /** A link of the card (summit-extension:ACTION?token=…); true when it was one, handled. */
  fun storeOfferChosen(tab: Tab, url: String): Boolean {
    if (!url.startsWith("summit-extension:")) return false
    val choice = ExtensionsNative.parseStoreOfferLink(url).takeIf { it.isNotEmpty() }?.let { JSONObject(it) } ?: return true
    if (choice.optString("token") != storeOfferToken || !tab.storeOfferShown) {
      Log.w(TAG, "store card link ignored (token ${choice.optString("token") == storeOfferToken}, shown ${tab.storeOfferShown})")
      return true
    }
    when (choice.optString("action")) {
      "dismiss" -> {
        tab.storeOfferDismissed = tab.url
        updateStoreOffer(tab)
      }
      "install" -> installFromStore(tab.url)
      else -> showExtensions?.invoke()
    }
    return true
  }

  /** Opens the Extensions screen (the app sets it). */
  var showExtensions: (() -> Unit)? = null

  /** Downloads the extension a store page shows and offers it for approval, as a package from a file. */
  fun installFromStore(pageUrl: String) {
    if (!ready) return
    status = "Downloading the extension…"
    val temporary = File(Profiles.cache(context), "extension-downloads").absolutePath
    storeWorker.execute {
      val staged = JSONObject(ExtensionsNative.downloadStoreItem(pageUrl, temporary))
      Log.i(TAG, "store download of $pageUrl: ${staged.toString().take(300)}")
      handler.post {
        if (staged.optString("staged").isEmpty()) {
          status = staged.optString("error").ifEmpty { "The extension could not be downloaded." }
          android.widget.Toast.makeText(context, status, android.widget.Toast.LENGTH_LONG).show()
          return@post
        }
        status = "Checking the extension…"
        prepareStaged(staged)
      }
    }
  }

  // ---------------------------------------------------------------- history and bookmarks

  /** A page was visited (history.onVisited), as air/OS's RecordVisit reports it. */
  fun historyVisited(url: String) {
    if (!ready) return
    val item = SummitCore.historyItem(url)
    if (item.isNotEmpty()) call(JSONObject().put("op", "historyChanged").put("event", "visited").put("json", item))
  }

  /** The browser changed the bookmarks: their events to extensions. */
  fun bookmarksChanged() {
    browser.bookmarksVersion++
    browser.hardened.refreshFamiliarHosts()
    if (ready) forwardBookmarkEvents(JSONArray(SummitCore.bookmarkChanges()))
  }

  private fun forwardBookmarkEvents(events: JSONArray?) {
    if (events == null) return
    for (i in 0 until events.length()) {
      val event = events.getJSONObject(i)
      call(JSONObject().put("op", "bookmarksChanged").put("event", event.optString("event"))
        .put("id", event.optString("id")).put("json", event.optString("json")))
    }
  }

  /**
   * Names the URL the next page made will show (see SummitExtensionsWPE's
   * "pageFor"); true when it is an extension's page, made for that extension.
   */
  fun preparePage(url: String, popup: Boolean = false, openerCommand: String = "", privateTab: Boolean = false): Boolean =
    ready && call(JSONObject().put("op", "pageFor").put("url", url).put("purpose", if (popup) "popup" else "tab").put("private", privateTab).put("windowCommand", openerCommand))
      .optString("extension").isNotEmpty()

  class Options(val extension: String, val title: String, val url: String, val page: WebPage) {
    var viewAttached = false
  }

  var options by mutableStateOf<Options?>(null)
    private set

  private fun openOptions(extension: String, url: String): Boolean {
    val show = showExtensions ?: return false
    val owner = installed.firstOrNull { it.identifier == extension }
    if (options?.extension != extension || options?.url != url) {
      val context = browser.normalWebContext()
      if (!preparePage(url)) return false
      val page = WebPage(context)
      closeOptions()
      options = Options(extension, owner?.name ?: extension, url, page)
      page.loadUrl(url)
    }
    show()
    return true
  }

  fun closeOptions() {
    val shown = options ?: return
    options = null
    if (!shown.viewAttached) shown.page.destroy()
  }

  fun optionsViewReleased(shown: Options) {
    shown.viewAttached = false
    if (options !== shown) shown.page.destroy()
  }

  // ---------------------------------------------------------------- action popups

  /** An extension's action popup, shown in a sheet over the page (ExtensionActionPopupWPE.h). */
  class Popup(val extension: String, val context: String, val pageId: Long, val title: String, val page: WebPage) {
    /** Whether a view shows the page; that view's release then destroys it. */
    var viewAttached = false
  }

  var popup by mutableStateOf<Popup?>(null)
    private set

  private fun showPopup(fields: JSONObject) {
    closePopup()
    val extension = fields.string("extension_identifier")
    val url = fields.string("url")
    val context = fields.string("context_identifier")
    val page = browser.createPopupPage(url, fields.bool("private_split")) ?: return
    val handle = page.engineHandle.let { ExtensionsNative.pageId(it) }
    val attached = call(JSONObject().put("op", "attachPopup").put("extension", extension).put("context", context).put("page", handle.toString()))
    if (attached.has("error")) {
      Log.w(TAG, "popup of $extension: ${attached.optString("error")}")
      page.destroy()
      return
    }
    page.setChromeClient(object : WebPageChromeClient() {
      // window.close() in the popup, as extensions do after an action.
      override fun onCloseWindow(page: WebPage) {
        if (popup?.page === page) closePopup()
      }
    })
    page.loadUrl(url)
    popup = Popup(extension, context, handle, fields.string("title"), page)
  }

  /** The person closed the popup's sheet, or the popup closed itself. */
  fun closePopup() {
    val shown = popup ?: return
    call(JSONObject().put("op", "popupClosed").put("extension", shown.extension).put("context", shown.context).put("page", shown.pageId.toString()))
    destroyPopup()
  }

  private fun destroyPopup() {
    val shown = popup ?: return
    popup = null
    if (!shown.viewAttached) shown.page.destroy()
  }

  /** The sheet's view let go of the popup's page. */
  fun popupViewReleased(released: Popup) {
    released.viewAttached = false
    if (popup !== released) released.page.destroy()
  }

  fun pageIdOf(tab: Tab): Long = (tab.page ?: tab.placeholder)?.engineHandle?.let { ExtensionsNative.pageId(it) } ?: 0

  private fun reportActionPlacement(identifier: String) {
    // Android shows extension actions in the browser menu.
    call(JSONObject().put("op", "uiEvent").put("extension", identifier).put("event", "action.userSettings")
      .put("json", JSONObject().put("isOnToolbar", false).toString()))
  }

  private fun selectedActionWindow(): Long = browser.selected?.takeUnless { it.isolated }?.windowTarget ?: 0L

  fun refreshActions() {
    if (!ready) return
    val window = selectedActionWindow()
    if (actionWindow != window) actions.clear()
    actionWindow = window
    if (window == 0L) return
    call(JSONObject().put("op", "actions").put("window", window.toString())) { reply ->
      if (selectedActionWindow() != window) return@call
      actions.clear()
      val list = reply.objects("action")
      for (a in list) {
        actions += Action(a.string("extension_identifier"), a.string("name").ifEmpty { a.string("extension_name") },
          a.string("load_identifier"), a.bool("has_popup"), a.string("badge_text"))
      }
    }
  }

  fun activate(action: Action) {
    val tab = browser.selected?.takeUnless { it.isolated } ?: return
    val page = pageIdOf(tab)
    call(JSONObject().put("op", "activateAction").put("extension", action.extension).put("window", tab.windowTarget.toString())
      .put("load", action.loadIdentifier).put("page", page.toString())) { }
  }

  // ---------------------------------------------------------------- browser state for extensions (#399)

  private var normalSession = 0L
  private var privateSession = 0L
  // Visits follow private network choices without attaching to the shared private session.
  private val visits = mutableSetOf<Long>()
  private val containers = mutableSetOf<Long>()
  // proxy.settings: the controlling extensions' values (JSON; "" for none), as the engine last gave them.
  private var proxyRegular = ""
  private var proxyPrivate = ""

  /** The private tabs' session was made (0: it ended): it gets the proxy an extension set for private browsing. */
  fun privateSessionCreated(sessionHandle: Long) {
    privateSession = sessionHandle
    applyProxy(sessionHandle, true)
    reapplyNetwork()
    if (ready) ExtensionsNative.attachPrivateSession(sessionHandle)
  }

  /**
   * A session that shows no tab, the translator's: it gets what the tabs' have now, before anything loads in it. As a
   * private one: an ordinary session's settings are also those of the whole network process (its secure DNS), and
   * this one soon ends.
   */
  fun quietSessionStarted(session: Long, privateTab: Boolean) {
    applyProxy(session, privateTab)
    SummitCore.applyNetworkSettings(session, true, false, nameServers(), "", "", "")
  }

  fun visitStarted(session: Long) {
    visits += session
    applyProxy(session, true)
    reapplyNetwork()
  }

  fun containerStarted(session: Long) {
    containers += session
    applyProxy(session, false)
    reapplyNetwork()
  }

  fun visitEnded(session: Long) {
    visits -= session
    if (visits.isEmpty()) reapplyNetwork()
  }

  private var watchingNetwork = false
  val vpnTimeZone = VpnTimeZone(context) { reapplyNetwork() }

  private fun direct(extension: String): Boolean {
    val wish = runCatching { JSONObject(extension) }.getOrNull()
    when (wish?.optString("mode")?.ifEmpty { wish.optString("proxyType") }) {
      "direct", "none" -> return true
      "fixed_servers", "manual" -> return false
    }
    // No extension's, or one that changes nothing (ProxyFromExtension).
    return when (JSONObject(SummitCore.proxySettings()).optString("mode", "system")) {
      "none" -> true
      "system" -> context.getSystemService(android.net.ConnectivityManager::class.java)?.defaultProxy == null
      else -> false
    }
  }

  /** The active network's name servers (secure DNS's Automatic mode, #484), as a JSON array. */
  fun nameServers(): String {
    val connectivity = context.getSystemService(android.net.ConnectivityManager::class.java) ?: return "[]"
    val servers = connectivity.getLinkProperties(connectivity.activeNetwork)?.dnsServers.orEmpty()
    return JSONArray(servers.mapNotNull { it.hostAddress?.substringBefore('%') }).toString()
  }

  // An installed extension can still bring its proxy (it is there when the extension has loaded).
  private var proxyMayCome = false

  /**
   * As the profile opened, before any service of Summit's makes a request: the network settings, or that they wait for
   * the installed extensions. Those load with the first ordinary session, which is made for them if no tab does.
   */
  fun profileOpened() {
    proxyMayCome = File(Profiles.files(context), "extensions/catalog").list()?.isNotEmpty() == true
    tellOwnRequests(nameServers())
    if (!proxyMayCome) return
    handler.postDelayed({ if (!ready) browser.normalWebContext() }, 3000)
    savedProxies = runCatching { savedProxiesFile.readText() }.getOrDefault("")
    // One that does not load is not waited for; the pages that wait for its proxy say so.
    handler.postDelayed({
      proxyOverdue = proxyAwaited(false) || proxyAwaited(true)
      if (proxyOverdue) browser.sayWaiting() else extensionProxiesKnown()
    }, 20000)
  }

  /** The kinds of tabs an extension had set a proxy for when Summit ended: "r" ordinary, "p" private ones. */
  private var savedProxies = ""
  private val savedProxiesFile get() = File(Profiles.files(context), "extensions/proxies")

  /** The time for it is over. */
  var proxyOverdue = false
    private set

  private fun ownPrivateProxy() = JSONObject(SummitCore.proxySettings()).optString("private").isNotEmpty()

  /** An extension's proxy comes once the extension has started: these tabs' pages wait for it. */
  fun proxyAwaited(privateTab: Boolean) = proxyMayCome && !(privateTab && ownPrivateProxy()) && (if (privateTab) "p" else "r") in savedProxies &&
    (if (privateTab) proxyPrivate else proxyRegular).isEmpty()

  /** The profile has a proxy script, and no extension's proxy is in force instead of it. */
  fun proxyScriptHolds(privateTab: Boolean) = !(privateTab && ownPrivateProxy()) && (if (privateTab) proxyPrivate else proxyRegular).isEmpty() &&
    JSONObject(SummitCore.proxySettings()).optString("mode") == "pac"

  /** All extensions have started or failed to, or the person does not want to wait. */
  internal fun extensionProxiesKnown() {
    if (!proxyMayCome) return
    val waited = proxyAwaited(false) || proxyAwaited(true)
    proxyMayCome = false
    if (waited) reapplyProxy() else tellOwnRequests(nameServers())
    browser.loadWaiting()
  }

  /** Summit's own requests go as the tabs' sessions do. */
  private fun tellOwnRequests(servers: String) {
    val system = systemProxy()
    fun way(extension: String) = extension.ifEmpty { system.takeUnless { proxyMayCome } }
    SummitCore.setRequestNetwork(way(proxyRegular), if (ownPrivateProxy()) "" else way(proxyPrivate), system, servers)
  }

  /**
   * Settings › Secure DNS changed, or the network did (#484): both sessions get the profile's network settings; the
   * normal tabs' session's secure DNS is the engine's (Tor tabs never use it: tor resolves their names).
   */
  fun reapplyNetwork(refreshExit: Boolean = false) {
    val servers = nameServers()
    tellOwnRequests(servers)
    val ctLogList = works.airos.summit.browser.CertificateTransparency.logListFile(context)
    val roots = works.airos.summit.browser.CertificateTransparency.rootFile(context)
    val regular = normalSession != 0L && SummitCore.flag("fingerprintingProtection")
    val privateTabs = privateSession != 0L || visits.isNotEmpty()
    val lookup = (regular || privateTabs) && SummitCore.flag("fingerprintingBlendIn") && SummitCore.flag("vpnTimeZoneLookup")
    val normalDirect = lookup && regular && direct(proxyRegular)
    val privateDirect = lookup && privateTabs && !ownPrivateProxy() && direct(proxyPrivate)
    val zone = vpnTimeZone.update(lookup, normalDirect || privateDirect, refreshExit)
    // Secure DNS is one for the network process: the ordinary session's, a private one's while there is no ordinary one,
    // never a container's.
    fun give(session: Long, privateTab: Boolean, forProcess: Boolean) {
      val useZone = if (privateTab) privateDirect else normalDirect
      if (session != 0L) SummitCore.applyNetworkSettings(session, privateTab, forProcess, servers, ctLogList, roots,
        if (useZone) zone else "")
    }
    give(normalSession, false, true)
    for (container in containers) give(container, false, false)
    give(privateSession, true, normalSession == 0L)
    for (visit in visits) give(visit, true, normalSession == 0L)
    if (watchingNetwork) return
    watchingNetwork = true
    val main = android.os.Handler(android.os.Looper.getMainLooper())
    context.getSystemService(android.net.ConnectivityManager::class.java)?.registerDefaultNetworkCallback(
      object : android.net.ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: android.net.Network) {
          // Its name servers are given just after this (onLinkPropertiesChanged).
          main.postDelayed({ browser.networkReturned() }, 1000)
        }
        override fun onLost(network: android.net.Network) {
          main.post { reapplyNetwork() }
        }
        override fun onLinkPropertiesChanged(network: android.net.Network, properties: android.net.LinkProperties) {
          main.post { reapplyNetwork() }
        }
      })
  }

  var webRTCController by mutableStateOf("")
    private set

  /** The profile supplies the default. The engine resolves extension precedence separately for private tabs. */
  fun updateWebRTCPolicy() {
    if (ready) call(JSONObject().put("op", "webRTCPolicy").put("value", SummitCore.setting("webrtcIPPolicy")))
    applyWebRTCPolicy()
  }

  private fun applyWebRTCPolicy() {
    for (tab in browser.tabs) {
      if (!tab.tor) tab.page?.settings?.setWebRTCIPPolicy(SummitCore.webRTCPolicy(tab.private))
    }
  }

  private var watchingSystemProxy = false

  /**
   * With Settings › Proxy at "Android's" (the default): the network's proxy (Wi-Fi settings) as a proxy.settings value,
   * else "" (the profile's choice; GLib has no system proxy on Android). A PAC address is not followed.
   */
  private fun systemProxy(): String {
    if (JSONObject(SummitCore.proxySettings()).optString("mode", "system") != "system") return ""
    if (!watchingSystemProxy) {
      watchingSystemProxy = true
      androidx.core.content.ContextCompat.registerReceiver(context.applicationContext, object : android.content.BroadcastReceiver() {
        override fun onReceive(receiverContext: Context, intent: android.content.Intent) = reapplyProxy()
      }, android.content.IntentFilter(android.net.Proxy.PROXY_CHANGE_ACTION), androidx.core.content.ContextCompat.RECEIVER_NOT_EXPORTED)
    }
    val info = context.getSystemService(android.net.ConnectivityManager::class.java)?.defaultProxy ?: return ""
    val host = info.host
    if (host.isNullOrEmpty() || info.port <= 0) return ""
    return JSONObject().put("mode", "fixed_servers").put("rules", JSONObject()
      .put("singleProxy", JSONObject().put("scheme", "http").put("host", host).put("port", info.port))
      .put("bypassList", JSONArray(info.exclusionList.orEmpty().filter { it.isNotBlank() }))).toString()
  }

  /** Settings › Proxy changed (#484): the sessions an extension's proxy.settings does not control follow it. */
  fun reapplyProxy(regularExtension: String = "", privateExtension: String = "") {
    applyProxy(normalSession, false, regularExtension)
    for (container in containers) applyProxy(container, false, regularExtension)
    applyProxy(privateSession, true, privateExtension)
    for (visit in visits) applyProxy(visit, true, privateExtension)
    applyWebRTCPolicy()
    reapplyNetwork()
    browser.loadHeldByScript()
  }

  /** The session gets the proxy of its kind of tabs. Right after it is made, before anything loads in it. */
  private fun applyProxy(session: Long, privateTab: Boolean, extension: String = "") {
    if (session == 0L) return
    val value = if (privateTab) proxyPrivate else proxyRegular
    val error = ExtensionsNative.applyProxy(session, value.ifEmpty { systemProxy() }, proxyAwaited(privateTab), privateTab)
    // One of an extension that cannot be followed (a proxy script): the session has the usual one.
    if (error.isNotEmpty() && value.isNotEmpty()) ExtensionsNative.applyProxy(session, systemProxy(), false, privateTab)
    if (error.isNotEmpty()) Log.w(TAG, "proxy.settings of ${extension.ifEmpty { "an extension" }} not applied: $error")
  }

  /** What Firefox's manifest keys say of Android (browser_specific_settings.gecko_android), for the approval. */
  private fun androidNote(manifestJson: String): String {
    val manifest = runCatching { JSONObject(manifestJson) }.getOrNull() ?: return ""
    val settings = manifest.optJSONObject("browser_specific_settings") ?: manifest.optJSONObject("applications") ?: return ""
    return when {
      settings.has("gecko_android") -> "Made for Firefox for Android too."
      settings.has("gecko") -> "Made for Firefox on computers: its pages may not fit a phone."
      else -> ""
    }
  }

  private fun catalogEntry(identifier: String): JSONObject? {
    val list = JSONArray(ExtensionsNative.catalog())
    return (0 until list.length()).map { list.getJSONObject(it) }.firstOrNull { it.optString("identifier") == identifier }
  }

  // ---------------------------------------------------------------- updates (#481)
  // As air/OS's ExtensionUpdater: extensions from the Chrome Web Store and Firefox Add-ons look for a newer version
  // once a day and when asked (core/ExtensionUpdateCheck), which is checked as a store installation
  // is and installed in place of the running version, keeping its data. A version that asks for more access waits for
  // the person's approval.

  // ---------------------------------------------------------------- site access (#446)
  // As air/OS's Extensions window: when an extension may read and change the sites it asks for (when the person clicks
  // it, on the sites listed, for a day or always, or on all of them), and its user scripts (off at install). The engine
  // keeps the grants (BWebKitContext::SetExtensionHostAccess, op "setHostAccess"); the rules are core's.

  /** What an extension asks for ([requested]), the sites it has ([granted]: origin and expiry in ms, 0 = always). */
  class SiteAccess(val requested: List<String>, val granted: List<Pair<String, Double>>, val permissions: List<String>,
    val userScriptsRequested: Boolean, val note: String?) {
    /** "click", "sites" or "all". */
    val mode: String get() = ExtensionsNative.siteAccessMode(JSONArray(requested).toString(), JSONArray(granted.map { it.first }).toString())
  }

  val siteAccess = androidx.compose.runtime.mutableStateMapOf<String, SiteAccess>()

  /** Asks the engine for an extension's site access, or changes it ([changes]: setHostAccess's JSON). */
  fun changeSiteAccess(identifier: String, changes: JSONObject = JSONObject(), note: String? = null) {
    if (!ready || installed.none { it.identifier == identifier && it.loaded }) return
    val request = JSONObject().put("op", "setHostAccess").put("extension", identifier).put("changes", changes.toString())
    call(request) { reply ->
      val extension = installed.firstOrNull { it.identifier == identifier } ?: return@call
      val asks = extension.entry.optJSONArray("permissions")?.let { list -> (0 until list.length()).any { list.optString(it) == "userScripts" } } ?: false
      val answer = if (reply.error() == 0) runCatching { JSONObject(reply.string("json")) }.getOrNull() else null
      val previous = siteAccess[identifier]
      siteAccess[identifier] = if (answer == null) {
        SiteAccess(previous?.requested.orEmpty(), previous?.granted.orEmpty(), previous?.permissions.orEmpty(), asks,
          if (reply.error() != 0) "Its sites could not be changed (error ${reply.error()})." else "Its sites could not be read.")
      } else {
        val granted = answer.optJSONArray("granted")
        SiteAccess(answer.strings("requested"),
          (0 until (granted?.length() ?: 0)).mapNotNull { i -> granted?.optJSONObject(i)?.let { it.optString("origin") to it.optDouble("expires", 0.0) } },
          answer.strings("permissions"), answer.optBoolean("userScriptsRequested", asks), note)
      }
    }
  }

  private val accessQuestions = HashMap<String, Browser.Question>()

  /** permissions.request() (#1134): the person decides, for all of it at once. */
  private fun askForAccess(fields: JSONObject) {
    val request = fields.string("identifier").ifEmpty { return }
    val extension = fields.string("extension_identifier")
    fun respond(allowed: Boolean) {
      call(JSONObject().put("op", "respondPermission").put("identifier", request).put("allowed", allowed))
      // For its section in the extension list, once the engine has kept it.
      if (allowed) handler.postDelayed({ changeSiteAccess(extension) }, 500)
    }
    val permissions = fields.strings("permission")
    val (all, sites) = fields.strings("origin").partition { it in everySite }
    if (permissions.isEmpty() && all.isEmpty() && sites.isEmpty()) return respond(false)
    val lines = (if (all.isEmpty()) emptyList() else listOf("Read and change your data on all websites")) +
      sites.map { "Read and change your data on ${ExtensionsNative.displayText(it)}" } + permissions.map { ExtensionsNative.permissionText(it) }
    val question = Browser.Question("Give “${ExtensionsNative.displayText(fields.string("extension_name"))}” more access?",
      lines.joinToString("\n", "It could also:\n") { "• $it" }, "Allow", "Don’t Allow") { allowed ->
      if (accessQuestions.remove(request) != null) respond(allowed)
    }
    accessQuestions[request] = question
    browser.ask(question)
  }

  /** What it asked for later and got, beside its sites. userScripts has a switch of its own. */
  fun allowedLater(extension: Installed): List<String> {
    val installed = extension.entry.optJSONArray("permissions")?.let { list -> (0 until list.length()).map { list.optString(it) } }.orEmpty()
    return siteAccess[extension.identifier]?.permissions.orEmpty().filter { it != "userScripts" && it !in installed }
  }

  fun revokePermission(identifier: String, permission: String) =
    changeSiteAccess(identifier, JSONObject().put("revokePermissions", JSONArray().put(permission)))

  fun setSiteAccessMode(identifier: String, mode: String) {
    val state = siteAccess[identifier] ?: return
    // Every choice starts from no sites.
    val changes = JSONObject().put("revokeAll", true)
    if (mode == "all") {
      val grant = JSONArray()
      state.requested.filterNot { it.startsWith("file:") }.forEach { grant.put(JSONObject().put("origin", it)) }
      changes.put("grant", grant)
    }
    changeSiteAccess(identifier, changes, if (mode == "sites") "Add the sites it may read and change." else null)
  }

  /** A site the person typed (example.com, or an address), always or for a day; the problem, or null. */
  fun allowSite(identifier: String, site: String, oneDay: Boolean): String? {
    val state = siteAccess[identifier] ?: return null
    val host = site.trim().substringAfter("://").substringBefore('/').substringBefore(':').substringBefore('?').substringBefore('#').lowercase()
    val patterns = JSONArray(ExtensionsNative.siteGrantPatterns(JSONArray(state.requested).toString(), host))
    if (patterns.length() == 0) return if (host.isEmpty()) "Enter a site, like example.com." else "It does not ask for $host."
    val changes = JSONObject()
    // Leaving "all sites" for a list starts the list.
    if (state.mode == "all") changes.put("revokeAll", true)
    val expires = if (oneDay) (System.currentTimeMillis() + 86_400_000L).toDouble() else 0.0
    val grant = JSONArray()
    for (i in 0 until patterns.length()) grant.put(JSONObject().put("origin", patterns.getString(i)).put("expires", expires))
    changeSiteAccess(identifier, changes.put("grant", grant))
    return null
  }

  fun revokeSite(identifier: String, origin: String) = changeSiteAccess(identifier, JSONObject().put("revoke", JSONArray().put(origin)))

  fun setAutoUpdate(extension: Installed, enabled: Boolean) {
    val error = ExtensionsNative.modifyInstalled(extension.identifier, JSONObject().put("autoUpdate", enabled).toString())
    if (error.isNotEmpty()) {
      status = error
      return
    }
    extension.autoUpdate = enabled
    extension.entry.put("autoUpdate", enabled)
  }

  fun setPrivateAccess(extension: Installed, allowed: Boolean) {
    val error = ExtensionsNative.setPrivateAccess(extension.identifier, allowed)
    if (error.isNotEmpty()) {
      status = error
      return
    }
    extension.allowPrivateBrowsing = allowed
    extension.entry.put("allowPrivateBrowsing", allowed)
    if (extension.loaded) {
      call(JSONObject().put("op", "setPrivateAccess").put("extension", extension.identifier).put("allowed", allowed))
      syncTabs()
      refreshActions()
    }
  }

  fun setUserScriptsAllowed(identifier: String, allowed: Boolean) =
    changeSiteAccess(identifier, JSONObject().put(if (allowed) "grantPermissions" else "revokePermissions", JSONArray().put("userScripts")))

  /** A new version that asks for more access than was approved: [approveUpdate] installs it. */
  class WaitingUpdate(val version: String, val access: List<String>)

  val waitingUpdates = androidx.compose.runtime.mutableStateMapOf<String, WaitingUpdate>()
  /** What the last look found, per extension ("Updated from version 1.2.", "Could not look for updates: …"). */
  val updateNotes = androidx.compose.runtime.mutableStateMapOf<String, String>()
  var updateStatus by mutableStateOf<String?>(null)
    private set

  private data class FoundUpdate(val identifier: String, val name: String, val version: String, val path: String, val pkg: String,
    val approvedFingerprint: String? = null)

  private var updating = false
  private val updateQueue = ArrayDeque<FoundUpdate>()
  private val waitingPaths = HashMap<String, FoundUpdate>()
  private val updateAnswers = HashMap<String, MutableList<(String, String) -> Unit>>()
  private val updateRequested = HashMap<String, Long>()
  private val updateTick = object : Runnable {
    override fun run() {
      val wait = SummitCore.scheduledConnectionWait()
      if (wait == 0L) updateRound(manual = false)
      handler.postDelayed(this, if (wait > 0) wait * 1000 else SummitCore.updateCheckDelaySeconds(false) * 1000L)
    }
  }

  private fun respondUpdate(identifier: String, status: String, version: String = "") {
    updateAnswers.remove(identifier)?.forEach { it(status, version) }
  }

  /** Check for Updates: every extension from a store, also with automatic updates off. */
  fun checkForUpdates() = updateRound(manual = true)

  private fun requestUpdateCheck(identifier: String, answer: (String, String) -> Unit) {
    val extension = installed.firstOrNull { it.identifier == identifier }
    if (extension == null || !extension.loaded || catalogEntry(identifier)?.optString("source").isNullOrEmpty()) {
      answer("no_update", "")
      return
    }
    waitingUpdates[identifier]?.let { answer("update_available", it.version); return }
    val now = android.os.SystemClock.uptimeMillis()
    if (!ready || updating || updateQueue.isNotEmpty() || now - (updateRequested[identifier] ?: -60_000L) < 60_000) {
      answer("throttled", "")
      return
    }
    updateRequested[identifier] = now
    updateAnswers.getOrPut(identifier) { mutableListOf() } += answer
    updateRound(manual = true, only = identifier)
  }

  private fun updateRound(manual: Boolean, only: String? = null) {
    if (!ready || updating || updateQueue.isNotEmpty()) {
      if (manual && only == null) updateStatus = "Already looking for updates…"
      return
    }
    val off = SummitCore.ownConnectionOff("extension-updates")
    if (off.isNotEmpty()) {
      if (manual && only == null) updateStatus = off
      only?.let { respondUpdate(it, "no_update") }
      return
    }
    val now = System.currentTimeMillis() / 1000
    val candidates = installed.filter { extension ->
      val entry = catalogEntry(extension.identifier) ?: return@filter false
      extension.loaded && extension.enabled && entry.optString("source").isNotEmpty() && extension.identifier !in waitingUpdates &&
        (only == null || extension.identifier == only) &&
        (manual || (entry.optBoolean("autoUpdate", true) && now - entry.optLong("checked") !in 0 until 24 * 3600L))
    }
    if (candidates.isEmpty()) {
      if (manual && only == null) updateStatus = "No installed extension comes from the Chrome Web Store or Firefox Add-ons."
      only?.let { respondUpdate(it, "no_update") }
      return
    }
    updating = true
    if (manual && only == null) updateStatus = "Looking for updates…"
    val temporary = File(Profiles.cache(context), "extension-updates").path
    val list = candidates.map { it.identifier to it.name }
    Thread {
      val results = list.map { (identifier, name) -> Triple(identifier, name, JSONObject(ExtensionsNative.checkUpdate(identifier, temporary))) }
      handler.post { collectUpdates(results, manual && only == null) }
    }.apply { priority = Thread.MIN_PRIORITY }.start()
  }

  private fun collectUpdates(results: List<Triple<String, String, JSONObject>>, manual: Boolean) {
    updating = false
    val now = System.currentTimeMillis() / 1000
    var failed = 0
    for ((identifier, name, result) in results) {
      ExtensionsNative.modifyInstalled(identifier, JSONObject().put("checked", now).toString())
      val verdict = result.optString("verdict")
      val error = result.optString("error")
      val path = result.optString("path")
      when {
        verdict == "malware" -> updateNotes[identifier] = "The Chrome Web Store marks it as malware. Remove it."
        verdict == "disabled" -> updateNotes[identifier] = "Mozilla has disabled it on Firefox Add-ons, which it does for add-ons " +
          "that break its policies or harm their users. Remove it unless you are sure it is safe."
        verdict == "removed" -> updateNotes[identifier] = "Its store no longer offers it, so it cannot be updated, and may be unsafe."
        error.isNotEmpty() -> {
          failed++
          updateNotes[identifier] = "Could not look for updates: $error."
          Log.w(TAG, "extension $identifier: update check failed: $error")
        }
        path.isNotEmpty() -> {
          updateNotes[identifier] = "Version ${result.optString("newVersion")} is downloaded; installing it…"
          updateQueue.addLast(FoundUpdate(identifier, name, result.optString("newVersion"), path, result.optString("package")))
        }
        else -> updateNotes.remove(identifier)
      }
      if (path.isEmpty()) respondUpdate(identifier, "no_update")
    }
    if (updateQueue.isEmpty())
      updateStatus = if (failed > 0) "Some extensions could not be checked for updates." else if (manual) "All extensions are up to date." else updateStatus
    installNextUpdate()
  }

  /** Install the waiting version of an extension that asks for more access (the person approved it). */
  fun approveUpdate(identifier: String) {
    val found = waitingPaths.remove(identifier) ?: return
    waitingUpdates.remove(identifier)
    updateNotes[identifier] = "Installing version ${found.version}…"
    updateQueue.addLast(found)
    if (updateQueue.size == 1 && !updating) installNextUpdate()
  }

  private fun installNextUpdate() {
    val found = updateQueue.firstOrNull() ?: return
    val extension = installed.firstOrNull { it.identifier == found.identifier }
    val entry = catalogEntry(found.identifier)
    fun done(note: String?, failedReason: String? = null) {
      updateQueue.removeFirstOrNull()
      if (note != null) updateNotes[found.identifier] = note
      if (failedReason != null) {
        ExtensionsNative.discardUpdate(found.identifier)
        updateStatus = "${found.name} could not be updated."
        Log.w(TAG, "extension ${found.identifier}: update not installed: $failedReason")
        respondUpdate(found.identifier, "no_update")
      }
      installNextUpdate()
    }
    if (extension == null || entry == null || !extension.loaded || !extension.enabled) {
      done("Version ${found.version} was not installed: the extension is not running.", "not running")
      return
    }
    updateStatus = "Checking the new version of ${found.name}…"
    call(JSONObject().put("op", "prepare").put("path", found.path)) { reply ->
      fun fail(reason: String) {
        if (reply.string("token").isNotEmpty()) call(JSONObject().put("op", "discard").put("token", reply.string("token")))
        done("Version ${found.version} was not installed: $reason", reason)
      }
      if (reply.error() != 0) return@call fail(reply.string("description").ifEmpty { "its package could not be read." })
      val source = entry.optString("source")
      val identity = ExtensionsNative.identity(reply.string("manifest_json"), "summit-${found.pkg}", reply.string("verified_crx_id"))
      if (identity != found.identifier) return@call fail("the package is for another extension.")
      // The store's signature for this identity, and Mozilla's for this add-on (core, as on air/OS, #443).
      val problem = ExtensionsNative.packageProblem(source, identity, reply.string("verified_crx_id"), found.path,
        reply.string("xpi_signature"), reply.string("xpi_signer"), reply.string("xpi_signature_error"), true)
      if (problem.isNotEmpty()) return@call fail(problem)
      val version = reply.string("version")
      val fingerprint = reply.string("fingerprint")
      if (reply.string("token").isEmpty() || fingerprint.length != 64 || version.isEmpty())
        return@call fail("the prepared package is incomplete.")
      if (extension !in installed || !extension.loaded || !extension.enabled)
        return@call fail("the extension is no longer running.")
      if (ExtensionsNative.compareVersions(version, entry.optString("version")) <= 0)
        return@call fail("it is not newer than version ${entry.optString("version")}.")
      val permissions = reply.strings("permission")
      val origins = reply.strings("origin").filter { !it.startsWith("file:") || entry.optBoolean("allowFileURLs") }
      // More access than the person approved for the installed version waits for approval.
      val startupURL = ExtensionsNative.startupURL(reply.string("manifest_json"))
      val beyond = JSONArray(ExtensionsNative.accessBeyond(found.identifier, JSONArray(permissions).toString(), JSONArray(origins).toString(),
        extension.startupURL, startupURL))
      if (beyond.length() > 0 && found.approvedFingerprint != fingerprint) {
        call(JSONObject().put("op", "discard").put("token", reply.string("token")))
        val access = (0 until beyond.length()).map { beyond.getString(it) }
        waitingUpdates[found.identifier] = WaitingUpdate(version, access)
        waitingPaths[found.identifier] = found.copy(version = version, approvedFingerprint = fingerprint)
        updateNotes[found.identifier] = "Version $version is ready. It asks for more access: ${access.joinToString(", ")}."
        updateStatus = "${found.name} $version waits for your approval."
        respondUpdate(found.identifier, "update_available", version)
        updateQueue.removeFirstOrNull()
        installNextUpdate()
        return@call
      }
      respondUpdate(found.identifier, "update_available", version)
      // As on air/OS, only a verified update with all approvals gives
      // the running extension three seconds to save its state.
      call(JSONObject().put("op", "extensionsChanged").put("event", "update_available").put("extension", found.identifier)
        .put("json", JSONObject().put("version", version).toString()))
      handler.postDelayed({
        call(JSONObject().put("op", "setHostAccess").put("extension", found.identifier).put("changes", "{}")) access@{ access ->
          // The person may have changed grants, disabled or removed it during the event.
          val current = catalogEntry(found.identifier)
          if (access.error() != 0 || current == null || extension !in installed || !extension.loaded || !extension.enabled ||
            current.optString("package") != entry.optString("package") || current.optBoolean("allowFileURLs") != entry.optBoolean("allowFileURLs"))
            return@access fail("the installation or its access changed.")
          val grants = JSONObject(ExtensionsNative.updateGrants(found.identifier, JSONArray(permissions).toString(),
            JSONArray(origins).toString(), access.string("json")))
          if (options?.extension == found.identifier) closeOptions()
          call(JSONObject().put("op", "unload").put("extension", found.identifier)) {
            extension.loaded = false
            ExtensionsNative.updateSearchProvider(extension.identifier, "", "")
            val load = JSONObject().put("op", "load").put("token", reply.string("token")).put("purpose", "extensionUpdate")
              .put("uniqueIdentifier", found.identifier).put("expectedFingerprint", fingerprint)
              .put("permissions", grants.getJSONArray("permissions")).put("origins", grants.getJSONArray("origins"))
              .put("allowFileURLs", entry.optBoolean("allowFileURLs")).put("allowPrivateBrowsing", current.optBoolean("allowPrivateBrowsing"))
              .put("installation", found.pkg).put("order", entry.optLong("installationOrder").toString())
            call(load) loaded@{ loaded ->
              if (loaded.error() != 0) {
                val reason = loaded.string("description").ifEmpty { "error ${loaded.error()}" }
                // The installed version runs again.
                loadInstalled(extension) { refreshActions() }
                return@loaded done("Version ${found.version} did not start ($reason). Version ${entry.optString("version")} runs again.", reason)
              }
              val previous = entry.optString("version")
              val error = ExtensionsNative.replaceInstalled(found.identifier, JSONObject().put("name", reply.string("name"))
                .put("version", version).put("fingerprint", fingerprint)
                .put("source", ExtensionsNative.updateSource(reply.string("manifest_json"), identity, reply.string("verified_crx_id")).ifEmpty { source })
                .put("permissions", JSONArray(permissions)).put("origins", JSONArray(origins)).toString())
              installed.removeAll { it.identifier == found.identifier }
              reloadCatalog()
              installed.firstOrNull { it.identifier == found.identifier }?.let {
                it.loaded = true
                it.baseURL = loaded.string("base_url")
                reportActionPlacement(it.identifier)
                expectRules(it)
                it.startupURL = startupURL
                ExtensionsNative.updateSearchProvider(it.identifier, reply.string("manifest_json"), it.baseURL)
                reportExtensionChange("installed", it)
              }
              // Asking also saves what the update was granted.
              changeSiteAccess(found.identifier)
              refreshActions()
              updateStatus = "${found.name} was updated to version $version."
              done(if (error.isEmpty()) "Updated from version $previous." else "Version $version runs until Summit quits, but the update could not be saved: $error")
            }
          }
        }
      }, 3_000)
    }
  }

  /** management.onInstalled, onEnabled, onDisabled (NotifyExtensionsChanged). */
  private fun reportExtensionChange(event: String, extension: Installed) {
    if (!ready) return
    val info = ExtensionsNative.managementInfo(extension.identifier, extension.loaded && extension.enabled, extension.baseURL)
    if (info.isNotEmpty())
      call(JSONObject().put("op", "extensionsChanged").put("event", event).put("extension", extension.identifier).put("json", info))
  }

  /** Turns an installed extension on or off (management.setEnabled, the Extensions screen): kept in the catalog. */
  fun setExtensionEnabled(extension: Installed, enabled: Boolean, done: (Boolean) -> Unit = {}) {
    if (!ready) return done(false)
    if (extension.enabled == enabled && extension.loaded == enabled) return done(true)
    val error = ExtensionsNative.setEnabled(extension.identifier, enabled)
    if (error.isNotEmpty()) {
      Log.w(TAG, "turning ${extension.name} ${if (enabled) "on" else "off"}: $error")
      return done(false)
    }
    extension.enabled = enabled
    extension.blockingFault = null
    updateBlockingNotice()
    if (enabled) {
      extension.error = null
      loadInstalled(extension) {
        if (extension.loaded) {
          expectRules(extension)
          reportExtensionChange("enabled", extension)
        }
        done(extension.loaded)
      }
    } else {
      if (options?.extension == extension.identifier) closeOptions()
      call(JSONObject().put("op", "unload").put("extension", extension.identifier)) {
        extension.loaded = false
        ExtensionsNative.updateSearchProvider(extension.identifier, "", "")
        extension.baseURL = ""
        downloadUIHidden.remove(extension.identifier)
        refreshActions()
        reportExtensionChange("disabled", extension)
        done(true)
      }
    }
  }

  /** A page's download for chrome.downloads ("pageDownload": "started", "progress", "finished"). */
  private fun pageDownload(event: String, item: works.airos.summit.browser.Downloads.Item) {
    if (!ready) return
    val request = JSONObject().put("op", if (item.private) "privatePageDownload" else "pageDownload").put("event", event).put("download", item.id.toString())
      .put("url", item.url).put("finalUrl", item.finalUrl).put("path", item.path).put("mimeType", item.mimeType)
      .put("received", item.received.toDouble()).put("total", if (item.total > 0) item.total.toDouble() else -1.0)
    if (event == "finished") {
      request.put("result", when {
        item.state == "done" -> "succeeded"
        item.cancelled -> "cancelled"
        else -> "failed"
      }).put("error", item.error)
    }
    val reply = call(request)
    if (reply.has("error")) Log.w(TAG, "pageDownload: ${reply.optString("error")}")
  }

  /** downloads.setUiOptions({enabled: false}), by extension: no download toasts while any asks. */
  private val downloadUIHidden = HashSet<String>()

  private fun downloadsUICommand(fields: JSONObject, respond: Respond) {
    // downloads.getFileIcon: the icon of the app that opens the file's type.
    if (fields.has("icon_path")) {
      val dataURL = runCatching { fileIcon(File(fields.string("icon_path")), fields.int("size", 32)) }.getOrNull().orEmpty()
      respond("B_OK", emptyList(), "", JSONObject().put("dataURL", dataURL).toString())
      return
    }
    val extension = fields.string("extension_identifier")
    if (fields.bool("enabled", true)) downloadUIHidden.remove(extension) else downloadUIHidden.add(extension)
    respond("B_OK", emptyList(), "", "null")
  }

  private fun fileIcon(file: File, size: Int): String {
    val pm = context.packageManager
    val mimeType = browser.downloads.mimeTypeOf(file)
    val intent = android.content.Intent(android.content.Intent.ACTION_VIEW)
      .setDataAndType(android.net.Uri.fromFile(file), mimeType)
    val app = pm.queryIntentActivities(intent, android.content.pm.PackageManager.MATCH_DEFAULT_ONLY).firstOrNull()
    val icon = app?.loadIcon(pm) ?: context.contentResolver.getTypeInfo(mimeType).icon.loadDrawable(context) ?: return ""
    val pixels = size.coerceIn(16, 128)
    val bitmap = android.graphics.Bitmap.createBitmap(pixels, pixels, android.graphics.Bitmap.Config.ARGB_8888)
    icon.apply { setBounds(0, 0, pixels, pixels) }.draw(android.graphics.Canvas(bitmap))
    val out = java.io.ByteArrayOutputStream()
    bitmap.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, out)
    return "data:image/png;base64," + android.util.Base64.encodeToString(out.toByteArray(), android.util.Base64.NO_WRAP)
  }

  /** tabs.discard: the named tab, or the least recently shown one in the background (DISCARD_TAB). */
  private fun discardTab(fields: JSONObject, named: List<Tab>, respond: Respond) {
    val tab = if (fields.has("page_identifier")) named.firstOrNull()
      else browser.tabs.filter { !it.private && it.live && it !== browser.selected && !it.playingAudio }.minByOrNull { it.lastShown }
    when {
      tab == null && fields.has("page_identifier") -> respond("B_ENTRY_NOT_FOUND", emptyList(), "The tab is not open.", "")
      tab == null -> respond("B_NOT_ALLOWED", emptyList(), "There is no tab in the background to discard.", "")
      tab === browser.selected && browser.view != null -> respond("B_NOT_ALLOWED", emptyList(), "The tab shown cannot be discarded.", "")
      tab.live && tab.playingAudio -> respond("B_NOT_ALLOWED", emptyList(), "The tab is playing sound.", "")
      else -> {
        // A request needs its placeholder before replying. An already discarded
        // tab can return the same ID without publishing the whole window again.
        if (browser.discard(tab) || tab.placeholder == null) syncTabs()
        val page = pageIdOf(tab)
        if (page == 0L) respond("B_ERROR", emptyList(), "The tab could not be discarded.", "")
        else respond("B_OK", listOf(page), "", "")
      }
    }
  }

  // chrome.browsingData (BROWSING_DATA), as air/OS's BrowserWindow::BrowsingDataCommand: of normal browsing.
  private fun browsingDataCommand(fields: JSONObject, respond: Respond) {
    val method = fields.string("method")
    val arguments = runCatching { JSONObject(fields.string("arguments").ifEmpty { "{}" }) }.getOrNull()
      ?: return respond("B_BAD_VALUE", emptyList(), "invalid arguments", "")
    fun fail(error: String) = respond("B_BAD_VALUE", emptyList(), error, "null")
    fun done() = respond("B_OK", emptyList(), "", "null")
    val kinds = listOf("appcache", "cache", "cacheStorage", "cookies", "downloads", "fileSystems", "formData", "history",
      "indexedDB", "localStorage", "passwords", "pluginData", "serviceWorkers", "webSQL")
    if (method == "settings") {
      // Form data is what was typed into forms, kept while it is synced. Summit for Android keeps no plugin data or
      // WebSQL: removing them removes nothing. Passwords are not removed this way (as on air/OS).
      val removable = JSONObject()
      val none = JSONObject()
      for (kind in kinds) {
        removable.put(kind, kind != "passwords")
        none.put(kind, false)
      }
      respond("B_OK", emptyList(), "", JSONObject().put("options", JSONObject().put("since", 0))
        .put("dataToRemove", none).put("dataRemovalPermitted", removable).toString())
      return
    }
    if (method != "remove") return respond("B_NOT_SUPPORTED", emptyList(), "browsingData.$method is not supported.", "")
    val siteData = mapOf(
      "cookies" to listOf(WebsiteDataType.Cookies), "cache" to listOf(WebsiteDataType.Cache),
      "appcache" to listOf(WebsiteDataType.Cache), "localStorage" to listOf(WebsiteDataType.LocalStorage),
      "indexedDB" to listOf(WebsiteDataType.IndexedDB), "serviceWorkers" to listOf(WebsiteDataType.ServiceWorkers),
      "cacheStorage" to listOf(WebsiteDataType.CacheStorage), "fileSystems" to listOf(WebsiteDataType.FileSystem))
    val types = java.util.EnumSet.noneOf(WebsiteDataType::class.java)
    var history = false
    var downloads = false
    var formData = false
    val names = arguments.optJSONArray("types")?.let { a -> (0 until a.length()).map { a.optString(it) } }.orEmpty()
    for (name in names) {
      if (name == "passwords") return fail("Removing passwords is not supported; use Summit's Passwords.")
      siteData[name]?.let { types.addAll(it) }
      history = history || name == "history"
      downloads = downloads || name == "downloads"
      formData = formData || name == "formData"
    }
    fun list(key: String) = arguments.optJSONArray(key)?.let { a -> (0 until a.length()).map { a.optString(it) } }.orEmpty()
      .filter { it.isNotEmpty() }
    val hosts = list("hosts")
    val excludeHosts = list("excludeHosts")
    val filtered = hosts.isNotEmpty() || excludeHosts.isNotEmpty()
    if (filtered && (history || downloads || formData)) return fail("Origin filters only apply to cookies, caches and site storage.")
    // WebKit on Android cannot list the sites that have data, so it cannot remove all but some.
    if (excludeHosts.isNotEmpty() && types.isNotEmpty())
      return respond("B_NOT_SUPPORTED", emptyList(), "excludeOrigins is not supported in Summit for Android.", "")
    val sinceMillis = arguments.optDouble("since", 0.0).takeIf { !it.isNaN() && it > 0 } ?: 0.0
    val since = (sinceMillis / 1000).toLong()
    if (sinceMillis >= System.currentTimeMillis()) return done()
    // Cookies carry their own write dates (#541). The fallback for storage
    // without timestamps still needs the history before it goes.
    val timedCookies = sinceMillis > 0 && !filtered && types.remove(WebsiteDataType.Cookies)
    val visited = if (since > 0 && types.isNotEmpty() && !filtered) hostsVisitedSince(since) else emptyList()
    if (history) {
      val range = JSONObject()
      if (since > 0) range.put("startTime", sinceMillis).put("endTime", System.currentTimeMillis() + 86_400_000.0)
      val answer = JSONObject(SummitCore.browserData("history", if (since > 0) "deleteRange" else "deleteAll", range.toString()))
      browser.hardened.refreshFamiliarHosts()
      if (since > 0) SummitCore.clearOwnHistory(-1, since)
      browser.privacy.historyRemoved(all = since <= 0)
      val events = answer.optJSONArray("historyEvents") ?: JSONArray()
      for (i in 0 until events.length()) {
        val event = events.getJSONObject(i)
        call(JSONObject().put("op", "historyChanged").put("event", event.optString("event")).put("json", event.optString("json")))
      }
    }
    if (downloads) browser.downloads.clearFinished()
    if (formData) browser.privacy.clearForms(since)
    // Since Last Visit's pages are the sites' data, as their cookies are.
    if (timedCookies || WebsiteDataType.Cookies in types)
      works.airos.summit.browser.SinceLastVisit.forgetSiteData(hosts, if (filtered) 0 else since)
    val bounces = !filtered && (history || timedCookies || WebsiteDataType.Cookies in types)
    var pending = 1
    fun finished() {
      if (--pending > 0) return
      if (bounces) browser.privacy.clearBounces(since) { done() } else done()
    }
    if (types.isEmpty() && !timedCookies) return finished()
    val sites = when {
      hosts.isNotEmpty() -> hosts
      since > 0 -> visited
      else -> null
    }
    // A site (registrable domain) once, whichever of its hosts were named.
    val urls = sites?.map { "https://$it/" }?.filter { org.wpewebkit.wpeview.WebContext.getWebsiteDataSite(it).isNotEmpty() }
      ?.distinctBy { org.wpewebkit.wpeview.WebContext.getWebsiteDataSite(it) }
    for (webContext in browser.persistentContexts()) {
      if (timedCookies) {
        pending++
        webContext.clearWebsiteData(setOf(WebsiteDataType.Cookies), sinceMillis.toLong().coerceAtLeast(1)) { finished() }
      }
      if (types.isEmpty()) continue
      if (urls == null) {
        pending++
        webContext.clearWebsiteData(types) { finished() }
      } else for (url in urls) {
        pending++
        runCatching { webContext.clearWebsiteDataForSite(url, types) { finished() } }.onFailure { finished() }
      }
    }
    finished()
  }

  /** The hosts of the pages visited since (seconds since the epoch), from the history. */
  private fun hostsVisitedSince(since: Long): List<String> {
    val pages = JSONArray(SummitCore.history(0, -1))
    return (0 until pages.length()).map { pages.getJSONObject(it) }.filter { it.optLong("visited") >= since }
      .mapNotNull { android.net.Uri.parse(it.optString("url")).host }.distinct()
  }

  /** A normal tab is closing (Browser.close): recently closed for chrome.sessions. */
  /** A tab chrome.sessions records when it closes: not a popup's tab (a sign-in page), nor an empty one. */
  fun reopenable(tab: Tab) = tab.url.isNotEmpty() && tab.url != "about:blank" && tab.extensionWindow == 0L && !tab.extensionPage

  fun tabClosed(tab: Tab, index: Int) {
    if (!reopenable(tab)) return
    SummitCore.recordClosedTab(JSONArray().put(tab.closedRecord()).toString(), index)
    closedSessionsChanged()
  }

  /** Tabs closed together, recorded as one closed window. */
  fun tabsClosed(closed: List<Tab>) {
    SummitCore.recordClosedWindow(JSONArray(closed.map { it.closedRecord() }).toString())
    closedSessionsChanged()
  }

  /** chrome.sessions.onChanged, after a session was recorded or taken. */
  fun closedSessionsChanged() {
    if (ready) call(JSONObject().put("op", "sessionsChanged"))
  }

  private fun sessionsCommand(fields: JSONObject, respond: Respond) {
    val method = fields.string("method")
    val arguments = runCatching { JSONObject(fields.string("arguments").ifEmpty { "{}" }) }.getOrNull()
      ?: return respond("B_BAD_VALUE", emptyList(), "invalid arguments", "")
    if (method == "getRecentlyClosed") {
      val limit = arguments.optDouble("maxResults", 25.0).let { if (it.isNaN()) 25.0 else it }.coerceIn(0.0, 25.0).toInt()
      respond("B_OK", emptyList(), "", SummitCore.recentlyClosed(limit))
      return
    }
    if (method != "restore" && method != "forget") return respond("B_NOT_SUPPORTED", emptyList(), "sessions.$method is not supported.", "")
    val wanted = arguments.optString("sessionId")
    // Only what getRecentlyClosed names: not the tabs of containers (#818).
    val seen = JSONArray(SummitCore.recentlyClosed(25))
    val ids = (0 until seen.length()).flatMap { i ->
      val window = seen.getJSONObject(i).optJSONObject("window") ?: return@flatMap listOf(seen.getJSONObject(i).getJSONObject("tab").optString("sessionId"))
      val tabs = window.getJSONArray("tabs")
      listOf(window.optString("sessionId")) + (0 until tabs.length()).map { tabs.getJSONObject(it).optString("sessionId") }
    }
    val stored = (if (wanted.isEmpty()) ids.firstOrNull() else wanted.takeIf { it in ids })?.let { SummitCore.takeClosedSession(it) }.orEmpty()
    // The "Tab closed" bar would reopen other tabs than the ones it named.
    browser.forgetClosedTabs()
    if (stored.isEmpty()) return respond("B_BAD_VALUE", emptyList(),
      if (wanted.isEmpty()) "There are no recently closed sessions." else "Could not find a session with that id.", "null")
    SummitCore.save()
    val taken = JSONObject(stored)
    val names = taken.remove("names") as? JSONArray
    call(JSONObject().put("op", "sessionsChanged"))
    if (method == "forget") return respond("B_OK", emptyList(), "", "null")
    val tabs = taken.optJSONObject("window")?.optJSONArray("tabs")
    // The back/forward list is the browser's: the extension's answer has none of it.
    fun open(entry: JSONObject, select: Boolean) = browser.openTab(entry.getString("url"), select, state = Tab.stateOf(entry.remove("state")))
    val opened = if (tabs == null) listOf(open(taken.getJSONObject("tab"), true))
      else List(tabs.length()) { i -> open(tabs.getJSONObject(i), i == 0) }
    opened.forEachIndexed { i, tab ->
      tab.takeLabel(names?.optJSONObject(i))
      browser.takePlace(tab, names?.optJSONObject(i))
    }
    browser.groups.arrange()
    syncTabs()
    taken.put("lastModified", System.currentTimeMillis() / 1000)
    respond("B_OK", opened.map(::pageIdOf), "", taken.toString())
  }

  // chrome.management (MANAGEMENT), as air/OS's ManagementCommand (src/main.cpp).
  private fun managementCommand(fields: JSONObject, respond: Respond) {
    val method = fields.string("method")
    val caller = fields.string("extension_identifier")
    val arguments = runCatching { JSONObject(fields.string("arguments").ifEmpty { "{}" }) }.getOrNull()
      ?: return respond("B_BAD_VALUE", emptyList(), "invalid arguments", "")
    fun answer(data: String) = respond("B_OK", emptyList(), "", data)
    fun fail(status: String, error: String) = respond(status, emptyList(), error, "")
    fun find(id: String) = installed.firstOrNull { it.identifier == id }
    fun info(extension: Installed) = ExtensionsNative.managementInfo(extension.identifier, extension.loaded && extension.enabled, extension.baseURL)
    fun notFound(id: String) = fail("B_ENTRY_NOT_FOUND", "Failed to find extension with id $id.")
    when (method) {
      "get", "getSelf" -> {
        val id = if (method == "getSelf") caller else arguments.optString("id")
        val text = find(id)?.let { info(it) }.orEmpty()
        if (text.isEmpty()) notFound(id) else answer(text)
      }
      "getAll" -> {
        val list = JSONArray()
        for (extension in installed) info(extension).takeIf { it.isNotEmpty() }?.let { list.put(JSONObject(it)) }
        answer(list.toString())
      }
      "setEnabled" -> {
        val id = arguments.optString("id")
        val extension = find(id) ?: return notFound(id)
        if (id == caller) return fail("B_NOT_ALLOWED", "An extension cannot change its own enabled state.")
        setExtensionEnabled(extension, arguments.optBoolean("enabled", true)) { done ->
          if (done) answer("null") else fail("B_BUSY", "The extensions are busy; try again.")
        }
      }
      "uninstall", "uninstallSelf" -> {
        val id = if (method == "uninstallSelf") caller else arguments.optString("id")
        val extension = find(id) ?: return notFound(id)
        val self = id == caller
        if (method == "uninstallSelf" && !arguments.optBoolean("showConfirmDialog")) {
          // Its pages go away with it: answer first.
          answer("null")
          remove(extension)
          return
        }
        val asking = find(caller)
        val question = if (!self && asking != null) "“${asking.name}” would like to remove “${extension.name}”."
          else "Remove “${extension.name}”?"
        removalPrompt = RemovalPrompt(question) { removing ->
          removalPrompt = null
          if (!removing) fail("B_CANCELED", "Extension $id uninstall canceled by user.")
          else {
            if (self) answer("null")
            remove(extension) { removed -> if (!self) { if (removed) answer("null") else fail("B_ERROR", "The extension could not be removed.") } }
          }
        }
      }
      "getPermissionWarningsById", "getPermissionWarningsByManifest" -> {
        val warnings = if (method == "getPermissionWarningsById") ExtensionsNative.permissionWarnings(arguments.optString("id"), "")
          else ExtensionsNative.permissionWarnings("", arguments.optString("manifest"))
        if (warnings.startsWith("{")) {
          val error = JSONObject(warnings).optString("error")
          fail(if (error.startsWith("Failed to find")) "B_ENTRY_NOT_FOUND" else "B_BAD_VALUE", error)
        } else answer(warnings)
      }
      "setUninstallURL" -> {
        if (find(caller) == null) return fail("B_ENTRY_NOT_FOUND", "The extension is not installed.")
        val error = ExtensionsNative.setUninstallURL(caller, arguments.optString("url"))
        if (error.isNotEmpty()) fail("B_ERROR", error) else answer("null")
      }
      // runtime.requestUpdateCheck (#481): a look at its store now, at most once a minute.
      "requestUpdateCheck" -> requestUpdateCheck(caller) { status, version ->
        answer(JSONObject().put("status", status).apply { if (version.isNotEmpty()) put("version", version) }.toString())
      }
      else -> fail("B_NOT_SUPPORTED", "management.$method is not supported.")
    }
  }

  // ---------------------------------------------------------------- engine events

  fun onEvent(event: JSONObject) {
    if (Log.isLoggable(TAG, Log.DEBUG) || works.airos.summit.BuildConfig.DEBUG) Log.d(TAG, "engine: ${event.toString().take(600)}")
    val fields = event.optJSONObject("fields") ?: JSONObject()
    when (event.optString("target")) {
      REPLY_TARGET -> {
        val id = fields.string("identifier").toLongOrNull() ?: return
        replies.remove(id)?.invoke(fields)
      }
      ACTION_TARGET -> when (event.optLong("what")) {
        POPUP_SHOW -> handler.post { showPopup(fields) }
        POPUP_CLOSE -> handler.post {
          popup?.let { if (it.extension == fields.string("extension_identifier") && it.context == fields.string("context_identifier")) destroyPopup() }
        }
        NOTIFICATION -> handler.post { notifications.handle(fields) { fields.string(it) } }
        CONTEXT_MENU_REFRESH -> handler.post {
          val items = runCatching { parseMenus(org.json.JSONArray(fields.string("items"))) }.getOrDefault(emptyList())
          browser.contextMenu?.let { browser.contextMenu = Browser.ContextMenu(it.tab, it.menu, items) }
        }
        else -> handler.post { refreshActions() }
      }
      DOWNLOADS_TARGET -> {
        val path = fields.string("path")
        when (event.optLong("what")) {
          BrowserCodes.DOWNLOAD_FINISHED.toLong() ->
            if (fields.optJSONArray("result")?.optLong(0) == BrowserCodes.DOWNLOAD_SUCCEEDED.toLong() && path.isNotEmpty())
              handler.post { browser.downloads.publishExtensionDownload(File(path)) }
          DOWNLOAD_OPEN -> handler.post {
            if (fields.string("operation") == "open") browser.downloads.open(File(path)) else browser.downloads.showAll()
          }
          DOWNLOAD_CANCEL -> handler.post { browser.downloads.cancel(fields.string("download").toLongOrNull() ?: 0) }
        }
      }
      PERMISSION_TARGET -> when (event.optLong("what")) {
        BrowserCodes.EXTENSION_PERMISSION_REQUESTED.toLong() -> handler.post { askForAccess(fields) }
        BrowserCodes.EXTENSION_PERMISSION_CANCELLED.toLong() -> handler.post {
          accessQuestions.remove(fields.string("identifier"))?.let { browser.withdraw(it) }
        }
      }
      BROWSER_TARGET -> when (event.optLong("what")) {
        BrowserCodes.BROWSER_COMMAND.toLong() -> browserCommand(fields)
        // A page made for an extension went to a web page: show it in a normal page.
        BrowserCodes.EXTERNAL_NAVIGATION_REQUESTED.toLong() -> {
          val page = fields.string("page_identifier").toLongOrNull() ?: 0
          val url = fields.string("url")
          browser.tabs.firstOrNull { pageIdOf(it) == page }?.let { tab -> handler.post { browser.go(url, tab) } }
        }
        PRIVACY_CHANGED -> handler.post {
          webRTCController = SummitCore.extensionPrivacy(fields.string("regular"), fields.string("private"))
          applyWebRTCPolicy()
          reapplyNetwork()
        }
        PROXY_CHANGED -> handler.post {
          proxyRegular = fields.string("regular")
          proxyPrivate = fields.string("private")
          val proxies = (if (proxyRegular.isEmpty()) "" else "r") + (if (proxyPrivate.isEmpty()) "" else "p")
          // Not while others are still to start: they may have one too.
          if (proxies != savedProxies && (!proxyMayCome || proxies.length > savedProxies.length)) {
            savedProxies = proxies
            runCatching { savedProxiesFile.writeText(proxies) }.onFailure { Log.w(TAG, "extensions' proxies not noted", it) }
          }
          reapplyProxy(fields.string("regular_extension"), fields.string("private_extension"))
          browser.loadWaiting()
        }
      }
    }
  }

  /** An extension asks the browser to change its tabs (the BROWSER_* commands of WebKitContext.h). */
  private fun browserCommand(fields: JSONObject) {
    val identifier = fields.string("identifier")
    fun respond(status: String, pages: List<Long> = emptyList(), error: String = "", data: String = "") {
      val request = JSONObject().put("op", "respond").put("identifier", identifier).put("status", status)
        .put("error", error).put("pages", JSONArray(pages.map { it.toString() }))
      if (data.isNotEmpty()) request.put("data", data)
      call(request)
    }
    val privateAllowed = installed.any { it.identifier == fields.string("extension_identifier") && it.allowPrivateBrowsing }
    fun accessible(tab: Tab) = !tab.isolated && (!tab.private || privateAllowed)
    fun tabsNamed(field: String): List<Tab> {
      val ids = fields.optJSONArray("${field}_identifier")?.let { a -> (0 until a.length()).map { a.optString(it).toLongOrNull() ?: 0 } }
        ?: emptyList()
      return browser.tabs.filter { accessible(it) && pageIdOf(it) in ids }
    }
    val pageTabs = tabsNamed("page")
    when (fields.int("command")) {
      BrowserCodes.BROWSER_OPEN_TAB -> {
        val url = fields.string("url").let { if (it.isEmpty()) "" else SummitCore.resolve(it).url }
        val window = fields.windowNamed()
        val target = browser.tabs.firstOrNull { it.windowTarget == window && accessible(it) }
        if (window != 0L && window != WINDOW && target == null) {
          respond("B_ENTRY_NOT_FOUND", error = "The window is unavailable.")
          return
        }
        val tab = browser.openTab(url, select = fields.bool("active", true),
          extensionWindow = target?.extensionWindow ?: 0L, focusWindow = false, private = target?.private == true)
        syncTabs()
        val created = pageIdOf(tab)
        respond("B_OK", if (created != 0L) listOf(created) else emptyList())
      }
      BrowserCodes.BROWSER_CLOSE_TABS -> {
        browser.closeTabs(pageTabs, clearHighlightsOnActiveClose = fields.bool("clear_highlights_on_active_close"))
        respond("B_OK")
      }
      BrowserCodes.BROWSER_ACTIVATE_TAB -> {
        val target = pageTabs.firstOrNull()
        val members = tabsNamed("highlighted_page")
        val count = fields.optJSONArray("highlighted_page_identifier")?.length() ?: 0
        if (target == null || members.size != count || members.any { it.extensionWindow != target.extensionWindow || it.private != target.private }) {
          respond("B_ENTRY_NOT_FOUND")
        } else {
          if (fields.has("highlight_tab")) {
            val tabs = browser.tabs.filter { it.private == target.private && it.extensionWindow == target.extensionWindow }
            val active = tabs.firstOrNull { it.activeInWindow } ?: tabs.first()
            val current = tabs.filter { it === active || it.highlighted }.map { it.id }.toLongArray()
            val selection = SummitCore.updateTabHighlight(current, active.id, target.id, fields.bool("highlight_tab"),
              fields.bool("activate_highlight", true), fields.bool("keep_last_highlight"))
            if (selection.isEmpty()) { respond("B_BAD_VALUE", error = "Cannot unhighlight all tabs."); return }
            val ids = selection.toSet()
            browser.select(tabs.first { it.id == selection.first() }, tabs.filter { it.id in ids }.toSet(), focusWindow = false)
          } else browser.select(target, members.toSet(), focusWindow = false)
          syncTabs()
          respond("B_OK")
        }
      }
      BrowserCodes.BROWSER_NAVIGATE_TAB -> {
        pageTabs.firstOrNull()?.let { browser.go(fields.string("url"), it) }
        respond(if (pageTabs.isEmpty()) "B_ENTRY_NOT_FOUND" else "B_OK")
      }
      BrowserCodes.BROWSER_RELOAD_TAB -> {
        pageTabs.firstOrNull()?.page?.let { if (fields.bool("bypass_cache")) it.reloadBypassingCache() else it.reload() }
        respond("B_OK")
      }
      BrowserCodes.BROWSER_GO_BACK -> {
        pageTabs.firstOrNull()?.page?.goBack()
        respond("B_OK")
      }
      BrowserCodes.BROWSER_GO_FORWARD -> {
        pageTabs.firstOrNull()?.page?.goForward()
        respond("B_OK")
      }
      // chrome.history and chrome.bookmarks, answered by the shared core as on air/OS.
      BrowserCodes.BROWSER_HISTORY, BrowserCodes.BROWSER_BOOKMARKS -> {
        val kind = if (fields.int("command") == BrowserCodes.BROWSER_HISTORY) "history" else "bookmarks"
        val answer = JSONObject(SummitCore.browserData(kind, fields.string("method"), fields.string("arguments").ifEmpty { "{}" }))
        if (works.airos.summit.BuildConfig.DEBUG) Log.d(TAG, "$kind.${fields.string("method")}: ${answer.toString().take(300)}")
        val history = answer.optJSONArray("historyEvents") ?: JSONArray()
        val bookmarkEvents = answer.optJSONArray("bookmarkEvents")?.length() ?: 0
        if (bookmarkEvents > 0) browser.bookmarksVersion++
        if (history.length() > 0 || bookmarkEvents > 0)
          browser.hardened.refreshFamiliarHosts()
        if (history.length() > 0 && fields.string("method").startsWith("delete"))
          browser.privacy.historyRemoved(all = fields.string("method") == "deleteAll")
        for (i in 0 until history.length()) {
          val event = history.getJSONObject(i)
          call(JSONObject().put("op", "historyChanged").put("event", event.optString("event")).put("json", event.optString("json")))
        }
        // Extensions hear of bookmark changes before the answer, as in Chrome.
        forwardBookmarkEvents(answer.optJSONArray("bookmarkEvents"))
        respond(answer.optString("status", "B_ERROR"), error = answer.optString("error"), data = answer.optString("data"))
      }
      // windows.create: Android's Summit has one window, so its pages open as tabs there.
      BrowserCodes.BROWSER_OPEN_WINDOW -> {
        val urls = fields.optJSONArray("url")?.let { a -> (0 until a.length()).map { a.optString(it) } }.orEmpty()
          .filter { it.isNotEmpty() }.map { SummitCore.resolve(it).url }
        var select = fields.bool("focused", true)
        // A popup (identity.launchWebAuthFlow's sign-in page, windows.create({type: "popup"})) is one tab that
        // extensions see as a window of its own, which windows.remove closes.
        val private = fields.bool("private")
        if (private && !privateAllowed) {
          respond("B_NOT_ALLOWED", error = "This extension cannot open private tabs.")
          return
        }
        val popup = fields.string("type") == "popup"
        val window = if (popup) nextPopupWindow++ else 0L
        val created = (if (popup) urls.take(1) else urls).ifEmpty { listOf("") }.map { url ->
          browser.openTab(url, select, if (fields.bool("with_opener")) identifier else "", extensionWindow = window, private = private).also { select = false }
        }
        syncTabs()
        respond("B_OK", created.map { pageIdOf(it) }.filter { it != 0L })
      }
      BrowserCodes.BROWSER_CLOSE_WINDOW -> {
        val window = fields.windowNamed()
        val windowTabs = browser.tabs.filter { window != WINDOW && it.windowTarget == window && accessible(it) }
        if (windowTabs.isEmpty()) respond("B_NOT_ALLOWED", error = "Extensions cannot close the last browser window.")
        else {
          browser.closeTabs(windowTabs)
          respond("B_OK")
        }
      }
      BrowserCodes.BROWSER_FOCUS_WINDOW -> {
        val window = fields.windowNamed()
        val members = browser.tabs.filter { it.windowTarget == window && accessible(it) }
        (members.firstOrNull { it.activeInWindow } ?: members.firstOrNull())?.let { browser.select(it) }
        syncTabs()
        respond("B_OK")
      }
      BrowserCodes.BROWSER_SET_WINDOW_FRAME -> respond("B_OK")
      // The one window fills the screen (or its part of a split screen) as Android places it.
      BrowserCodes.BROWSER_SET_WINDOW_STATE -> respond("B_NOT_SUPPORTED",
        error = "Summit for Android has one window, which Android places: its state cannot change.")
      BrowserCodes.BROWSER_MOVE_TAB -> {
        val tab = pageTabs.firstOrNull()
        if (tab == null) respond("B_ENTRY_NOT_FOUND", error = "The tab is not open in this window.")
        else {
          browser.moveTab(tab, fields.int("index", -1))
          syncTabs()
          respond("B_OK")
        }
      }
      BrowserCodes.BROWSER_SEARCH -> {
        val search = JSONObject(SummitCore.extensionSearch(fields.string("method"), fields.string("arguments").ifEmpty { "{}" }))
        val url = search.optString("url")
        if (url.isEmpty()) respond(search.optString("status", "B_ERROR"), error = search.optString("error"), data = search.optString("data"))
        else {
          when (search.optString("disposition")) {
            "NEW_TAB", "NEW_WINDOW" -> browser.openTab(url, true)
            else -> {
              val target = pageTabs.firstOrNull() ?: browser.selected?.takeIf(::accessible) ?: browser.tabs.firstOrNull(::accessible)
              if (target != null) browser.go(url, target) else browser.openTab(url, true)
            }
          }
          respond("B_OK", data = "null")
          syncTabs()
        }
      }
      BrowserCodes.BROWSER_DETECT_LANGUAGE -> respond("B_OK", data = SummitCore.detectLanguage(fields.string("text")))
      // Chrome's favicon permission (chrome-extension://ID/_favicon/?pageUrl=): the icon tabs show.
      BrowserCodes.BROWSER_FAVICON -> {
        val pageUrl = fields.string("page_url")
        val bitmap = browser.tabs.firstOrNull { it.url == pageUrl }?.page?.getFavicon(64)
        val dataURL = bitmap?.let {
          val out = java.io.ByteArrayOutputStream()
          it.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, out)
          "data:image/png;base64," + android.util.Base64.encodeToString(out.toByteArray(), android.util.Base64.NO_WRAP)
        }.orEmpty()
        respond("B_OK", data = JSONObject().put("dataURL", dataURL).toString())
      }
      BrowserCodes.BROWSER_SET_ZOOM -> {
        val tab = pageTabs.firstOrNull()
        // A discarded tab's placeholder becomes its page when it is shown, keeping the zoom.
        val page = tab?.let { it.page ?: it.placeholder }
        val zoom = (fields.first("zoom") as? Number)?.toDouble() ?: 0.0
        when {
          tab == null -> respond("B_ENTRY_NOT_FOUND", error = "The tab is not open.")
          tab.zoomMode == "disabled" -> respond("B_NOT_ALLOWED", error = "Zooming is turned off for this tab.")
          page == null || !ExtensionsNative.setPageZoom(page.engineHandle, zoom) ->
            respond("B_NOT_SUPPORTED", error = "This version of Summit cannot zoom pages.")
          else -> {
            // Kept for the site, as the person's own (#950).
            if (tab.page != null) browser.setZoom(tab, if (zoom > 0) zoom else 1.0)
            respond("B_OK")
          }
        }
      }
      BrowserCodes.BROWSER_SET_PINNED -> {
        val tab = pageTabs.firstOrNull()
        if (tab == null) respond("B_ENTRY_NOT_FOUND", error = "The tab is not open.")
        else {
          browser.setPinned(tab, fields.bool("pinned"))
          syncTabs()
          respond("B_OK")
        }
      }
      BrowserCodes.BROWSER_DISCARD_TAB -> discardTab(fields, pageTabs, ::respond)
      BrowserCodes.BROWSER_SET_READER -> {
        // tabs.toggleReaderMode (#639): for the shown tab, as on air/OS.
        val tab = pageTabs.firstOrNull()
        val active = fields.first("active") as? Boolean ?: true
        when {
          tab == null || tab !== browser.selected ->
            respond("B_NOT_ALLOWED", error = "Reader view can only be switched for the shown tab.")
          active && !tab.readerAvailable -> respond("B_NOT_ALLOWED", error = "The page has no article for Reader view.")
          else -> {
            if (active != tab.readerActive) browser.reader.toggle(tab)
            respond("B_OK")
          }
        }
      }
      BrowserCodes.BROWSER_BROWSING_DATA -> browsingDataCommand(fields, ::respond)
      BrowserCodes.BROWSER_SESSIONS -> sessionsCommand(fields, ::respond)
      BrowserCodes.BROWSER_DOWNLOADS_UI -> downloadsUICommand(fields, ::respond)
      BrowserCodes.BROWSER_MANAGEMENT -> managementCommand(fields, ::respond)
      BrowserCodes.BROWSER_TABS -> tabsCommand(fields, ::respond)
      // No counterparts in the Android interface (as Firefox for Android): errors extensions can catch.
      BrowserCodes.BROWSER_SIDEBAR -> when (fields.string("method")) {
        "isOpen" -> respond("B_OK", data = "false")
        "close" -> respond("B_OK", data = "null")
        else -> respond("B_NOT_SUPPORTED", error = "Summit for Android has no sidebar.")
      }
      BrowserCodes.BROWSER_TAB_GROUPS -> respond("B_NOT_SUPPORTED", error = "Summit for Android has no tab groups.")
      // devtools.*: there is no developer tools window to host extensions' pages,
      // so a devtools_page never opens; a command is refused at once, not left waiting.
      BrowserCodes.BROWSER_DEVTOOLS -> respond("B_NOT_SUPPORTED", error = "Summit on Android has no developer tools window for extensions")
      // The browser's parts extensions reach (#391, #392, #389): no keyword
      // mode in the address bar and no extension theme on Android; kept as
      // accepted, as on Linux. No shortcut settings.
      BrowserCodes.BROWSER_EXTENSION_UI -> {
        val method = fields.string("method")
        if (method == "openOptionsPage") {
          val url = JSONObject(fields.string("arguments")).getString("url")
          if (openOptions(fields.string("extension_identifier"), url)) respond("B_OK", data = "null")
          else respond("B_NOT_ALLOWED", error = "The extension options could not be opened.")
        } else if (method == "theme.update" || method == "theme.reset") {
          val window = fields.windowNamed()
          val arguments = fields.string("arguments")
          val rgba = JSONObject(arguments).optJSONObject("rgba")
          val imagePath = ExtensionsNative.themeFramePath(arguments)
          val image = if (imagePath.isEmpty()) null else ExtensionsNative.packageFile(fields.string("extension_identifier"), imagePath)?.let {
            BitmapFactory.decodeByteArray(it, 0, it.size)
          }
          val colors = rgba?.keys()?.asSequence()?.associateWith { Integer.rotateRight(rgba.getLong(it).toInt(), 8) }.orEmpty()
          val theme = ToolbarTheme(colors, image)
          if (window == 0L) {
            windowThemes.clear()
            globalTheme = theme
          } else if (method == "theme.reset") windowThemes.remove(window)
          else windowThemes[window] = theme
          respond("B_OK", data = "null")
        } else if (method.startsWith("omnibox.")) respond("B_OK", data = "null")
        else respond("B_NOT_SUPPORTED", error = "Summit for Android has no extension keyboard shortcut settings.")
      }
      else -> respond("B_NOT_SUPPORTED", error = "not supported on Android yet")
    }
  }

  /**
   * The TABS browser command (WebKitContext.h): what extensions ask of tabs and windows beyond the basic commands,
   * as far as the Android interface has it.
   */
  private fun tabsCommand(fields: JSONObject, respond: (String, List<Long>, String, String) -> Unit) {
    val method = fields.string("method")
    val arguments = runCatching { JSONObject(fields.string("arguments").ifEmpty { "{}" }) }.getOrDefault(JSONObject())
    val ids = fields.strings("page_identifier").mapNotNull { it.toLongOrNull() }
    val views = ids.mapNotNull { id -> browser.tabs.firstOrNull { pageIdOf(it) == id } }
    fun ok() = respond("B_OK", emptyList(), "", "null")
    fun refuse(error: String) = respond("B_NOT_SUPPORTED", emptyList(), error, "")
    when (method) {
      "autoDiscardable" -> {
        views.forEach { it.autoDiscardable = arguments.optBoolean("value", true) }
        browser.scheduleBudgetCheck()
        ok()
      }
      "successors" -> {
        // A parallel list: the page each view selects when it closes while shown (0: none).
        val successors = fields.strings("successor_page_identifier").map { it.toLongOrNull() ?: 0L }
        views.forEachIndexed { i, tab ->
          val page = successors.getOrElse(i) { 0L }
          tab.successorId = browser.tabs.firstOrNull { page != 0L && pageIdOf(it) == page && it.private == tab.private }?.id ?: 0L
        }
        ok()
      }
      "zoomSettings" -> {
        val mode = arguments.optString("mode")
        if (mode !in listOf("automatic", "manual", "disabled")) respond("B_BAD_VALUE", emptyList(), "Unknown zoom mode.", "")
        else { views.forEach { it.zoomMode = mode }; ok() }
      }
      // Kept by the engine while Summit runs; not restored after a restart on Android yet.
      "sessionValue" -> ok()
      // One window, whose title Android shows nowhere.
      "titlePreface" -> ok()
      "windowAttention" -> {
        browser.setWindowAttention(arguments.optBoolean("drawAttention"))
        ok()
      }
      "unfocus" -> refuse("Summit for Android has one window.")
      "hide", "show" -> refuse("Summit for Android cannot hide tabs.")
      "print", "printPreview" -> if (views.firstOrNull()?.let { browser.printing.print(it) } == true) ok() else refuse("This page cannot be printed now.")
      "saveAsPDF" -> refuse("On Android, a page is saved as PDF in the print dialog.")
      "split", "unsplit" -> refuse("Summit for Android has no split view.")
      else -> refuse("tabs.$method is not supported on Android.")
    }
  }

  /** The window a command names ("window": {"target"}, as setWindowTabs numbered it), or 0. */
  private fun JSONObject.windowNamed(): Long =
    (first("window") as? JSONObject)?.optString("target")?.toLongOrNull() ?: 0L

}

/** Answers a browser command: status, created pages, error and data (JSON). */
private typealias Respond = (status: String, pages: List<Long>, error: String, data: String) -> Unit

// BMessage fields arrive as lists of values (NativeBrowserCommand::toJSON).
private fun JSONObject.first(name: String): Any? = optJSONArray(name)?.opt(0)
private fun JSONObject.string(name: String): String = first(name)?.toString() ?: ""
private fun JSONObject.strings(name: String): List<String> =
  optJSONArray(name)?.let { a -> (0 until a.length()).map { a.optString(it) } } ?: emptyList()
private fun JSONObject.int(name: String, default: Int = 0): Int = (first(name) as? Number)?.toInt() ?: string(name).toIntOrNull() ?: default
private fun JSONObject.bool(name: String, default: Boolean = false): Boolean = first(name) as? Boolean ?: default
private fun JSONObject.error(): Int = int("error")
private fun JSONObject.objects(name: String): List<JSONObject> =
  optJSONArray(name)?.let { a -> (0 until a.length()).mapNotNull { a.optJSONObject(it)?.optJSONObject("fields") } } ?: emptyList()
