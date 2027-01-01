package works.airos.summit.browser

import android.app.Activity
import android.app.ActivityManager
import android.content.ComponentCallbacks2
import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.asImageBitmap
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpe.WPERuntime
import org.wpewebkit.wpeview.WPEDownload
import org.wpewebkit.wpeview.WPENotification
import org.wpewebkit.wpeview.WPEPermissionRequest
import org.wpewebkit.wpeview.WPEResourceError
import org.wpewebkit.wpeview.WPEResourceRequest
import org.wpewebkit.wpeview.WebChromeClient
import org.wpewebkit.wpeview.WebContext
import org.wpewebkit.wpeview.WebPage
import org.wpewebkit.wpeview.WebPageChromeClient
import org.wpewebkit.wpeview.WebPageClient
import org.wpewebkit.wpeview.WebSettings
import org.wpewebkit.wpeview.WebView
import works.airos.summit.core.SummitCore
import works.airos.summit.extensions.ExtensionsNative

/**
 * The browser: tabs, the engine contexts their pages run in, and how much of
 * the device they may use.
 *
 * Each tab owns a [WebPage]; one [WebView] (the activity's) shows the selected
 * tab's page. Pages need no activity, so they survive the activity being
 * rebuilt.
 *
 * Resource policy (the "lean" part):
 * - At most [maxLivePages] pages exist at once, chosen from the device's RAM;
 *   showing another discards the least recently shown page. A discarded tab
 *   keeps its back/forward list ([WebPage.saveState]), title and picture, and
 *   loads again when shown.
 * - Only the shown page is in a window; the engine treats the others as
 *   hidden (no painting, throttled timers and animation frames).
 * - Android's memory pressure discards every page but the shown one, and
 *   after [BACKGROUND_DISCARD_MS] in the background, that one too, so an idle
 *   Summit holds no web processes. Pages playing sound are kept.
 * - Private tabs live in an ephemeral engine context, destroyed with the last
 *   private tab, taking their cookies, storage and cache with it.
 * - Tor tabs (#357) are private tabs of a third ephemeral context, the Tor
 *   session: every request goes through Summit's own tor with circuits per
 *   site, and tor runs only while there are Tor tabs.
 */
class Browser private constructor(private val appContext: Context) {
  companion object {
    /** The address of the page of new Tor tabs (tor's progress, then its search). */
    const val TOR_PAGE = "summit:tor"
    // After the first page.
    private const val SIGN_INS_CHECK_MS = 5000L
    /** Tor tabs search with DuckDuckGo's onion service, as Brave's and air/OS's do (core tor::kTorSearchPrefix). */
    private const val TOR_SEARCH = "https://duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion/?q="
    private const val TAG = "Summit"
    const val BACKGROUND_DISCARD_MS = 5 * 60 * 1000L
    private const val PICTURE_WIDTH = 480
    private const val PICTURE_HEIGHT = 960
    /** CSS pixels the page scrolls down (up) in one direction before the toolbars hide (come back). */
    private const val TOOLBARS_HIDE_AFTER = 40
    private const val TOOLBARS_SHOW_AFTER = 30
    /** Near the top of the page the toolbars are always shown. */
    private const val TOOLBARS_TOP = 8
    /**
     * After the toolbars hide or come back the page's view changes size, which can move its scroll position (at the
     * bottom of a page, by the toolbars' height): scrolling that soon after is not the person's.
     */
    private const val TOOLBARS_SETTLE_MS = 700L
    /** How long after fullscreen the page may still be laid out and scrolled back to its place. */
    private const val FULLSCREEN_SETTLE_MS = 1500L
    /** How long scrolling must have stopped before the page lays out again for the toolbars' new place. */
    private const val COVER_SETTLE_MS = 250L
    /** How soon after a change of the tabs the session is saved (Firefox saves it every 15 s). */
    private const val SESSION_SAVE_DELAY_MS = 3000L
    /** How long the page must have stopped scrolling before a selection's handles come back. */
    /** Tabs that wait to load (#1301) look this often whether a web process has ended meanwhile. */
    private const val WAITING_TABS_MS = 500L
    private const val TEXT_SELECTION_SETTLE_MS = 150L
    /** Browser.reloadForLayout: true once the page is on its way to replace itself. */
    private const val RELOAD_FOR_LAYOUT = """(() => {
      const href = location.href;
      const go = () => location.replace(href);
      fetch(href, { cache: 'reload', credentials: 'include' }).then(go, go);
      return true;
    })()"""
    /** Browser.revealFocusedField: the focused field (in shadow trees too) scrolls into view, if it is out of it. */
    private const val REVEAL_FIELD = """(() => {
      let e = document.activeElement;
      while (e && e.shadowRoot && e.shadowRoot.activeElement) e = e.shadowRoot.activeElement;
      if (!e || e === document.body || e === document.documentElement) return false;
      const field = e.isContentEditable || e.tagName === 'TEXTAREA' || e.tagName === 'SELECT' ||
        (e.tagName === 'INPUT' && !/^(button|submit|reset|checkbox|radio|range|color|file|image|hidden)$/i.test(e.type));
      if (!field && e.tagName !== 'IFRAME') return false;
      const r = e.getBoundingClientRect(), v = window.visualViewport;
      const top = v ? v.offsetTop : 0, bottom = top + (v ? v.height : innerHeight);
      if (r.top >= top && r.bottom <= bottom) return false;
      e.scrollIntoView({ block: r.height > bottom - top ? 'start' : 'nearest', inline: 'nearest' });
      return true;
    })()"""
    /** The token of fullscreenOrientation's pending checks. */
    private val FULLSCREEN_ORIENTATION = Any()
    /** The shape of the fullscreen element's video: "landscape", "portrait" or "none" (not known yet, or no video). */
    private const val FULLSCREEN_SHAPE = """(() => {
      const e = document.fullscreenElement || document.webkitFullscreenElement;
      if (!e) return 'none';
      const v = e instanceof HTMLVideoElement ? e : e.querySelector('video');
      if (v && v.videoWidth && v.videoHeight) return v.videoWidth > v.videoHeight ? 'landscape' : 'portrait';
      return e instanceof HTMLIFrameElement ? 'landscape' : v ? 'none' : 'portrait';
    })()"""

    @Volatile private var instance: Browser? = null

    fun get(context: Context): Browser =
      instance ?: synchronized(this) { instance ?: Browser(context.applicationContext).also { instance = it } }

    fun instanceOrNull(): Browser? = instance
  }

  var ownHistories by mutableStateOf(emptyList<Container>())
    private set

  private fun readOwnHistories() {
    ownHistories = Container.entries.filter { SummitCore.hasOwnHistory(it.id) }
  }

  fun setOwnHistory(container: Container, on: Boolean, merge: Boolean): String {
    val error = SummitCore.setOwnHistory(container.id, on, merge)
    readOwnHistories()
    // A redirect being followed when the switch changed belongs to the old history.
    tabs.filter { it.container == container }.forEach { AddressNative.forgetTyped(it.id) }
    searchSuggestions.stop(forget = true)
    if (merge) hardened.refreshFamiliarHosts()
    pumpSync()
    return error
  }

  val tabs = mutableStateListOf<Tab>()
  val spaces = Spaces(this)
  /** The tabs of Summit's own window: not those of the apps from the Home screen (#951). */
  /** Those of [windowTabs] that may be shown: not the locked ones (#1377). */
  val shownTabs: List<Tab> get() = windowTabs.filterNot(::hides)
  val windowTabs: List<Tab> get() = tabs.filter { it.app == null && spaces.visible(it) }
  var selected by mutableStateOf<Tab?>(null)
    private set
  // The source stays selected (and protected from memory trimming). The
  // temporary page only joins tabs and the session on Open as Tab.
  var preview by mutableStateOf<Tab?>(null)
    private set
  val visibleTab get() = preview ?: selected
  /** Unloads unused pages (#735). */
  val memorySaver by lazy { MemorySaver(this, handler, appContext) }
  val hiddenPages by lazy { HiddenPages(this, handler) }
  /** Muted sites (#730). */
  val siteSound = SiteSound(this)
  val linkRules = LinkRules(this, appContext)
  val engines by lazy { OwnEngines(this) }
  val addressFocus by lazy { AddressFocus({ host }, { view }) }
  val searchSuggestions by lazy { SearchSuggestions() }
  private val secureFiles by lazy { SecureFiles(this) }
  val deviceTabs by lazy { DeviceTabs(this) }
  val pictureInPicture by lazy { PictureInPicture(this) }
  /** The part of the window that the floating picture covers: touches there are its own. */
  var pictureBounds: android.graphics.Rect? = null
  val darkPages by lazy { DarkPages(this, appContext) }
  val commands by lazy { AddressCommands(this, appContext) }
  val capture by lazy { PageCapture(this, appContext) }
  /** Unused tabs, closed and kept in a list (#741). */
  val archive by lazy { TabArchive(this, handler) }
  /** Shows their list (BrowserScreen). */
  internal var showArchivedTabs: (() -> Unit)? = null
  internal var showDeviceTabs: (() -> Unit)? = null
  internal var showClosedTabs: (() -> Unit)? = null
  /** Tab groups (#741) and Tidy Tabs (#723). */
  val groups = TabGroups(this)
  /** Which list the tab switcher shows. */
  var showingPrivate by mutableStateOf(false)
  /** The shield's panel (the content blocker on the shown page, #346) is open. */
  var shieldPanel by mutableStateOf(false)
  /** The tab whose connection (#415) the certificate sheet shows. */
  var connectionInfo by mutableStateOf<Tab?>(null)
  /** Private tabs wait for the device's unlock (AndroidSettings.LOCK_PRIVATE_TABS, #479). */
  var privateLocked by mutableStateOf(false)
  /** Private tabs or the tab's space are locked: nothing of it shows, and its page isn't loaded. */
  fun hides(tab: Tab) = if (tab.private) privateLocked else spaceLocks.hides(tab)
  val spaceLocks by lazy { SpaceLocks(this, appContext, handler) }
  val pageWatch by lazy { PageWatch(this, appContext) }

  /** Spaces were locked or unlocked. */
  internal fun spaceLockChanged() {
    barMessage?.let { dismissBarMessage(it) }
    labelEdit = null
    pageWatch.editing = null
    pageWatch.spacesLocked()
    groups.editing = null
    groups.choosing = null
    pictureInPicture.tab?.let { if (hides(it)) pictureInPicture.close(byPerson = true) }
    preview?.let { finishPreview(it, restore = false) }
    val tab = selected ?: return
    if (hides(tab)) {
      endFind()
      textSelection?.end()
      savedDetails.dismiss()
      if (fullscreen) tab.page?.evaluateJavascript("document.exitFullscreen()", null)
    } else show(tab)
    systemMedia.changed()
  }

  /** Counts the requests to show the page, closing panels and the menu (keyboard shortcuts, links from other apps). */
  var showPageRequests by mutableStateOf(0)
  /** A newer Summit for Android (#481), offered in the page menu. */
  var updateOffer by mutableStateOf<UpdateCheck.Offer?>(null)
  val updateCheck = UpdateCheck(appContext, { host }) { updateOffer = it }
  /** Summit's window is under a file picker or permission question it opened: leaving it so does not lock. */
  var leftForResult = false
  /** Whether the shown page has an element in fullscreen. */
  var fullscreen by mutableStateOf(false)
    private set
  /**
   * The toolbars are out of the page's way: it scrolled down, as Chrome and Firefox for Android do. Scrolling up, the
   * top of the page, a new page or another tab bring them back; BrowserScreen also shows them whenever it needs them.
   */
  var toolbarsHidden by mutableStateOf(false)
    private set
  private var scrollTabId = 0L
  private var scrollPageY = 0
  private var scrollRun = 0
  private var scrollSettledAt = 0L

  val savedDetails = SavedDetails(this)
  val signIns = HttpSignIns(this)
  val externalLinks = ExternalLinks(this)
  val forms = FormResends(this)
  private val certificates = Certificates(this)
  val bookmarkFiles by lazy { BookmarkFiles(this, appContext) }
  val camera by lazy { PageCamera(this, appContext) }
  val printing by lazy { Printing(this, appContext) }
  val pageKeys = PageKeys()
  val pullToReload = PullToReload(this)
  val pageShare by lazy { PageShare(this, appContext) }
  internal val packages get() = appContext.packageManager
  internal val ownPackage: String get() = appContext.packageName
  internal fun startApp(intent: android.content.Intent) = appContext.startActivity(intent)
  internal fun toast(text: String, length: Int) = android.widget.Toast.makeText(appContext, text, length).show()

  /** What the person is told once Summit is in front again. */
  private var savingNotice = ""

  /** The profile cannot be saved, for example as the storage is full; its writer keeps trying. "": it is saved again (#837). */
  internal fun savingTrouble(reason: String) {
    if (reason.isEmpty()) privacy.savedAgain()
    // Nobody was told, and nobody needs to be.
    if (reason.isEmpty() && savingNotice.isNotEmpty()) {
      savingNotice = ""
      return
    }
    savingNotice = if (reason.isEmpty()) "Your changes are saved again." else "Summit cannot save your changes: $reason. It keeps trying."
    if (syncForeground) tellSaving()
  }

  private fun tellSaving() {
    if (savingNotice.isNotEmpty()) toast(savingNotice, android.widget.Toast.LENGTH_LONG)
    savingNotice = ""
  }

  /** When the person last touched the window or pressed a key (uptime). */
  internal var lastInput = 0L
  val downloads = Downloads(appContext)
  val transfers = Transfers(appContext, this)
  val systemMedia = SystemMedia(appContext, this)
  val callMicrophone = CallMicrophone(appContext, this)
  val crashReports = CrashReports(appContext)
  var showDownloads: (() -> Unit)? = null
  /** Summit's WebExtensions (the same engine code as air/OS's). */
  val extensions = works.airos.summit.extensions.Extensions(appContext, this)
  /** Fingerprinting protection (#350, as air/OS's #322 and #323). */
  val fingerprinting = Fingerprinting()
  internal val translation = PageTranslation(appContext, this)
  internal val reader = Reader(this, appContext)
  internal val siteStopping = SiteStopping(this)
  val hardened = Hardened()
  /** The built-in ad and tracker blocker (#346, the same lists and rules as air/OS's). */
  val contentBlocker = ContentBlocker(appContext, this)
  /** Clearing and forgetting, link tracking protection, HTTPS-Only and Block scripts (#529). */
  val privacy: Privacy by lazy { Privacy.get(this, appContext) }
  val safeBrowsing = SafeBrowsing(appContext, contentBlocker)
  private val notifications = PageNotifications(appContext)

  /** The view of the activity's window, which shows the selected tab's page. */
  var view: WebView? = null
    private set

  /**
   * Nothing the browser draws covers the page (no panel, menu sheet, address editing, context menu or prompt over it),
   * so touches that start on the page can go to it directly (MainActivity.dispatchTouchEvent). Set by BrowserScreen.
   */
  var pageUncovered = false
  /** Height in pixels of the tap target at the top of the page, zero unless the toolbars are fully hidden. */
  var toolbarRevealHeight = 0
  /**
   * How far down from its top the page's view takes touches: the bottom toolbar slides over the view's lower part
   * (BrowserScreen's SlidingBars), whose touches are the toolbar's. Set as the toolbars are placed.
   */
  var pageTouchableHeight = Int.MAX_VALUE
  /**
   * Where a bar floats over the page (the "Tab closed" bar), in window coordinates: touches there are the bar's, the
   * rest of the page still takes them directly. Set by the bar as it is placed; null without one.
   */
  var pageOverlay: android.graphics.Rect? = null
  /**
   * The window that shows pages. There can be several, Summit's own and one for each app from the Home screen (#951),
   * but one view for the pages: the window in front has it, and takes it over when it comes to the front.
   */
  var host: Activity? by mutableStateOf(null)
    private set
  /** The app whose window that is, null for Summit's own. */
  var hostApp: WebApps.App? = null
    private set
  private var taskBeforeAttention: ActivityManager.TaskDescription? = null
  private var normalContext: WebContext? = null
  private val containers = mutableMapOf<Container, WebContext>()
  private var privateContext: WebContext? = null
  private var torContext: WebContext? = null
  /** Tor sessions whose tabs are closed, while their downloads run. */
  private val leftTorContexts = mutableListOf<WebContext>()
  private var nextId = 1L
  private var selectionOrder = 0L
  private val handler = Handler(Looper.getMainLooper())
  internal val offTheRecord by lazy { OffTheRecord.get(this, appContext) }
  internal fun askingOffTheRecord(tab: Tab) = offTheRecord.asking(tab)

  /** The tab's site has answered, and no question stands in its place: only then is its address archived. */
  internal fun answered(tab: Tab) = !tab.awaitingResponse && tab.hasAnswered && !offTheRecord.asking(tab)

  /** The core's TabRecord, for the clean-up. */
  internal fun tabRecord(tab: Tab) = if (!tab.recorded) "never" else if (tab.hasAnswered && !offTheRecord.asking(tab)) "allowed" else "undecided"

  private val backgroundDiscard = Runnable {
    pictures.clear()
    discardPages(keepSelected = false)
  }

  private val memoryInfo = ActivityManager.MemoryInfo().also { appContext.getSystemService(ActivityManager::class.java).getMemoryInfo(it) }
  /** The device's RAM in bytes, as Android counts it. */
  val deviceMemory: Long = memoryInfo.totalMem
  val maxLivePages: Int = run {
    val am = appContext.getSystemService(ActivityManager::class.java)
    val gb = deviceMemory / (1024.0 * 1024 * 1024)
    when {
      am.isLowRamDevice || gb < 3 -> 2
      gb < 5 -> 3
      gb < 7 -> 4
      gb < 11 -> 6
      else -> 8
    }
  }

  // Allow 4–16 MiB of retained previews, independent of live page ownership.
  private val pictures = TabPictures<Tab>(maxLivePages * 2 * 1024 * 1024) { it.picture = null }

  init {
    Clips.attach(appContext)
    // A finished download offers to open the file, as Chrome's bar does; a failed one says so (it was silent).
    downloads.onLeftEnded = { tor -> if (tor) leftTorDownloadsEnded() }
    downloads.onMessage = { item, text ->
      if (item.visibleIn(selected?.private == true, privateLocked)) {
        showBarMessage(when (item.state) {
          "active" -> BarMessage(text, "View", item) { showDownloads?.invoke() }
          "done" -> BarMessage(text, "Open", item) { downloads.open(item) }
          else -> BarMessage(text, download = item)
        })
      }
    }
    downloads.onBegan = { transfers.began() }
    downloads.onActivityChanged = { hiddenPages.schedule() }
    downloads.askPlace = { name, type, done -> placePicker?.pick(name, type, done) != null }
    downloads.confirmOpen = { name, site, open ->
      ask(Question("Open $name?", (if (site.isNotEmpty()) "It came from $site. " else "") +
        "Files of this kind can install or run programs, or open as web pages with access to your device's files.",
        "Open", "Cancel") { if (it) open() })
    }
    works.airos.summit.core.SignIns.initialize(appContext)
    val result = JSONObject(SummitCore.open(Profiles.directory(appContext).absolutePath,
      appContext.applicationInfo.nativeLibraryDir + "/libsummit_rclone.so", Profiles.files(appContext).resolve("Containers").path))
    readOwnHistories()
    if (result.optString("error").isNotEmpty()) Log.w(TAG, "profile: ${result.optString("error")}")
    handler.postDelayed({
      works.airos.summit.core.SignIns.checkList {
        android.widget.Toast.makeText(appContext, "Your saved sign-ins can’t be opened on this device. Summit kept the file and began a new list.",
          android.widget.Toast.LENGTH_LONG).show()
      }
    }, SIGN_INS_CHECK_MS)
    extensions.profileOpened()
    SummitCore.useAssets(appContext.assets)
    // Once this object is made: the questions' own state comes later in it.
    handler.post { askAboutOwnConnections() }
    // Not over the first page's start.
    handler.postDelayed({ crashReports.look() }, 4000)
    Profiles.finishDeletions(appContext)
    // Before the network process starts: it reads the file once (#480).
    UserCertificates.update(appContext)
    Uploads.clear(appContext)
    Log.i(TAG, "keeping at most $maxLivePages pages")
  }

  /** A connection this version of Summit added stays off until it is allowed (#625): asked once, here or in Settings. */
  private fun askAboutOwnConnections() {
    val notice = JSONObject(SummitCore.ownConnections(false)).optString("notice").ifEmpty { return }
    ask(Question("New Connection", notice, "Allow", "Keep Off") {
      SummitCore.answerOwnConnections(it)
      SummitCore.save()
    })
  }

  // ---------------------------------------------------------------- hosting

  /** The activity's window: makes the view that shows pages. */
  fun attach(activity: Activity, app: WebApps.App? = null, address: String = ""): WebView {
    host?.takeIf { it !== activity }?.let {
      if (it.isInPictureInPictureMode) pictureInPicture.close(byPerson = true)
      preview?.let { shown -> finishPreview(shown, restore = false) }
      detach(it)
    }
    host = activity
    hostApp = app
    handler.removeCallbacks(backgroundDiscard)
    val v = WebView.createEmpty(activity)
    v.webChromeClient = object : WebChromeClient() {
      override fun onEnterFullscreen(view: WebView) {
        fullscreen = true
        fullscreenOrientation(view, attempt = 0)
      }

      override fun onExitFullscreen(view: WebView) {
        fullscreen = false
        // The page scrolls back to its place (#668): not the person's scrolling, which hides the toolbars.
        showToolbars()
        scrollSettledAt = SystemClock.uptimeMillis() + FULLSCREEN_SETTLE_MS
        handler.removeCallbacksAndMessages(FULLSCREEN_ORIENTATION)
        host?.requestedOrientation = android.content.pm.ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
      }
    }
    // A long press on text selects the word there (TextSelection); selection.js declines links, images, media and
    // fields, whose context menu (onContextMenu) or editing the press is for.
    v.setLongPressListener { x, y ->
      val tab = visibleTab
      val page = tab?.page
      if (tab != null && page != null && v.page === page && tab !== preview && !hides(tab))
        selectText(tab, page, x, y)
    }
    // With a keyboard (out of touch mode) Android gives a new window's focus to its first focusable view: the page,
    // not the address field above it, which would start every launch editing the address with the keyboard up.
    v.isFocusedByDefault = true
    view = v
    if (selected == null || selected?.app != app) {
      selected = null
      val last = tabs.filter { it.app == app }.maxByOrNull { it.selectionOrder }
      if (last != null) select(last) else if (app != null) openApp(app, address.ifEmpty { app.url })
    } else visibleTab?.let { show(it) }
    return v
  }

  /** The tab of an app's window, which starts anew. */
  private fun openApp(app: WebApps.App, address: String) = newTab(address, container = Container.find(app.container), extensionWindow = extensions.newWindow(), app = app)

  /** Whether Summit's own window is among the recent apps. */
  internal fun ownWindowOpen() = appContext.getSystemService(ActivityManager::class.java).appTasks
    .any { runCatching { it.taskInfo?.baseIntent?.component?.className }.getOrNull() == works.airos.summit.ui.MainActivity::class.java.name }

  /** The page an app's window shows. */
  internal fun appAddress(app: WebApps.App) = tabs.filter { it.app == app }.maxByOrNull { it.selectionOrder }?.url

  /** An app's window was closed. */
  fun closeApp(app: WebApps.App) = closeTabs(tabs.filter { it.app == app })

  /** The tab is in a window that is not in front: that one comes forward, and shows it (attach). */
  private fun bringForward(tab: Tab, from: Activity) {
    tab.selectionOrder = ++selectionOrder
    val app = tab.app
    from.startActivity(if (app != null) WebApps.intent(from, app)
      else android.content.Intent(from, works.airos.summit.ui.MainActivity::class.java).addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK))
  }

  /** Mark Summit in Android's recent tasks until its window receives focus. */
  fun setWindowAttention(requested: Boolean) {
    val activity = host ?: return
    val attention = requested && !activity.hasWindowFocus()
    if (!attention) {
      taskBeforeAttention?.let(activity::setTaskDescription)
      taskBeforeAttention = null
      return
    }
    if (taskBeforeAttention != null) return
    val manager = activity.getSystemService(ActivityManager::class.java)
    val original = manager.appTasks.mapNotNull { it.taskInfo }.firstOrNull { it.taskId == activity.taskId }?.taskDescription ?: return
    val label = original.label ?: activity.applicationInfo.loadLabel(activity.packageManager)
    taskBeforeAttention = original
    activity.setTaskDescription(ActivityManager.TaskDescription.Builder()
      .setLabel("● $label")
      .setPrimaryColor(original.primaryColor)
      .setBackgroundColor(original.backgroundColor)
      .setStatusBarColor(original.statusBarColor)
      .setNavigationBarColor(original.navigationBarColor)
      .build())
  }

  fun detach(activity: Activity) {
    if (host !== activity) return
    setWindowAttention(false)
    view?.setPage(null)
    view?.destroy()
    view = null
    host = null
    hostApp = null
    fullscreen = false
  }

  /**
   * Loads the tab's page again for another layout (Desktop Site). A reload would give the new layout the old one's
   * zoom and scroll (the mobile page shrunk into a third of the screen at the desktop page's scale), and loading the
   * address again would add a history entry, so the page replaces itself, as a link with location.replace. The cached
   * document is fetched again first, with the new user agent: sites that send one address both layouts do not say
   * their pages vary with it, and the cached page of the other layout came back. An address with a fragment would only
   * scroll, so that one is reloaded.
   */
  fun reloadForLayout(tab: Tab) {
    val page = tab.page ?: return
    if (tab.url.isEmpty() || '#' in tab.url) {
      tab.reloadBySummit()
      return
    }
    page.evaluateJavascriptInWorld(TextSelection.WORLD, RELOAD_FOR_LAYOUT) { result ->
      if (result != "true" && tab.page === page && !page.isDestroyed) tab.reloadBySummit()
    }
  }

  /** A date, time or colour field tapped on the shown page, whose picker BrowserScreen shows (FormPickers). */
  var formPicker by mutableStateOf<FormPicker?>(null)

  /** A tap on the page (MainActivity), at a point in the page view's logical pixels: a picker for a field there. */
  fun pageTapped(x: Float, y: Float) {
    val tab = selected ?: return
    val page = tab.page ?: return
    FormPickers.find(tab, page, x, y) { if (selected === tab && tab.page === page) formPicker = it }
  }

  /** The picker's answer: the value for its field, or null to leave the field as it was. */
  fun finishFormPicker(value: String?) {
    val picker = formPicker ?: return
    formPicker = null
    if (value != null && value != picker.value) FormPickers.set(picker, value)
  }

  /** Brings the page's focused text field into view if the keyboard covers it (BrowserScreen, when it is up). */
  fun revealFocusedField() {
    val v = view ?: return
    if (!v.hasFocus()) return
    val page = selected?.page ?: return
    if (page.isDestroyed) return
    page.evaluateJavascriptInWorld(TextSelection.WORLD, REVEAL_FIELD, null)
  }

  fun exitFullscreen() {
    view?.exitFullscreen()
  }

  /**
   * A landscape video goes fullscreen in landscape on a phone, as in Chrome and Firefox: held upright it was a strip
   * across the middle of the screen. The page is asked a moment after the view enters fullscreen, once its element
   * is fullscreen; an embedded player (a frame) counts as landscape. Leaving fullscreen lets the screen turn again.
   */
  private fun fullscreenOrientation(v: WebView, attempt: Int) {
    val activity = host ?: return
    if (activity.resources.configuration.smallestScreenWidthDp >= 600) return
    handler.postAtTime({
      val page = v.page
      if (!fullscreen || page == null || page.isDestroyed) return@postAtTime
      page.evaluateJavascriptInWorld(TextSelection.WORLD, FULLSCREEN_SHAPE) { shape ->
        if (!fullscreen) return@evaluateJavascriptInWorld
        when (shape) {
          "\"landscape\"" -> host?.requestedOrientation = android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
          "\"none\"" -> if (attempt < 2) fullscreenOrientation(v, attempt + 1)
        }
      }
    }, FULLSCREEN_ORIENTATION, SystemClock.uptimeMillis() + 250L * (attempt + 1))
  }

  /** The app went to the background: save, and let go of pages after a while. */
  fun onBackground() {
    WebContext.setCaptureForeground(false)
    callMicrophone.left()
    updateCheck.pause()
    archive.pause()
    energySaver.foreground(false)
    memorySaver.stop()
    hiddenPages.foreground(false)
    translation.background(true)
    searchSuggestions.stop()
    syncForeground = false
    savedDetails.dismiss()
    works.airos.summit.core.SignIns.cancel(visibleTab?.page?.engineHandle ?: 0)
    saveSession(wait = true)
    privateTabsLeft()
    handler.removeCallbacks(backgroundDiscard)
    handler.postDelayed(backgroundDiscard, BACKGROUND_DISCARD_MS)
    transfers.left()
  }

  /** Whether private tabs open with the device's unlock after Summit was left (#479). */
  fun locksPrivateTabs(): Boolean = AndroidSettings.flag(appContext, AndroidSettings.LOCK_PRIVATE_TABS) && deviceSecure()

  /** Summit was left, also when only Android's Picture in Picture window stays (#719). */
  fun privateTabsLeft() {
    if (tabs.any { it.private } && !leftForResult && locksPrivateTabs() && PrivateTabLock.left(appContext)) {
      privateLocked = true
      if (pictureInPicture.tab?.private == true) pictureInPicture.close(byPerson = true)
    }
  }

  /** Summit is in front again, maybe after longer than Settings › Lock private tabs says (#345). */
  fun privateTabsReturned() {
    // The screen came on again beside Android's Picture in Picture window.
    if (pictureInPicture.inSystemWindow) return
    if (PrivateTabLock.returned(appContext) && tabs.any { it.private }) privateLocked = true
  }

  /** Whether the device has a screen lock, which unlocks locked private tabs (#479). */
  fun deviceSecure(): Boolean = appContext.getSystemService(android.app.KeyguardManager::class.java)?.isDeviceSecure == true

  // One timer per profile. It runs only in the foreground or to finish
  // applying an in-flight sync. No network or keyring call runs here.
  private var syncForeground = false
  var showSyncAuthorization: (() -> Unit)? = null
  var syncedSettings by mutableStateOf(0L)
    private set
  /** Counts bookmark edits (the toolbar, the Library, extensions, sync), for views that list bookmarks. */
  var bookmarksVersion by mutableIntStateOf(0)
  private val syncPump = object : Runnable {
    override fun run() {
      val state = SummitCore.syncTick()
      savedDetails.enabled(state ushr 12)
      // Familiarity depends on the mode, bookmarks and retained history.
      if (state and (1 or 2 or 4) != 0) hardened.refreshFamiliarHosts()
      if (state and 2 != 0) bookmarksVersion++
      if (state and 1 != 0) {
        syncedSettings++
        spaces.refresh()
        siteSound.changed()
        pictureInPicture.changed()
        darkPages.changed()
        contentBlocker.refreshPolicies()
        fingerprinting.refreshPolicies()
        hardened.refreshPolicies()
        tabs.toList().forEach(::applySettings)
      }
      if (syncForeground) deviceTabs.takeSent()
      if (syncForeground) SummitCore.syncAuthorization()?.let { url ->
        showSyncAuthorization?.invoke()
        newTab(url, private = false)
      }
      if (state and 0x100 != 0) handler.postDelayed(this, 200)
      else if (syncForeground) handler.postDelayed(this, 1500)
    }
  }

  /** Something waits for sync: go on now. */
  internal fun pumpSync() {
    handler.removeCallbacks(syncPump)
    handler.post(syncPump)
  }

  fun onForeground() {
    transfers.returned()
    WebContext.setCaptureForeground(true)
    callMicrophone.returned()
    translation.background(false)
    syncForeground = true
    tellSaving()
    // After Android ended the process, pick up where the last unlock left off.
    deviceTabs
    SummitCore.syncResume()
    handler.removeCallbacks(syncPump)
    handler.post(syncPump)
    handler.removeCallbacks(backgroundDiscard)
    privateTabsReturned()
    spaceLocks.run()
    // Once the engine has the tab on show.
    pageWatch.opened = true
    handler.postDelayed({ pageWatch.run() }, 10_000)
    updateCheck.checkIfDue()
    energySaver.foreground(true)
    visibleTab?.let { show(it) }
    if (tabs.isNotEmpty()) archive.run()
    memorySaver.start()
    hiddenPages.foreground(true)
  }

  fun onTrimMemory(level: Int) {
    Log.i(TAG, "trim memory level $level")
    // Not a shortage: Android says it each time Summit is left, also for a look at another app.
    if (level == ComponentCallbacks2.TRIM_MEMORY_UI_HIDDEN) return
    if (level >= ComponentCallbacks2.TRIM_MEMORY_RUNNING_LOW) {
      pictures.clear()
      translation.pause()
    }
    if (!SummitCore.flag("unloadWhenMemoryIsLow") && level < ComponentCallbacks2.TRIM_MEMORY_COMPLETE) return
    when {
      level >= ComponentCallbacks2.TRIM_MEMORY_COMPLETE -> discardPages(keepSelected = host != null)
      level >= ComponentCallbacks2.TRIM_MEMORY_BACKGROUND -> discardPages(keepSelected = true)
      level >= ComponentCallbacks2.TRIM_MEMORY_RUNNING_LOW -> discardPages(keepSelected = true)
    }
  }

  // ---------------------------------------------------------------- tabs

  var awaitingStartupPage = false
    private set

  /**
   * Reopens the saved tabs. On a normal launch the page an extension sets for the start opens beside them, not in
   * their place, or they would be gone from the session (#978); alone, or the home page, when there are none.
   */
  fun restoreSession(openHome: Boolean = true) {
    if (tabs.any { it.app == null } || awaitingStartupPage) return
    restoreSavedTabs()
    sessionRestored = true
    if (!openHome) return
    awaitingStartupPage = windowTabs.isEmpty()
    contextFor(false)
    extensions.withStartupPage { url ->
      val alone = awaitingStartupPage
      awaitingStartupPage = false
      when {
        windowTabs.isEmpty() -> newTab(url.ifEmpty { homeUrl() })
        // Saved with the session the last time, perhaps under the address it leads to.
        !alone && url.isNotEmpty() && tabs.none { !it.private && ExtensionsNative.isStartupPage(it.url, url) } ->
          newTab(url, select = false)
      }
    }
  }

  /** An app's window can be the first of a start (#951): the saved tabs stay as they are until Summit's own opens. */
  private var sessionRestored = false

  private fun restoreSavedTabs() {
    val session = JSONObject(SummitCore.session())
    spaces.refresh(session.optString("space"))
    if (session.optBoolean("restore", true)) {
      val list = session.optJSONArray("tabs") ?: JSONArray()
      val saved = session.optJSONArray("groups") ?: JSONArray()
      val restored = (0 until saved.length()).map { saved.getJSONObject(it) }
        .map { groups.make(it.optString("title"), it.optString("color"), it.optBoolean("collapsed")) }
      var selectedIndex = tabs.size
      for (i in 0 until list.length()) {
        val t = list.getJSONObject(i)
        val id = t.optInt("container")
        val container = Container.find(id)
        // Never reopen a tab from an unknown store with the profile's cookies.
        if (id != 0 && container == null) continue
        if (i == session.optInt("selected")) selectedIndex = tabs.size
        tabs += Tab(nextId++, false, t.optString("url"), t.optString("title"), container = container).also {
          it.lastCommittedUrl = it.url
          it.space = t.optString("space")
          it.pinId = t.optString("pinId")
          it.pinned = t.optBoolean("pinned")
          it.pinTarget = t.optString("pinTarget")
          it.takeLabel(t)
          if (t.optBoolean("byForgetting")) it.byForgetting.begin()
          // No last use (saveSession): its site has not answered yet.
          t.optLong("lastUsed").let { used -> if (used > 0) it.lastUsed = used else it.neverAnswered = it.url.startsWith("https://") }
          it.state = Tab.stateOf(t.opt("state"))
          if (!it.pinned) it.group = restored.getOrNull(t.optInt("group") - 1)
        }
      }
      val chosen = tabs.getOrNull(selectedIndex)
      groups.arrange()
      spaces.refresh()
      chosen?.let { select(it) }
      // Once the first page is on its way.
      handler.postDelayed({ archive.run() }, 5000)
    }
  }

  /**
   * Back and Forward of the open and the sleeping tabs lead to no page that was cleared (#915): their lists are emptied,
   * with a site only those that lead to one of its pages. The page that shows stays. Call it before the session is saved.
   */
  internal fun clearTabLists(site: String = "") {
    for (tab in tabs) {
      if (tab.private || tab.tor || tab.visit != null) continue
      // The states hold the addresses as they are.
      if (site.isNotEmpty() && listOf(tab.pageState(), tab.state).none { it != null && String(it, Charsets.ISO_8859_1).contains(site) }) continue
      // A sleeping tab loads its address again, without a list.
      tab.state = null
      tab.readerState = null
      if (tab.page?.clearBackForwardList() == false) continue
      tab.canGoBack = false
      tab.canGoForward = false
    }
  }

  fun saveSession(wait: Boolean = false) {
    handler.removeCallbacks(saveChangedSession)
    // A site may still answer that it wants no record (Request-OTR). A new tab that waits for one is written only when
    // Summit is left, which is when Android ends it (#918).
    if (!sessionRestored) {
      SummitCore.save(wait)
      return
    }
    val normal = tabs.filter {
      it.app == null && !it.private && !offTheRecord.asking(it) && (!it.awaitingResponse || it.lastCommittedUrl.isNotEmpty() || !syncForeground)
    }
    val session = JSONObject().put("space", spaces.active)
    val grouped = normal.mapNotNull { it.group }.distinct()
    session.put("groups", JSONArray(grouped.map {
      JSONObject().put("title", it.title).put("color", it.color).put("collapsed", it.collapsed)
    }))
    session.put("tabs", JSONArray().apply {
      for (tab in normal) {
        val url = if (tab.awaitingResponse) tab.lastCommittedUrl.ifEmpty { tab.url } else tab.url
        put(JSONObject().put("url", url).put("title", if (tab.awaitingResponse) "" else tab.title)
          .put("name", tab.name).put("icon", tab.emblem).put("group", grouped.indexOf(tab.group) + 1)
          .put("lastUsed", if (tab.hasAnswered) tab.lastUsed else 0)
          .put("state", Tab.textOf(tab.sessionState())).put("byForgetting", tab.byForgetting.quiet)
          .put("container", tab.container?.id ?: 0)
          .put("space", tab.space).put("pinId", tab.pinId)
          .put("pinned", tab.pinned).put("pinTarget", if (tab.awaitingResponse && tab.pinTarget == tab.url) url else tab.pinTarget))
      }
    })
    // Behind a private tab, the one that was in front before it.
    session.put("selected", normal.indices.maxByOrNull { normal[it].selectionOrder } ?: 0)
    SummitCore.setSession(session.toString())
    val error = SummitCore.save(wait)
    if (error.isNotEmpty()) Log.w(TAG, "saving the profile: $error")
  }

  // The session was saved only when Summit went to the background or a tab closed: when its process ended while it
  // was in front (a crash, or Android ending it), the tabs opened or navigated since were gone. A change saves it a
  // little later, once for a burst of changes; the profile is written on its writer's thread.
  private val saveChangedSession = Runnable { saveSession() }

  internal fun sessionChanged(tab: Tab) {
    if (tab.private) return
    handler.removeCallbacks(saveChangedSession)
    handler.postDelayed(saveChangedSession, SESSION_SAVE_DELAY_MS)
  }

  fun homeUrl(): String = SummitCore.setting("homeURL").ifBlank { "about:blank" }

  fun newTab(url: String = "", private: Boolean = false, select: Boolean = true, after: Tab? = null, tor: Boolean = false,
    openerCommand: String = "", extensionWindow: Long = 0L, focusWindow: Boolean = true, visit: Tab.Visit? = null,
    container: Container? = after?.container, state: ByteArray? = null, app: WebApps.App? = null): Tab {
    // A Tor tab is private: no history, no session, nothing kept after the last one closes.
    val source = after?.visit?.takeIf { private && !tor }
    val session = visit ?: source?.takeIf { OffTheRecordNative.visitSite(url) == it.site }
    val unrecorded = tor || session != null || (private && source == null)
    val tab = Tab(nextId++, unrecorded, url, tor = tor, visit = session, container = container)
    if (tab.recorded && app == null)
      tab.space = after?.takeIf { it.recorded && !it.pinned }?.space ?: spaces.forNewTab()
    tab.openerCommand = openerCommand
    tab.extensionWindow = extensionWindow
    tab.app = app
    if (!unrecorded && state != null) {
      tab.state = state
      // Opened again with its list: it had been answered.
      tab.lastCommittedUrl = url
    }
    // A new Tor tab shows the Tor page, which has a search field of its own once tor is connected.
    tab.focusAddress = select && !tor && (url.isEmpty() || url == "about:blank")
    // Opened from a tab in a group: in it too, as in Chrome.
    if (after != null && after.private == tab.private) tab.group = after.group
    val index = after?.let { tabs.indexOf(it) + 1 } ?: tabs.size
    // After the pinned tabs, as Chrome opens them.
    tabs.add(index.coerceIn(tabs.count { it.pinned }, tabs.size), tab)
    tellOnlyTor()
    if (select) select(tab, focusWindow = focusWindow)
    sessionChanged(tab)
    return tab
  }

  /** Lists and update checks wait while there are only Tor tabs (#831). Other new tabs are of their opener's kind. */
  private fun tellOnlyTor() = SummitCore.setOnlyTorTabs(tabs.isNotEmpty() && tabs.all { it.tor })

  fun showToolbars() = hideToolbars(false)

  /**
   * The page's view keeps its full height while the toolbars slide over it (an engine without
   * webkit_summit_web_view_set_obscured_bottom: false, and the view is resized instead). Resizing the view as the
   * toolbars hid at the start of a fling laid the page out again and gave it new buffers mid-fling: smh.com.au's ten
   * flings had 15-28 slow frames that way and 4-5 without (Chrome 3-4). The height the toolbars cover when they are
   * still (BrowserScreen's SlidingBars) goes to the engine once scrolling has stopped, so the page lays out above
   * them (fixed elements over the bottom toolbar, its end reachable) while nothing moves.
   */
  var obscuredBottomSupported by mutableStateOf(false)
    private set
  private var coverPx = 0
  private var smallViewport = android.util.Size(0, 0)

  /** The part of the page's view that the toolbars leave free when they are shown, in physical pixels. */
  fun setSmallViewport(width: Int, height: Int) {
    if (smallViewport.width == width && smallViewport.height == height) return
    smallViewport = android.util.Size(width, height)
    handler.post { visibleTab?.page?.let { giveSmallViewport(it) } }
  }

  private fun giveSmallViewport(page: WebPage) {
    val scale = view?.scale ?: appContext.resources.displayMetrics.density
    page.setSmallViewport(smallViewport.width / scale, smallViewport.height / scale)
  }

  /** Physical pixels the toolbars cover at the bottom of the page's view when they are still. */
  fun setToolbarCover(px: Int, now: Boolean = false) {
    if (px == coverPx && !now) return
    coverPx = px
    handler.removeCallbacks(applyCover)
    val scrolling = SystemClock.uptimeMillis() - lastScrollAt < COVER_SETTLE_MS
    handler.postDelayed(applyCover, if (now || !scrolling) 0 else COVER_SETTLE_MS)
  }
  private var lastScrollAt = 0L

  private val applyCover = Runnable { visibleTab?.page?.let { giveCover(it) } }

  private fun giveCover(page: WebPage) {
    val scale = view?.scale ?: appContext.resources.displayMetrics.density
    // At the bottom of a page the layout moves the scroll position by the change: not the person's scrolling.
    if (page === selected?.page) scrollSettledAt = maxOf(scrollSettledAt, SystemClock.uptimeMillis() + COVER_SETTLE_MS)
    obscuredBottomSupported = page.setObscuredBottom(coverPx / scale)
    giveSmallViewport(page)
    if (textSelection?.tab?.page === page) textSelectionMoved()
  }

  private fun hideToolbars(hidden: Boolean) {
    scrollRun = 0
    if (toolbarsHidden == hidden) return
    toolbarsHidden = hidden
    // A view that keeps its size reports no passing positions (only the layout for the new cover moves it, which
    // giveCover keeps out); a resized one does.
    if (obscuredBottomSupported) return
    scrollSettledAt = SystemClock.uptimeMillis() + TOOLBARS_SETTLE_MS
    handler.removeCallbacks(toolbarsSettled)
    if (hidden) handler.postDelayed(toolbarsSettled, TOOLBARS_SETTLE_MS)
  }

  private var dragStartY = Float.NaN

  /**
   * A touch on the page (MainActivity gives every one that goes to the page's view): pulling the page down at its
   * top brings the toolbars back, as in Chrome. A page that fits once they are hidden cannot scroll to show them.
   */
  fun pageTouch(event: android.view.MotionEvent) {
    when (event.actionMasked) {
      android.view.MotionEvent.ACTION_DOWN -> dragStartY = event.rawY
      android.view.MotionEvent.ACTION_MOVE -> {
        if (dragStartY.isNaN() || !toolbarsHidden || scrollPageY > TOOLBARS_TOP) return
        if (event.rawY - dragStartY > TOOLBARS_SHOW_AFTER * appContext.resources.displayMetrics.density) {
          dragStartY = Float.NaN
          hideToolbars(false)
        }
      }
      android.view.MotionEvent.ACTION_UP, android.view.MotionEvent.ACTION_CANCEL -> dragStartY = Float.NaN
    }
  }

  // A page that reached its top while the toolbars were settling (its positions were ignored then) shows them.
  private val toolbarsSettled = Runnable {
    if (toolbarsHidden && scrollTabId == selected?.id && scrollPageY <= TOOLBARS_TOP) hideToolbars(false)
  }

  /** The selected page scrolled to y (CSS pixels): far enough down hides the toolbars, far enough up shows them. */
  private fun pageScrolled(tab: Tab, y: Int) {
    if (tab !== selected) return
    if (textSelection?.tab === tab) textSelectionMoved()
    lastScrollAt = SystemClock.uptimeMillis()
    // The page lays out for the toolbars' place only once scrolling has stopped.
    if (handler.hasCallbacks(applyCover)) {
      handler.removeCallbacks(applyCover)
      handler.postDelayed(applyCover, COVER_SETTLE_MS)
    }
    if (tab.id != scrollTabId) {
      scrollTabId = tab.id
      scrollPageY = y
      scrollRun = 0
      return
    }
    val dy = y - scrollPageY
    scrollPageY = y
    // Screen readers find the toolbars where they were (Chrome keeps them for TalkBack too).
    if (appContext.getSystemService(android.view.accessibility.AccessibilityManager::class.java)
        ?.isTouchExplorationEnabled == true) return hideToolbars(false)
    // While the toolbars move the page is resized, and WebKit reports passing positions (0, then back where it was)
    // that would bring them straight back: positions are ignored until they settle (toolbarsSettled looks again).
    if (SystemClock.uptimeMillis() < scrollSettledAt) return
    if (y <= TOOLBARS_TOP) return hideToolbars(false)
    if (dy == 0) return
    if ((dy > 0) != (scrollRun > 0)) scrollRun = 0
    scrollRun += dy
    if (scrollRun >= TOOLBARS_HIDE_AFTER) hideToolbars(true)
    else if (scrollRun <= -TOOLBARS_SHOW_AFTER) hideToolbars(false)
  }

  /** A new tab after tab with its address, in the same kind of tab and container (the tab menus' Duplicate tab). */
  fun duplicate(tab: Tab): Tab? {
    if (tab.url.isBlank() || hides(tab)) return null
    return newTab(tab.url, private = tab.private, after = tab, tor = tab.tor, container = tab.container).also {
      it.name = tab.name
      it.emblem = tab.emblem
    }
  }

  /** Closes the tabs beside tab in its window, but not the pinned ones, as Firefox's Close Other Tabs. */
  fun closeOthers(tab: Tab) = closeTabs(peers(tab).filter { it !== tab && !it.pinned }, undoable = true)

  fun peers(tab: Tab): List<Tab> {
    if (hides(tab)) return emptyList()
    return tabs.filter { spaces.visible(it) && !hides(it) && it.private == tab.private && it.tor == tab.tor && it.extensionWindow == tab.extensionWindow }
  }

  private fun markActive(tab: Tab, highlighted: Set<Tab>) {
    for (candidate in tabs) {
      if (candidate.private == tab.private && candidate.extensionWindow == tab.extensionWindow) {
        candidate.activeInWindow = candidate === tab
        candidate.highlighted = candidate !== tab && candidate in highlighted
      }
    }
  }

  fun previewTarget(tab: Tab, url: String): String =
    SummitCore.previewTarget(url, tab.id, selected?.id ?: 0, preview?.id ?: 0,
      tab.live && tab.visit == null && !offTheRecord.asking(tab) && !tab.extensionPage &&
        (!tab.tor || torState.ready) && !hides(tab))

  fun previewLink(source: Tab, url: String) {
    val target = previewTarget(source, url).ifEmpty { return }
    val tab = Tab(nextId++, source.private, target, tor = source.tor, container = source.container)
    tab.desktopSite = source.desktopSite
    tab.extensionWindow = source.extensionWindow
    tab.app = source.app
    savedDetails.dismiss()
    works.airos.summit.core.SignIns.cancel(source.page?.engineHandle ?: 0)
    showToolbars()
    preview = tab
    show(tab)
    focusPage()
  }

  fun finishPreview(tab: Tab, keep: Boolean = false, restore: Boolean = true) {
    val source = selected ?: return
    val next = SummitCore.finishPreview(source.id, preview?.id ?: 0, tab.id, keep)
    if (next == 0L) return
    if (fullscreen) exitFullscreen()
    preview = null
    if (contextMenu?.tab === tab) {
      contextMenu = null
      extensions.contextMenuClosed()
    }
    if (next == tab.id) {
      tab.space = source.space
      tab.group = source.group
      tabs.add((tabs.indexOf(source) + 1).coerceAtLeast(tabs.count { it.pinned }), tab)
      select(tab)
      saveSession()
    } else {
      if (view?.page === tab.page) view?.setPage(null)
      offTheRecord.closed(tab)
      destroyPage(tab, keepState = false)
      notifications.closeFor(tab.id)
      Uploads.release(appContext, tab.id)
      if (restore) show(source)
    }
    if (restore) focusPage()
  }

  fun select(tab: Tab, highlighted: Set<Tab> = emptySet(), focusWindow: Boolean = true) {
    markActive(tab, highlighted)
    if (!focusWindow && selected?.let { it.private != tab.private || it.extensionWindow != tab.extensionWindow } == true) return
    host?.takeIf { hostApp != tab.app }?.let { return bringForward(tab, it) }
    preview?.let { finishPreview(it, restore = false) }
    spaces.follow(tab)
    showToolbars()
    val previous = selected
    if (previous !== tab) {
      val now = System.currentTimeMillis() / 1000
      previous?.let {
        pictureInPicture.left(it)
        capturePicture(it)
        it.lastUsed = now
        // Energy Saver counts from when a tab was left, not from when it was selected.
        if (it.lastShown != 0L) it.lastShown = SystemClock.uptimeMillis()
      }
      tab.lastUsed = now
      tab.selectionOrder = ++selectionOrder
      savedDetails.dismiss()
      endFind()
      selected = tab
      showingPrivate = tab.private
      sessionChanged(tab)
    }
    show(tab)
  }

  fun close(tab: Tab) = closeTabs(listOf(tab), undoable = true)

  // Close Private Tabs is there while they are locked too; a locked space's tabs stay.
  fun closeAll(private: Boolean) = closeTabs(windowTabs.filter { it.private == private && (private || !hides(it)) }, undoable = true)

  /**
   * Tabs the person just closed, offered back (the "Tab closed" bar's Undo): the last session the profile recorded
   * as recently closed (chrome.sessions: a tab, or a window for tabs closed together), how many tabs it holds, which
   * of them was shown, and the tab opened in place of the last one. Private and Tor tabs are never recorded.
   */
  private class ClosedTabs(val count: Int, val shown: Int, val replacement: Tab?, val groups: List<TabGroup?>)

  /**
   * A short message at the foot of the page or the tabs (MessageBar), with an action, as Chrome's: "Tab closed ·
   * Undo", "Downloaded … · Open". The next one replaces it; it goes after a few seconds.
   */
  /** [typing]: it belongs to the suggestions and shows over the keyboard too; the others wait until the field is left. */
  class BarMessage(val text: String, val action: String? = null, val download: Downloads.Item? = null, val typing: Boolean = false,
    val run: () -> Unit = {})

  /** An extension's blocking does not work yet (#1213): what ordinary and what private tabs say, while it lasts. */
  var blockingNotice by mutableStateOf("" to "")
    internal set

  var barMessage by mutableStateOf<BarMessage?>(null)
    private set
  private var undoMessage: BarMessage? = null

  fun showBarMessage(message: BarMessage) {
    undoMessage = null
    barMessage = message
  }

  /** The bar's time is up, or its action ran. */
  fun dismissBarMessage(message: BarMessage) {
    if (barMessage !== message) return
    barMessage = null
    if (undoMessage === message) undoMessage = null
  }

  /** The closed tabs the bar offers back changed (Ctrl+Shift+T, an extension's sessions.restore): no more Undo. */
  fun forgetClosedTabs() {
    undoMessage?.let { dismissBarMessage(it) }
  }

  /** Reopens the last tab (or tabs closed together) closed, where it was (Ctrl+Shift+T, as on the desktop). */
  fun reopenClosedTab(): Boolean {
    forgetClosedTabs()
    return reopenClosed(select = true) != null
  }

  /** The Undo of the "Tab closed" bar: the tabs closed, back in their places, and the one shown shown again. */
  private fun undoCloseTabs(closed: ClosedTabs) {
    forgetClosedTabs()
    val opened = mutableListOf<Tab>()
    // More tabs than one entry holds are several (#818).
    while (opened.size < closed.count) opened += reopenClosed(select = false)?.ifEmpty { null } ?: break
    if (closed.groups.any { it != null }) {
      opened.forEachIndexed { i, tab -> closed.groups.getOrNull(i)?.let { tab.group = it } }
      groups.arrange()
    }
    opened.getOrNull(closed.shown)?.let { select(it) }
    // The empty tab put in place of the last one closed goes, as nothing was done in it.
    closed.replacement?.takeIf { it in tabs && it !== selected && !it.private && (it.url.isEmpty() || it.url == "about:blank") }
      ?.let { closeTabs(listOf(it)) }
  }

  /** An entry of Recently Closed, or one tab of it, by its id; the first tab is shown. */
  fun reopenClosed(id: String): Boolean {
    forgetClosedTabs()
    return !reopenClosed(select = true, id).isNullOrEmpty()
  }

  /** The tabs of a closed session (the last one without an id), reopened, the first selected when select is true; null for none. */
  private fun reopenClosed(select: Boolean, id: String = ""): List<Tab>? {
    val stored = SummitCore.takeClosedSession(id).ifEmpty { return null }
    // The entry is gone: it is saved together with the tabs that were in it, or they are lost if Summit ends now.
    return openClosed(select, stored).also { saveSession() }
  }

  private fun openClosed(select: Boolean, stored: String): List<Tab>? {
    extensions.closedSessionsChanged()
    val session = runCatching { JSONObject(stored) }.getOrNull() ?: return null
    val names = session.optJSONArray("names")
    // As a restored session's: a tab in the background loads when it is shown, so Undo of Close All does not load
    // every page at once.
    fun open(entry: JSONObject, show: Boolean, index: Int = 0): Tab? {
      val url = entry.optString("url").ifEmpty { return null }
      val kept = names?.optJSONObject(index)
      val containerId = kept?.optInt("container") ?: 0
      val container = Container.find(containerId)
      // Never with the profile's cookies instead of an unknown store's.
      if (containerId != 0 && container == null) return null
      return newTab(url, select = show, container = container, state = Tab.stateOf(entry.opt("state"))).also {
        it.lastCommittedUrl = url
        it.neverAnswered = kept?.optBoolean("unanswered") == true
        if (it.title.isEmpty()) it.title = entry.optString("title")
        it.takeLabel(kept)
      }
    }
    val window = session.optJSONObject("window")?.optJSONArray("tabs")
    if (window != null) {
      // Tabs closed together come back after the others, in their order.
      val opened = (0 until window.length()).mapNotNull { i ->
        open(window.getJSONObject(i), false, i)?.also { takePlace(it, names?.optJSONObject(i)) }
      }
      groups.arrange()
      if (select) opened.firstOrNull()?.let { select(it) }
      return opened
    }
    val entry = session.optJSONObject("tab") ?: return null
    val tab = open(entry, select) ?: return null
    // The recorded index counts the tabs a closed tab is recorded among.
    var seen = 0
    val place = tabs.indexOfFirst { it !== tab && it.recorded && seen++ == entry.optInt("index") }
    takePlace(tab, names?.optJSONObject(0))
    val group = tab.group
    moveTab(tab, if (place < 0) -1 else place)
    // Its place can be beside its group now, or the group elsewhere.
    tab.group = group
    groups.arrange()
    return listOf(tab)
  }

  /** The pin or the group that a closed tab had (#818); a group with the same name and color that is open is the same. */
  internal fun takePlace(tab: Tab, kept: JSONObject?) {
    if (kept == null) return
    kept.optString("space").takeIf { id -> spaces.list.any { it.id == id } }?.let { tab.space = it }
    if (tab === selected) spaces.follow(tab)
    if (kept.optBoolean("pinned")) {
      spaces.restorePin(tab, kept)
      return
    }
    val group = kept.optJSONObject("group") ?: return
    val title = group.optString("title")
    val color = group.optString("color")
    tab.group = groups.all(tab.private).firstOrNull { it.title == title && it.color == color } ?: groups.make(title, color)
  }

  fun closeTabs(requested: List<Tab>, clearHighlightsOnActiveClose: Boolean = false, undoable: Boolean = false,
    done: String? = null, undone: () -> Unit = {}) {
    val before = tabs.toList()
    val visible = selected
    val closing = requested.toSet()
    if (visible in closing) preview?.let { finishPreview(it, restore = false) }
    val visits = mutableSetOf<Tab.Visit>()
    var save = false
    // Tabs to reopen, with their index among the tabs recorded, at the time of each removal (chrome.sessions).
    val recorded = mutableListOf<Pair<Tab, Int>>()
    for (tab in closing) {
      val index = tabs.indexOf(tab)
      if (index < 0) continue
      if (!tab.private) {
        if (tab.recorded && !offTheRecord.asking(tab) && extensions.reopenable(tab)) {
          recorded += tab to tabs.subList(0, index).count { it.recorded }
          // Its page goes next: Undo and Reopen bring its back/forward list back (#627).
          tab.state = tab.sessionState()
        }
        save = true
      }
      if (view?.page === tab.page && tab.live) view?.setPage(null)
      offTheRecord.closed(tab)
      tab.visit?.let { visits += it }
      destroyPage(tab, keepState = false)
      tabs.removeAt(index)
      if (tab === visible) selected = null
      notifications.closeFor(tab.id)
      Uploads.release(appContext, tab.id)
      questionsWithout(tab)
    }
    if (tabs.size == before.size) return

    // Background windows get an active tab without showing it or loading its page.
    val highlighted = if (clearHighlightsOnActiveClose) emptySet() else tabs.filter { it.highlighted }.toSet()
    for (tab in closing) {
      if (tab !== visible && tab.activeInWindow)
        successorAfterClose(before, closing, tab, false, clearHighlightsOnActiveClose)?.let { markActive(it, highlighted) }
    }
    // Tabs the person closed together are one closed window, so Undo brings them all back.
    if (undoable && recorded.size > 1) extensions.tabsClosed(recorded.map { it.first })
    else for ((tab, index) in recorded) extensions.tabClosed(tab, index)
    var replacement: Tab? = null
    if (visible != null && visible in closing) {
      val next = successorAfterClose(before.filter(spaces::visible), closing, visible, true, clearHighlightsOnActiveClose)
      if (next != null) select(next, highlighted)
      else if (visible.app == null) replacement = newTab(homeUrl())
      else host?.takeIf { hostApp == visible.app }?.finishAndRemoveTask()
    }
    if (undoable && recorded.isNotEmpty()) {
      val closed = ClosedTabs(recorded.size, recorded.indexOfFirst { it.first === visible }, replacement,
        recorded.map { it.first.group })
      val message = BarMessage(done ?: if (closed.count == 1) "Tab closed" else "${closed.count} tabs closed", "Undo") {
        undoCloseTabs(closed)
        undone()
      }
      showBarMessage(message)
      undoMessage = message
    } else if (undoable || recorded.isNotEmpty()) forgetClosedTabs()
    // What was answered in private and Tor tabs ends with the last of the kind.
    for (kind in closing.map { it.kind }.toSet()) if (kind != 0 && tabs.none { it.kind == kind }) {
      multipleDownloadSites.removeAll { it.first == kind }
      PrivacyNative.tabsClosed(kind)
    }
    if (tabs.none { it.private }) {
      privateLocked = false
      siteSound.endPrivate()
      barMessage?.takeIf { it.download?.private == true }?.let { dismissBarMessage(it) }
    }
    for (visit in visits) {
      if (tabs.any { it.visit === visit }) continue
      extensions.visitEnded(visit.context.networkSessionHandle)
      contentBlocker.contextEnded(visit.context)
      hardened.contextEnded(visit.context)
      visit.context.destroy()
    }
    if (closing.any { it.private && !it.tor } && tabs.none { it.private && !it.tor }) downloads.kindClosed(tor = false)
    if (closing.any { it.tor } && tabs.none { it.tor }) downloads.kindClosed(tor = true)
    if (tabs.none { it.private && !it.isolated }) endPrivateBrowsing()
    if (tabs.none { it.tor }) endTorBrowsing()
    tellOnlyTor()
    // A selection posts a sync. Publish the final state here, before answering an extension.
    handler.removeCallbacks(syncTabState)
    extensions.syncTabs()
    if (save) saveSession()
  }

  /** Back when the page cannot go back: a tab a page opened closes and shows its opener. */
  fun closeToOpener(tab: Tab): Boolean {
    val opener = tabs.firstOrNull { it.id == tab.openerId } ?: return false
    closeTabs(listOf(tab))
    select(opener)
    return true
  }

  // ---------------------------------------------------------------- navigation

  /** Whether Back has somewhere to go in the tab: the page an article in Reader view came from, or the one before. */
  fun canGoBack(tab: Tab) = tab.canGoBack || tab.readerActive

  fun goBack(tab: Tab) {
    if (tab.readerActive) reader.leave(tab) else if (tab.canGoBack) PageHistory.step(tab, forward = false)
  }

  /** The visit owns its network session independently of the private tab group. */
  fun visitOffTheRecord(tab: Tab, url: String) {
    if ((tab !in tabs && tab !== preview) || tab.private || tab.extensionPage) return
    val site = OffTheRecordNative.visitSite(url).ifEmpty { return }
    val context = WebContext(appContext, false, true)
    context.isTrackingPreventionEnabled = true
    FingerprintingNative.setSitePolicy(context.networkSessionHandle, "*", 1)
    hardened.contextCreated(context, persistent = false)
    contentBlocker.contextCreated(context, raiseOnly = true)
    extensions.visitStarted(context.networkSessionHandle)
    if (tab === preview) {
      newTab(url, after = selected, visit = Tab.Visit(nextId, site, context))
      return
    }
    newTab(url, after = tab, select = tab === selected, visit = Tab.Visit(nextId, site, context))
    if (tab.canGoBack) tab.page?.goBack() else close(tab)
  }

  fun leaveVisit(tab: Tab, url: String = homeUrl()) {
    if (tab.visit == null || tab !in tabs) return
    newTab(url, after = tab, select = tab === selected)
    close(tab)
  }

  /** Alt+Enter (#824): as [go], in a new tab beside [tab], of its kind and container. */
  fun goBeside(text: String, tab: Tab, typed: Boolean) {
    val address = if (tab.tor) torAddress(text.trim()) else null
    val result = if (address == null) SummitCore.resolve(text.trim(), tab.private, tab.containerId) else null
    val opened = openBeside(address ?: addressToLoad(result!!, tab), tab) ?: return
    opened.httpOffer = httpOffer(result, tab)
    if (typed && result?.search == false && !opened.private && !opened.tor) AddressNative.typed(opened.id, signIns.take(null, result.url))
  }

  /** Made with its address, which decides for the tab beside one off the record, and for which a Tor tab's page makes way. */
  fun openBeside(url: String, tab: Tab): Tab? {
    if (url.isEmpty()) return null
    // Another app's address needs no tab.
    if (externalLinks.isOne(url)) navigateResolved(tab, url)
    else return newTab(url, private = tab.private, after = tab, tor = tab.tor)
    return null
  }

  /**
   * A name typed without a scheme goes the way of an http link (#1016): the engine tries https first, then http. A host
   * that the history knows with https stays on https. HTTPS-Only and Tor tabs ask before http anyway.
   */
  private fun addressToLoad(result: SummitCore.Resolved, tab: Tab) =
    if (result.http.isEmpty() || httpOffer(result, tab).isNotEmpty()) result.url else result.http

  /** What the error page of such a host offers. */
  private fun httpOffer(result: SummitCore.Resolved?, tab: Tab) = when {
    result == null || !result.secure || tab.tor -> ""
    PrivacyNative.httpsOnlyAddress(result.http, tab.private, tab.kind).isNotEmpty() -> ""
    else -> result.http
  }

  /** Goes where the address field text says: an address, a bookmark keyword or a search. */
  fun go(text: String, tab: Tab? = selected, typed: Boolean = false, privateEngine: Boolean = tab?.private == true) {
    val target = tab ?: newTab()
    val address = (if (target.tor) torAddress(text.trim()) else null)
    val result = if (address == null) SummitCore.resolve(text.trim(), privateEngine, target.containerId) else null
    val resolved = address ?: addressToLoad(result!!, target).ifEmpty { return }
    navigateResolved(target, resolved)
    target.httpOffer = httpOffer(result, target)
    // Where a typed site leads is remembered (#722), as history is: nothing of private tabs.
    if (typed && result?.search == false && !target.private && !target.tor && target.visit == null) AddressNative.typed(target.id, signIns.take(null, resolved))
  }

  /** Only a tap in this tab's current warning may retry its GET. Never replay a form. */
  fun answerSafetyWarning(tab: Tab, warning: SafeBrowsing.Warning, visit: Boolean) {
    if (tab.safetyWarning !== warning || tab !== visibleTab) return
    tab.safetyWarning = null
    if (visit && warning.canVisit) {
      // A filter list's page (#636): its site is not stopped again.
      if (warning.block != null) contentBlocker.allowPage(tab, warning.url)
      tab.allowedNavigation = warning.url
      navigateResolved(tab, warning.url)
    }
  }

  /** Loads the page anew, or the address the person asked for while no page of it shows yet (#812, #821). */
  fun reload(tab: Tab, bypassCache: Boolean = false) {
    if (tab in waiting) return
    if (stoppedWaiting.remove(tab)) tab.page?.let { return if (waitsToLoad(tab)) wait(tab) else firstLoad(tab, it) }
    tab.loadStart = FormResends.PERSON
    tab.byForgetting.starts(person = true)
    if (tab.page?.let { offTheRecord.restoreQuestion(tab, it) } == true) return
    val asked = if (tab.loading && tab.url != tab.committedUrl) tab.url else ""
    if (AddressNative.reloadLoads(asked, !tab.hasPage, tab.url)) navigateResolved(tab, tab.url)
    else if (bypassCache) tab.page?.reloadBypassingCache() else tab.page?.reload()
  }

  /** Stops the load. A tab without a page keeps the address it was asked for, also over a restart (#821). */
  fun stop(tab: Tab) {
    forms.drop(tab)
    if (waiting.remove(tab)) {
      // Its page has not asked for anything yet.
      stoppedWaiting += tab
      tab.loading = false
      tab.awaitingResponse = false
      return sessionChanged(tab)
    }
    tab.page?.stopLoading()
    if (!tab.hasPage) tab.awaitingResponse = false
    sessionChanged(tab)
  }

  fun navigateResolved(target: Tab, resolved: String) {
    if ((target !in tabs && target !== preview) || resolved.isEmpty()) return
    if (externalLinks.entered(target, resolved)) return
    if (target.visit != null && OffTheRecordNative.visitSite(resolved) != target.visit.site)
      return leaveVisit(target, resolved)
    // #529: link tracking protection and HTTPS-Only for the addresses Summit loads itself.
    val url = signIns.take(target, privacy.appNavigation(target, resolved))
    AddressNative.forgetTyped(target.id)
    target.byForgetting.starts(person = true)
    PrivacyNative.httpsOnlyReset(target.id)
    target.httpOffer = ""
    target.httpContinued = ""
    target.focusAddress = false
    // A Tor tab waits on the Tor page until tor is connected.
    if (target.tor && !torState.ready) return waitForTor(target, url)
    pictures.invalidate(target)
    target.url = url
    // The notice that its page stopped goes now, as with Reload; the load may have to wait.
    target.crashed = false
    target.appLoad = true
    target.connection = null
    target.awaitingResponse = url.startsWith("https://")
    target.state = null
    var page = target.page
    // Pages made for an extension show only its pages, and only they can: going
    // between the two takes a new page (as air/OS's separate extension views).
    if (page != null && (target.extensionPage || SummitCore.isExtensionPageURL(url))) {
      if (view?.page === page) view?.setPage(null)
      destroyPage(target, keepState = false)
      page = null
    }
    if (page != null) {
      stoppedWaiting -= target
      waiting -= target
      // Also a new tab that another app's link opens at a start: it was empty until now.
      if (waitsToLoad(target)) return wait(target)
      privacy.applyScripts(target, page, url)
      page.loadUrl(url)
    } else if (target === visibleTab) show(target)
  }

  /** A new tab with the keyboard up, for the shortcuts of the Home screen (#951). */
  fun openEmptyTab(private: Boolean) {
    // An empty one in front already will do.
    val empty = selected?.takeIf { it.private == private && !it.tor && it.recorded != private && !it.hasPage && (it.url.isEmpty() || it.url == "about:blank") }
    val tab = empty ?: newTab(private = private)
    tab.focusAddress = true
    showPageRequests++
  }

  /** An address or text another app sent (#478): a new tab with the http(s) address or a search, nothing else. */
  fun openFromOtherApp(text: String, app: String = "") {
    val result = SummitCore.resolveExternal(text)
    val url = result.url
    if (!url.startsWith("http://") && !url.startsWith("https://")) return
    if (!linkRules.openFromApp(url, app) && !switchToOpenTab(url, null)) newTab().let { tab ->
      navigateResolved(tab, addressToLoad(result, tab))
      tab.httpOffer = httpOffer(result, tab)
    }
    // Over the tab switcher, Settings or another screen that was left open.
    showPageRequests++
  }

  /** On the next turn of the main thread. */
  internal fun later(action: () -> Unit) {
    handler.post(action)
  }

  /**
   * Shows the tab that already has url (#731), when Settings say so: for a link followed in [source] or from another
   * app (null). Private tabs neither look nor are found, and containers keep to themselves.
   */
  internal fun switchToOpenTab(url: String, source: Tab?, inContainer: Container? = source?.container): Boolean {
    if (source != null && (source.private || source.tor || source.visit != null || source === preview)) return false
    val container = inContainer?.id ?: 0
    fun find(tabs: List<Tab>) = TabRules.findOpenTab(JSONArray(tabs.map {
      JSONObject().put("id", it.id).put("url", it.url).put("container", it.container?.id ?: 0).put("lastUsed", it.lastUsed)
    }).toString(), url, container).let { id -> tabs.firstOrNull { it.id == id } }
    // A link to a place on the page itself stays on it.
    if (source != null && find(listOf(source)) != null) return false
    val found = find(tabs.filter { it !== source && !it.private && !it.tor && it.visit == null && it.extensionWindow == 0L })
      ?: return false
    // Not from inside the engine's question about the link.
    handler.post {
      if (found !in tabs) return@post
      select(found)
      if (found.url != url && url.contains('#')) navigateResolved(found, url)
    }
    return true
  }

  /** A pinned tab keeps its page (#632, #1358): a link to another site opens in a preview over it, else in a tab beside it. */
  private fun openBesidePin(tab: Tab, url: String): Boolean {
    if (!tab.pinned || !tab.recorded || tab.visit != null || !tab.hasPage || !TabRules.leavesPinnedSite(tab.committedUrl, url)) return false
    // Not from inside the engine's question about the link.
    handler.post {
      if (tab !in tabs) return@post
      if (previewTarget(tab, url).isNotEmpty()) previewLink(tab, url)
      else newTab(url, after = tab).openerId = tab.id
    }
    return true
  }

  /** Gives the page view the keyboard focus (from the address field); false when it could not take it. */
  fun focusPage(): Boolean = view?.requestFocus() == true

  fun pageHasFocus(): Boolean = view?.hasFocus() == true

  /** A key asks for the list of the pages after this one (true) or before it (false), at its button (#829). */
  var pagesAsked by mutableStateOf<Boolean?>(null)

  /** Moves a tab to index (-1 or past the end: the end), as tabs.move does; pinned tabs stay before the others. */
  fun moveTab(tab: Tab, index: Int) {
    if (!tabs.remove(tab)) return
    val pinnedCount = tabs.count { it.pinned }
    val target = if (index < 0) tabs.size else index.coerceAtMost(tabs.size)
    tabs.add(if (tab.pinned) target.coerceAtMost(pinnedCount) else target.coerceAtLeast(pinnedCount), tab)
    groups.settle(tab)
    sessionChanged(tab)
    extensions.syncTabs(tab)
  }

  val bookmarkEdit = BookmarkEdit(this)

  /** The page's source, on the screen while its tab is (#951). Kept nowhere. */
  class Source(val tab: Tab, val url: String, val lines: List<String>)
  var source by mutableStateOf<Source?>(null)

  fun viewSource(tab: Tab) {
    val url = tab.url
    tab.page?.getSource { text ->
      if (tab !in tabs || tab !== selected) return@getSource
      if (text == null) showBarMessage(BarMessage("This page has no source to show"))
      // A line of a megabyte, as minified pages have, would take the screen seconds to lay out.
      else source = Source(tab, url, text.lineSequence().flatMap { if (it.length <= 2000) sequenceOf(it) else it.chunkedSequence(2000) }.toList())
    }
  }

  /** The page the person puts on the Home screen: its name is asked for first (AddToHomeScreenDialog). */
  var homeScreenPage by mutableStateOf<Tab?>(null)

  val speech = Speech(appContext)

  /** The tab whose name or icon the person changes (TabLabelDialog), and which of the two. */
  class LabelEdit(val tab: Tab, val icon: Boolean)
  var labelEdit by mutableStateOf<LabelEdit?>(null)

  /** Names a tab, or gives it an icon (#712); "" takes the page's own again. Kept through navigation and restarts. */
  fun setLabel(tab: Tab, name: String = tab.name, icon: String = tab.emblem) {
    tab.name = TabRules.cleanName(name)
    tab.emblem = TabRules.cleanIcon(icon)
    sessionChanged(tab)
  }

  /** Pins or unpins a tab (tabs.update({pinned})): pinned tabs come first, in the order they were pinned, as in Chrome. */
  fun setPinned(tab: Tab, pinned: Boolean) {
    if (tab.pinned == pinned || tab !in tabs) return
    if (tab.recorded && tab.app == null) {
      if (pinned) return spaces.pin(tab, false)
      if (tab.pinId.isNotEmpty()) return spaces.change("deletePin", tab.pinId)
    }
    attachPin(tab, pinned, "")
  }

  internal fun attachPin(tab: Tab, pinned: Boolean, id: String) {
    if (tab.pinned == pinned || !tabs.remove(tab)) return
    tab.pinId = id
    tab.pinTitle = spaces.pins[id]?.name.orEmpty()
    tab.pinned = pinned
    if (!pinned) tab.space = spaces.active
    tab.pinTarget = if (pinned) spaces.pins[id]?.url ?: SummitCore.webActionURL(tab.url) else ""
    tab.group = null
    val pinnedCount = tabs.count { it.pinned }
    tabs.add(pinnedCount.coerceAtMost(tabs.size), tab)
    sessionChanged(tab)
    hiddenPages.schedule()
    extensions.syncTabs(tab)
  }

  /** The normal tabs' engine context (made if need be), whose website data browsingData removes. */
  fun normalWebContext(): WebContext = contextFor(false)

  /** A page for an extension's action popup, shown in a sheet rather than as a tab. */
  fun createPopupPage(url: String, privateSplit: Boolean): WebPage? {
    val context = if (privateSplit) privateContext ?: return null else contextFor(false)
    if (!extensions.preparePage(url, popup = true, privateTab = privateSplit)) return null
    return WebPage(context)
  }

  /** A new tab showing url (an extension's tabs.create); its page is made even when it is not selected. */
  fun openTab(url: String, select: Boolean, openerCommand: String = "", extensionWindow: Long = 0L, focusWindow: Boolean = true, private: Boolean = false,
    state: ByteArray? = null): Tab {
    val tab = newTab(url, private = private, select = select, openerCommand = openerCommand, extensionWindow = extensionWindow,
      focusWindow = focusWindow, state = state)
    if (selected !== tab && tab.page == null && url.isNotEmpty()) {
      if (url.startsWith("http") && openerCommand.isEmpty() && !tab.isolated && (loadsLater.isNotEmpty() || !mayLoadMore())) {
        // Extensions see its placeholder, which keeps its number when it becomes the page.
        loadsLater += tab
        scheduleBudgetCheck()
      } else createPage(tab)
    }
    return tab
  }

  /** Tabs opened in the background that load once other pages are gone (#1301). */
  private val loadsLater = LinkedHashSet<Tab>()

  private fun mayLoadMore() = mayLoadInBackground(tabs.count { it.live }, maxLivePages, WPERuntime.getInstance().freeWebProcesses)

  /** A tab that the person opens always gets a web process: another page goes for it. */
  private fun makeRoomFor(tab: Tab) {
    val free = WPERuntime.getInstance().freeWebProcesses
    val released = pagesInTheWay(tabs.filter { it.live && it !== preview }, tab, free, SystemClock.uptimeMillis()).firstOrNull(::discard) ?: return
    Log.i(TAG, "$free web processes left: tab ${released.id} went for tab ${tab.id}")
    scheduleTabSync()
  }

  // ---------------------------------------------------------------- pages

  /** Makes the tab's page live (again, if it was discarded), shows it and keeps within the budget. */
  private fun show(tab: Tab) {
    // Locked: not loaded before it is unlocked (#1377).
    if (!tab.private && !tab.live && hides(tab)) return
    if (textSelection?.tab !== tab) textSelection?.end()
    forms.shown(tab)
    tab.lastShown = SystemClock.uptimeMillis()
    tab.editedForm = null
    scheduleBudgetCheck()
    val v = view ?: return
    memorySaver.shown(tab, loading = !tab.live)
    if (!tab.live) makeRoomFor(tab)
    val page = tab.page ?: createPage(tab).also { memorySaver.schedule() }
    if (v.page !== page) v.setPage(page)
    // WebPage::setActivityState resumes a visible page before drawing. Check the other tabs off the switching path.
    hiddenPages.schedule()
    giveCover(page)
    if (tab !== preview) translation.selected(tab)
    if (tab === selected && host?.isInPictureInPictureMode != true) pictureInPicture.shown(tab)
    scheduleTabSync()
  }

  internal fun contextOf(tab: Tab): WebContext =
    tab.visit?.context ?: tab.container?.let { containerContext(it) } ?: contextFor(tab.private, tab.tor)

  private fun createPage(tab: Tab): WebPage {
    // An extension's own page (its popup or options in a tab) gets that
    // extension's configuration in the tab's own session.
    loadsLater -= tab
    val openerCommand = tab.openerCommand
    tab.openerCommand = ""
    tab.hasPage = openerCommand.isNotEmpty()
    val context = contextOf(tab)
    tab.extensionPage = extensions.preparePage(if (tab.isolated) "" else tab.url, openerCommand = openerCommand, privateTab = tab.private)
    // The placeholder is a normal page: an extension's page needs one made for it.
    val placeholder = tab.placeholder
    tab.placeholder = null
    val page = if (placeholder != null && !tab.extensionPage) placeholder else {
      placeholder?.destroy()
      WebPage(context)
    }
    configure(tab, page)
    energySaver.start()
    stoppedWaiting -= tab
    if (waitsToLoad(tab)) {
      Log.i(TAG, "tab ${tab.id} waits for the last run's data to go, or for an extension's proxy or rules")
      wait(tab)
    } else firstLoad(tab, page)
    return page
  }

  /** The tab's page has not asked for anything yet. */
  internal fun holdsBack(tab: Tab) = tab in waiting || tab in stoppedWaiting

  private fun waitsToLoad(tab: Tab) = !tab.tor && (privacy.clearing && !tab.private || extensions.proxyAwaited(tab.private) ||
    tab.url.startsWith("http") && extensions.rulesAwaited(tab.private))

  /**
   * Tabs with a page that loads once what the last run was to clear is gone (#819), and the proxy that an
   * extension had set is there again; for an extension's blocking rules a few seconds at most (#1072).
   */
  private val waiting = LinkedHashSet<Tab>()

  /** Tabs whose person pressed Stop meanwhile: they load when they are reloaded or get another address. */
  private val stoppedWaiting = HashSet<Tab>()

  private fun wait(tab: Tab) {
    waiting += tab
    // The bar and Stop, as for a page that loads.
    if (tab.url.startsWith("http")) {
      tab.loading = true
      tab.progress = 1
    }
    if (waitingSaid || extensions.proxyOverdue) sayWaiting(tab)
  }

  private var waitingSaid = false

  /** The clearing takes long, or failed: the tabs say so. They load once it is done after all, never before. */
  internal fun sayWaiting() {
    waitingSaid = true
    for (tab in waiting) sayWaiting(tab)
  }

  private fun sayWaiting(tab: Tab) {
    val page = tab.page ?: return
    if (!tab.url.startsWith("http")) return
    tab.failedLoad = tab.url
    tab.errorPageComing = true
    if (!privacy.clearing || tab.private) ErrorPage.show(tab, page, tab.url, "The proxy is not ready",
      "An extension sets the proxy, and it has not started. Nothing was sent. This page opens when the extension is ready. " +
        "“Load Without the Proxy” opens pages without it until then, or until Summit quits.",
      "Load Without the Proxy" to "summit-proxy:without")
    else ErrorPage.show(tab, page, tab.url, "Clearing is not done yet",
      (if (privacy.clearingQuit) "You chose to clear cookies and website data when Summit quits. Summit does that now, before a site can see them, "
        else "Summit ended before it had cleared what you asked it to. It does that now, before a site can see it, ") +
        "and this page opens when it is done. If that takes long, quit Summit and start it again, or open the page in a private tab.", again = false)
    tab.loading = false
  }

  /** Tabs that show the page about the proxy script. */
  private val heldByScript = LinkedHashSet<Tab>()

  /** Another proxy was chosen: the pages that the script held back load. */
  internal fun loadHeldByScript() {
    val tabs = heldByScript.filterNot { extensions.proxyScriptHolds(it.private) }
    heldByScript -= tabs.toSet()
    for (tab in tabs) if (tab in this.tabs && tab.url == tab.failedLoad) tab.page?.loadUrl(tab.url)
  }

  internal fun loadWaiting() {
    if (!privacy.clearing) waitingSaid = false
    val tabs = waiting.filterNot(::waitsToLoad)
    waiting -= tabs.toSet()
    for (tab in tabs) tab.page?.let {
      tab.loading = false
      firstLoad(tab, it)
    }
  }

  private fun firstLoad(tab: Tab, page: WebPage) {
    val state = tab.state
    tab.state = null
    if (offTheRecord.restoreQuestion(tab, page)) return
    if (tab.tor && (!torState.ready || tab.url.isEmpty() || tab.url == "about:blank" || tab.url == TOR_PAGE)) {
      // The Tor page: tor's progress, then its search; an address waits there for tor.
      val wanted = tab.torPending ?: tab.url.takeIf { it.startsWith("http") }
      tab.torPending = wanted
      showTorPage(tab)
    } else if (state != null && page.restoreState(state)) {
      tab.hasPage = true
      Log.i(TAG, "restored tab ${tab.id}")
    } else if (tab.url.isNotEmpty() && tab.url != "about:blank") {
      // A new tab's address (a link opened in a new tab, a restored tab): as go()'s (#529).
      if (!tab.extensionPage) tab.url = signIns.take(tab, privacy.appNavigation(tab, tab.url))
      tab.appLoad = true
      tab.awaitingResponse = tab.url.startsWith("https://")
      privacy.applyScripts(tab, page, tab.url)
      page.loadUrl(tab.url)
    }
  }

  private fun configure(tab: Tab, page: WebPage) {
    tab.page = page
    tab.pageCreated = SystemClock.uptimeMillis()
    scheduleBudgetCheck()
    applySettings(tab)
    contentBlocker.attachEmbeds(tab, page)
    pictureInPicture.attach(tab, page)
    darkPages.apply(tab, page)
    // What changed since the last visit (docs/since-last-visit.md).
    SinceLastVisit.attach(tab, page)
    // Login forms go to the device's autofill service (#487); private and Tor tabs are filled but never saved.
    page.enableAutofill(!tab.private && !tab.tor)
    savedDetails.attach(tab, page)
    pageShare.attach(tab)
    printing.attach()
    pageKeys.attach(tab)
    pullToReload.attach(tab)
    if (!tab.private && !tab.tor && !tab.extensionPage) works.airos.summit.core.SignIns.attach(page.engineHandle, deviceSecure())
    else works.airos.summit.core.SignIns.without(page.engineHandle)
    page.setScrollListener { _, y -> pageScrolled(tab, y) }
    // From its first layout the page knows what the toolbars cover.
    giveCover(page)
    // WPE can finish loading before sending the document's title. Replace
    // the URL placeholder once, without recording a second history visit.
    var visitAwaitingTitle = 0L
    page.setClient(object : WebPageClient() {
      override fun onPageStarted(page: WebPage, url: String) {
        tab.mediaDocument++
        tab.editedForm = null
        hiddenPages.schedule()
        // The error page of a failed load starts at the failed address; any other load ends the failure.
        val errorPage = tab.errorPageComing && url == tab.failedLoad
        if (errorPage) tab.errorPageComing = false
        else {
          tab.failedLoad = ""
          tab.offline = false
        }
        if (textSelection?.tab === tab) textSelection?.end(clearPage = false)
        visitAwaitingTitle = 0L
        translation.invalidate(tab)
        tab.safetyWarning = null
        tab.allowedNavigation = null
        offTheRecord.navigationStarted(tab, url)
        tab.awaitingResponse = url.startsWith("https://")
        if (tab === visibleTab) savedDetails.pageStarted()
        if (tab === selected) endFind()
        works.airos.summit.core.SignIns.cancel(page.engineHandle)
        if (pickingElement === tab) pickingElement = null
        if (tab === selected) showToolbars()
        pictures.invalidate(tab)
        if (url != tab.url) tab.onionLocation = ""
        tab.loading = true
        tab.crashed = false
        // The address and the lock are those of the page on the screen. They change when the next page is there, or a
        // page could show itself under the address of a server that does not answer. What the person entered shows.
        tab.url = if (errorPage || url == tab.url) url else if (tab.appLoad) tab.url else tab.committedUrl
        if (errorPage) tab.connection = null
        tab.appLoad = false
        tab.arriving = url
        signIns.started(tab)
        externalLinks.started(tab)
        reader.pageStarted(tab, url)
        contentBlocker.pageStarted(tab, url)
        // Block scripts (#529) also for loads not asked about: back, forward, reload.
        privacy.applyScripts(tab, page, url)
      }

      override fun onPageFinished(page: WebPage, url: String) {
        visitAwaitingTitle = 0L
        if (forms.question?.tab !== tab) tab.loadStart = FormResends.PAGE
        // Stopped, or answered without a page: the previous one stays, with its address.
        val arrived = tab.arriving.isEmpty()
        if (!arrived) {
          tab.arriving = ""
          if (!tab.appLoad) {
            // A new tab stopped before its first page keeps the address, for Reload and the session (#821).
            if (tab.hasPage) tab.url = tab.committedUrl
            tab.awaitingResponse = false
          }
        }
        tab.connection = if (tab.appLoad && tab.url != tab.committedUrl) null else Connection.parse(page.getTLSInfo())
        tab.loading = false
        tab.progress = 100
        // A failed load and its error page are no visit: they would fill History and the address suggestions with
        // "Can't connect" and "Secure connection failed" under the address.
        if (arrived && tab.recorded && !tab.byForgetting.quiet && !tab.awaitingResponse && !offTheRecord.asking(tab) && url.startsWith("http") && url != tab.failedLoad
          && !tab.readerActive) {
          val time = SummitCore.visit(url, tab.title, tab.containerId)
          if (!page.hasDocumentTitle() && page.url == url) visitAwaitingTitle = time
          if (tab.container !in ownHistories) {
            hardened.refreshFamiliarHosts()
            extensions.historyVisited(url)
          }
        }
        tab.storeOfferShown = false
        extensions.updateStoreOffer(tab)
        extensions.lookForBlockingFaults()
        onionLocationReceived(tab, page, url)
        if (tab === selected) translation.selected(tab)
        reader.pageFinished(tab, page, url)
      }

      override fun onRequestOffTheRecord(page: WebPage, uri: String) =
        offTheRecord.interceptResponse(tab, page, uri)

      override fun shouldCancelNavigation(page: WebPage, uri: String, method: String, mainFrame: Boolean): Boolean {
        if (mainFrame) {
          // Not the error page's own load.
          if (!tab.errorPageComing) tab.askedUrl = if (uri.startsWith("http")) uri else ""
          tab.postPending = method == "POST"
          // The site's own user agent (#639), from this navigation on; private and Tor tabs keep the window's.
          page.settings.setNavigationUserAgent(if (tab.private || tab.tor || tab.desktopSite) null else SummitCore.siteUserAgent(uri))
          page.settings.autoplayPolicy = autoplayPolicy(tab, uri)
        }
        if (mainFrame) forms.goes(tab, uri, method)
        if (mainFrame && shouldCancelMainFrameNavigation(page, uri, method)) return true
        return safeBrowsing.stopNavigation(tab, page, uri, method, mainFrame)
      }

      override fun onFormResend(page: WebPage, uri: String, mainFrame: Boolean, resend: WebPage.FormResend): Boolean =
        forms.holds(tab, page, uri, mainFrame, resend)

      override fun shouldCancelMainFrameNavigation(page: WebPage, uri: String, method: String): Boolean {
        val visit = tab.visit ?: return false
        if (OffTheRecordNative.visitSite(uri) == visit.site) return false
        // A policy callback must return before the view can be destroyed.
        // Never replay a form submission into another session.
        handler.post {
          if (tab.page !== page || tab !in tabs) return@post
          if (method == "GET") leaveVisit(tab, uri)
          else android.widget.Toast.makeText(appContext, "End the off-the-record visit before submitting to another site",
            android.widget.Toast.LENGTH_LONG).show()
        }
        return true
      }

      // The stores' card's links (summit-extension:…) and the Tor and onion pages' buttons are the browser's to act on.
      override fun shouldOverrideUrlLoading(page: WebPage, request: org.wpewebkit.wpeview.WPEResourceRequest): Boolean {
        val url = request.url.toString()
        // Whatever asks for it: a site would get the cookies that are to go (#819).
        if (holdsBack(tab) && url.startsWith("http")) return true
        if (OwnPages.isButton(url)) {
          OwnPages.pressed(tab, page, url, request.isForMainFrame)?.let { ownPageAction(tab, page, it) }
          return true
        }
        if (externalLinks.handsOn(tab, url, request.isForMainFrame, request.hasGesture())) return true
        if (request.isForMainFrame && request.isLinkClick && !request.isRedirect
          && (linkRules.openFromPage(tab, url) || switchToOpenTab(url, tab) || openBesidePin(tab, url))) return true
        if (request.isForMainFrame) tab.byForgetting.starts(request.hasGesture(), request.isRedirect)
        if (request.isForMainFrame && request.isLinkClick && !request.isRedirect) PrivacyNative.httpsOnlyReset(tab.id)
        // #529: the HTTPS-Only page's link, bounce tracking, link tracking protection, HTTPS-Only, Block scripts.
        if (privacy.pageNavigation(tab, page, url, request.method, request.isForMainFrame, request.hasGesture(),
            request.isRedirect)) return true
        if (request.isForMainFrame && request.method == "GET" && signIns.followed(tab, url)) return true
        return extensions.storeOfferChosen(tab, url) || externalLinks.own(url)
      }

      override fun doUpdateVisitedHistory(page: WebPage, url: String, isReload: Boolean) {
        PrivacyNative.httpsOnlyReset(tab.id)
        tab.awaitingResponse = false
        // Not for a navigation within the page.
        if (tab.arriving.isNotEmpty()) {
          signIns.arrived(tab)
          OwnPages.committed(tab, url)
        }
        tab.postPage = tab.postPending
        tab.postPending = false
        // Not for the page that stays after the no.
        if (tab.arriving == url) tab.formRefused = false
        if (!tab.private && !offTheRecord.asking(tab)) {
          tab.lastCommittedUrl = url
          tab.neverAnswered = false
        }
        if (tab.url != url) pictures.invalidate(tab)
        // Not for a navigation within the page.
        if (tab.arriving.isNotEmpty()) tab.connection = null
        // An entered address that only names another part of the page starts no load.
        else {
          tab.appLoad = false
          if (tab.connection == null) tab.connection = Connection.parse(page.getTLSInfo())
        }
        // An entered address whose load has yet to start stays, also when another page arrives before it.
        val entered = tab.arriving.isNotEmpty() && tab.appLoad
        tab.arriving = ""
        if (!entered) tab.url = url
        if (tab.committedDocument != tab.mediaDocument && !tab.playingAudio && tab.heardAt != 0L) {
          tab.heardAt = 0
          systemMedia.changed()
        }
        tab.committedUrl = url
        tab.hasPage = true
        siteSound.apply(tab)
        siteZoom(tab, url)
        if (tab.committedDocument != tab.mediaDocument) {
          tab.committedDocument = tab.mediaDocument
          pictureInPicture.pageGone(tab)
        }
        if (tab.recorded && !tab.byForgetting.quiet && AddressNative.committed(tab.id, url, tab.title, tab.containerId)) SummitCore.save()
        tab.canGoBack = PageHistory.has(tab, page, forward = false)
        tab.canGoForward = PageHistory.has(tab, page, forward = true)
        siteStopping.committed(tab)
        sessionChanged(tab)
      }

      override fun onReceivedError(page: WebPage, request: WPEResourceRequest, error: WPEResourceError) {
        // Back to the Tor page: it is no address that the engine could load again.
        if (request.isForMainFrame && tab.tor && request.url.toString() == TOR_PAGE) return showTorPage(tab)
        // Over its certificate (#938): one that was accepted before loads again.
        val certificate = if (request.isForMainFrame && error.errorCode == WPEResourceError.ERROR_FAILED_SSL_HANDSHAKE)
          certificates.failed(tab, page, request.url.toString()) ?: return else null
        // Each main-frame failure shows an error page at its address (below).
        if (!request.isForMainFrame) return
        val url = request.url.toString()
        tab.failedLoad = url
        tab.errorPageComing = true
        if (!tab.tor && !extensions.proxyScriptHolds(tab.private) && Network.online(appContext)) {
          val kind = proxyFailure(error.errorCode, error.description) { SummitCore.proxyForLoad(tab.private, url) }
          if (kind != null) return showProxyError(tab, page, url, kind)
        }
        showLoadError(tab, page, url, error, certificate)
      }

      override fun onDownloadStart(page: WebPage, download: WPEDownload) {
        // A link to a file the server sends as an attachment starts as a load, and the page stays: its address went
        // back in the address field, as in Chrome. The file's stayed there, and in the session, so a tab loaded again
        // (shown after being discarded, or after a restart) asked for the file again, over a blank page.
        val file = download.url.toString()
        val asked = download.requestedUrl?.toString()
        if ((tab.arriving.isNotEmpty() && (tab.arriving == file || tab.arriving == asked))
          || (tab.url != tab.committedUrl && (tab.url == file || tab.url == asked))) {
          tab.arriving = ""
          tab.url = tab.committedUrl
          tab.loading = false
          tab.awaitingResponse = false
          sessionChanged(tab)
        }
        if (!secureFiles.arrived(tab, download)) pageDownload(tab, download)
      }

      override fun onDownloadRedirect(page: WebPage, requestedUrl: String, url: String) =
        secureFiles.mayFollow(tab, requestedUrl, url)

      override fun onReceivedHttpAuthRequest(page: WebPage, handler: WebPageClient.HttpAuthHandler, host: String, realm: String) =
        signIns.asked(tab, handler, host, realm)

      override fun onHttpAuthRequestCanceled(page: WebPage, handler: WebPageClient.HttpAuthHandler) = signIns.gone(handler)

      override fun onWebProcessTerminated(page: WebPage, reason: Int) {
        pageKeys.ended(tab)
        translation.invalidate(tab)
        pictureInPicture.pageGone(tab)
        Log.w(TAG, "web process of tab ${tab.id} ended ($reason)")
        tab.loading = false
        // A hidden tab whose process Android ended to free memory just loads
        // again when shown; the shown one says what happened.
        if (tab !== visibleTab) destroyPage(tab, keepState = true) else if (!siteStopping.ended(tab)) tab.crashed = true
        tab.playingAudio = false
        systemMedia.changed()
      }
    })
    page.setChromeClient(object : WebPageChromeClient() {
      override fun onJsBeforeUnload(page: WebPage, url: String?, message: String?, result: org.wpewebkit.wpeview.WPEJsResult): Boolean {
        if (!siteStopping.empties(tab)) return false
        result.confirm()
        return true
      }

      override fun onContextMenu(page: WebPage, menu: org.wpewebkit.wpeview.WPEContextMenu) {
        if (tab === preview) {
          extensions.contextMenuClosed()
          return
        }
        // Extensions' items (menus / contextMenus) for what was pressed, as air/OS's context menu has them.
        val extensionMenus = extensions.contextMenuItems()
        if (menu.linkUrl.isNotEmpty() || menu.imageUrl.isNotEmpty() || menu.mediaUrl.isNotEmpty() || menu.isEditable || extensionMenus.isNotEmpty()) {
          // A long press on a link's text selected it too (TextSelection): the menu is for the link. A field's own
          // selection stays: the menu's Copy and Paste are for it.
          if (textSelection?.tab === tab) textSelection?.end(clearPage = !menu.isEditable)
          contextMenu = ContextMenu(tab, menu, extensionMenus)
        } else
          extensions.contextMenuClosed()
      }

      override fun onProgressChanged(page: WebPage, newProgress: Int) {
        tab.progress = newProgress
        // A stopped page (its warning shows) reports the start of its load, but never the end. One whose web process
        // ended reports 0 after that, and nothing loads: the button said Stop.
        tab.loading = newProgress in 0..99 && tab.safetyWarning == null && !tab.crashed
        if (!tab.loading && loadsLater.isNotEmpty()) scheduleBudgetCheck()
      }

      override fun onReceivedTitle(page: WebPage, title: String) {
        if (visitAwaitingTitle != 0L && page.hasDocumentTitle()) {
          if (tab.page === page && !tab.private && !page.isDestroyed)
            SummitCore.setVisitTitle(tab.committedUrl, visitAwaitingTitle, title, tab.containerId)
          visitAwaitingTitle = 0L
        }
        tab.title = title
        if (tab.recorded && AddressNative.titled(tab.id, tab.committedUrl, title, tab.containerId)) SummitCore.save()
        // The document is committed: the lock can show before the page has finished loading.
        if (tab.connection == null && tab.arriving.isEmpty() && !tab.appLoad) tab.connection = Connection.parse(page.getTLSInfo())
        // The card names the extension from the store page's title.
        if (!tab.loading) extensions.updateStoreOffer(tab)
        tab.canGoBack = PageHistory.has(tab, page, forward = false)
        tab.canGoForward = PageHistory.has(tab, page, forward = true)
      }

      override fun onFaviconChanged(page: WebPage) {
        tab.icon = page.getFavicon(64)?.asImageBitmap()
        // The engine's store has the page's address beside it.
        if (tab.icon != null && tab.recorded && tab.byForgetting.quiet) privacy.clearIcons()
        tab.keepIcon(tab.committedUrl)
      }

      override fun onPlayingAudioChanged(page: WebPage, isPlayingAudio: Boolean) {
        if (page !== tab.page) return
        tab.playingAudio = isPlayingAudio
        hiddenPages.schedule()
        if (isPlayingAudio) tab.heardAt = SystemClock.uptimeMillis()
        systemMedia.changed()
        scheduleBudgetCheck()
      }

      override fun onCaptureChanged(page: WebPage, devices: Int) {
        if (page === tab.page) {
          tab.capture = devices
          hiddenPages.schedule()
          callMicrophone.changed()
        }
      }

      override fun onCloseWindow(page: WebPage) {
        if (tab === preview) handler.post { finishPreview(tab) } else close(tab)
      }

      override fun onCreateWindow(opener: WebPage, request: WindowRequest) {
        // A transient page cannot be the opener of a lasting window.
        if (tab === preview) return
        val created = Tab(nextId++, tab.private, "about:blank", tor = tab.tor, visit = tab.visit, container = tab.container)
        created.openerId = tab.id
        created.group = tab.group
        // A page's sign-in window and the like stay with the app (#951).
        created.app = tab.app
        if (tab.app != null) created.extensionWindow = tab.extensionWindow
        tabs.add((tabs.indexOf(tab) + 1).coerceAtLeast(tabs.count { it.pinned }), created)
        configure(created, request.createPage())
        select(created)
      }

      override fun onPermissionRequest(page: WebPage, request: WPEPermissionRequest) {
        handlePermission(tab, request)
      }

      override fun onPermissionRequestCanceled(page: WebPage, request: WPEPermissionRequest) {
        permissionPrompts.removeAll { it.request === request }
      }

      override fun onShowFileChooser(page: WebPage, fileChooserParams: FileChooserParams,
        filePathCallback: org.wpewebkit.wpeview.WPECallback<Array<String>>): Boolean {
        val drop = folderDrop?.takeIf { it.page === page && fileChooserParams.acceptTypes.singleOrNull() == it.type }
        if (drop != null) folderDrop = null
        val site = fileChooserParams.folderSite ?: drop?.let { android.net.Uri.parse(page.url).host.orEmpty() }
        if (site != null) {
          val picker = folderPicker ?: return false
          fun cancel() = filePathCallback.onResult(null)
          picker.pick(drop?.uri) { uri ->
            if (uri == null || tab !in tabs) return@pick cancel()
            Uploads.listFolder(appContext, uri) { tree ->
              if (tab !in tabs) return@listFolder cancel()
              if (tree == null || tree.files.isEmpty()) {
                showBarMessage(BarMessage(if (tree == null) "The folder could not be read" else "This folder has no files to upload"))
                return@listFolder cancel()
              }
              val count = tree.files.size
              val from = site.ifEmpty { "This page" }
              ask(Question("Upload this folder?", "$from will receive $count " +
                (if (count == 1) "file" else "files") + " from “${tree.name}”, including their names and folders.",
                "Upload", "Cancel", closed = { it == tab }, over = { it == tab }) { yes ->
                if (!yes || tab !in tabs) cancel()
                else Uploads.copyFolder(appContext, uri, tree, tab.id) { path ->
                  if (tab !in tabs) {
                    Uploads.release(appContext, tab.id)
                    cancel()
                  } else if (path == null) {
                    showBarMessage(BarMessage("Not all of the files could be read"))
                    cancel()
                  } else filePathCallback.onResult(arrayOf(path))
                }
              })
            }
          }
          return true
        }
        val picker = filePicker ?: return false
        val multiple = fileChooserParams.mode == FileChooserParams.MODE_OPEN_MULTIPLE
        val accept = fileChooserParams.acceptTypes.toList()
        fun choose() = picker.pick(accept, multiple) { uris ->
          if (uris.isNullOrEmpty()) filePathCallback.onResult(null)
          else {
            var ready = false
            // A file that is not on the device yet takes a while.
            handler.postDelayed({ if (!ready) showBarMessage(BarMessage(if (uris.size == 1) "Getting the file…" else "Getting the files…")) }, 1500)
            Uploads.copy(appContext, uris, tab.id) { paths ->
              ready = true
              if (tab !in tabs) {
                Uploads.release(appContext, tab.id)
                filePathCallback.onResult(null)
                return@copy
              }
              filePathCallback.onResult(paths?.toTypedArray())
              if (paths == null) showBarMessage(BarMessage(if (uris.size == 1) "The file could not be read" else "Not all of the files could be read"))
            }
          }
        }
        if (!camera.offer(tab, accept, fileChooserParams.isCaptureEnabled, fileChooserParams.isCaptureOfUser, ::choose) { paths -> filePathCallback.onResult(paths?.toTypedArray()) }) choose()
        return true
      }

      override fun onShowNotification(page: WebPage, notification: WPENotification) {
        notifications.show(tab, notification, private = tab.private)
      }

      override fun onCloseNotification(page: WebPage, notification: WPENotification) {
        notifications.close(notification)
      }
    })
  }

  private fun showProxyError(tab: Tab, page: WebPage, url: String, kind: String) {
    PrivacyNative.httpsOnlyReset(tab.id)
    tab.httpsOnlyUrl = ""
    val text = JSONObject(SummitCore.describeLoadFailure(kind, url, ""))
    val again = SummitCore.addressToTryAgain(tab.askedUrl, url)
    tab.failedLoad = again
    ErrorPage.show(tab, page, again, text.getString("title"), text.getString("explanation"),
      "Network Settings" to "summit-proxy:settings", again = true)
    tab.loading = false
  }

  /** The error page, with the words air/OS's Summit uses (core/LoadError). */
  private fun showLoadError(tab: Tab, page: WebPage, url: String, error: WPEResourceError, certificate: JSONObject?) {
    // HTTPS-Only offers the http page for a failed upgrade. A dead proxy would fail on either scheme.
    if (privacy.showHttpsOnlyPage(tab, url, error.errorCode == WPEResourceError.ERROR_FAILED_SSL_HANDSHAKE
        && error.description.contains("certificate", ignoreCase = true))) return
    PrivacyNative.httpsOnlyReset(tab.id)
    if (certificate?.optBoolean("offered") == true) {
      ErrorPage.show(tab, page, url, certificate.getString("title"), certificate.getString("explanation"),
        certificate.getString("button") + "…" to "summit-certificate:continue", again = true)
      tab.loading = false
      return
    }
    if (error.errorCode == WPEResourceError.ERROR_ONION_BLOCKED) {
      // An onion site outside Tor tabs (the engine refused it before any lookup): it opens in a Tor tab.
      val text = JSONObject(SummitCore.describeLoadFailure("onion", url, error.description))
      val explanation = text.optString("explanation").replace("private windows with Tor", "Tor tabs")
        .replace("other windows", "other tabs")
      val action = if (torAvailable) "Open in a Tor Tab" to "summit-onion:open" else null
      tab.blockedOnion = url
      ErrorPage.show(tab, page, url, text.optString("title"), explanation, action)
      tab.loading = false
      return
    }
    if (!tab.tor && extensions.proxyScriptHolds(tab.private)) {
      heldByScript += tab
      ErrorPage.show(tab, page, url, "Summit for Android can’t use a proxy script",
        "The network settings have one. Pages don’t load while it is chosen, and nothing was sent. Choose another proxy, or none.",
        "Network Settings" to "summit-proxy:settings")
      tab.loading = false
      return
    }
    val kind = when {
      // A chosen secure DNS provider did not answer (#484): no fallback to the network's name server.
      error.description.startsWith("Secure DNS is unavailable") -> "securedns"
      else -> when (error.errorCode) {
        WPEResourceError.ERROR_HOST_LOOKUP -> if (Network.online(appContext)) "host" else "offline"
        WPEResourceError.ERROR_CONNECT -> if (Network.online(appContext)) "refused" else "offline"
        WPEResourceError.ERROR_TIMEOUT -> "timeout"
        WPEResourceError.ERROR_FAILED_SSL_HANDSHAKE -> "secure"
        WPEResourceError.ERROR_IO -> "reset"
        else -> "other"
      }
    }
    val text = certificate?.takeIf { it.has("title") } ?: JSONObject(SummitCore.describeLoadFailure(kind, url, error.description))
    var explanation = text.optString("explanation")
    // The http address the person asked for, if this is the https one that the engine tried in its place (#1016).
    val again = SummitCore.addressToTryAgain(tab.askedUrl, url)
    fun failedOf(http: String) = http.isNotEmpty() && SummitCore.addressToTryAgain(http, url) == http
    if (failedOf(tab.httpOffer)) {
      ErrorPage.show(tab, page, url, text.optString("title"), explanation + " " + SummitCore.secureHostText(url, false),
        "Continue to the http Page" to "summit-https:load", again = true)
      tab.loading = false
      return
    }
    if (tab.httpContinued != url && failedOf(tab.httpContinued)) explanation += " " + SummitCore.secureHostText(url, true)
    // The page shows at that address, which Reload then loads.
    tab.failedLoad = again
    ErrorPage.show(tab, page, again, text.optString("title"), explanation)
    tab.loading = false
    // A form is not sent again by itself.
    tab.offline = kind == "offline" && !tab.postPending
  }

  /** There is a network again: the pages that said "You're offline" load, as they promise. */
  fun networkReturned() {
    for (tab in tabs.filter { it.offline }) {
      tab.offline = false
      tab.reloadBySummit()
    }
  }

  fun applySettings(tab: Tab) {
    // "Prevent cross-site tracking" (as air/OS: WebKit's tracking prevention and third-party cookie blocking)
    // for both kinds of tabs, also when the setting changes.
    // Private tabs always have it (#463, as air/OS's private windows).
    val preventTracking = SummitCore.flag("preventCrossSiteTracking")
    normalContext?.let { if (it.isTrackingPreventionEnabled != preventTracking) it.isTrackingPreventionEnabled = preventTracking }
    for (context in containers.values)
      if (context.isTrackingPreventionEnabled != preventTracking) context.isTrackingPreventionEnabled = preventTracking
    privateContext?.let { if (!it.isTrackingPreventionEnabled) it.isTrackingPreventionEnabled = true }
    val page = tab.page ?: return
    page.settings.minimumFontSize = if (tab.tor) 0 else SummitCore.number("minimumFontSize")
    if (!tab.tor) page.settings.setWebRTCIPPolicy(SummitCore.webRTCPolicy(tab.private))
    // Global Privacy Control (#325): Settings, always in private and Tor tabs (core NetworkSettings: gpc || private).
    page.settings.globalPrivacyControl = if (tab.private || tab.tor || SummitCore.flag("globalPrivacyControl")) 1 else 0
    page.settings.setEncryptedMediaEnabled(!tab.tor)
    if (tab.tor) applyTorPageSettings(tab, page)
    // Settings › Secure connections first (#480): WebKit's HTTPS-First, which the engine turns on for every page.
    page.settings.setFeatureEnabled("HTTPSByDefault", SummitCore.flag("httpsFirst"))
    // Block scripts (#529): the site's choice, for the page's next load.
    privacy.applyScripts(tab, page, tab.url)
    // Preloading and connecting ahead (#416).
    Preload.apply(tab, page)
    // The keyboard does not learn what is typed in private tabs (#479), as Chrome's incognito keyboard.
    if (tab.private) page.settings.personalizedLearningEnabled = false
    val preset = SummitCore.setting("userAgent")
    val agent = when {
      tab.tor -> torUserAgent(tab)
      tab.desktopSite -> desktopUserAgent()
      preset.isNotEmpty() && preset != "default" -> presetAgent(preset)
      else -> null
    } ?: SummitCore.mobileUserAgent()
    page.settings.userAgentString = agent
    // As air/OS (main.cpp AutoplayValue): the autoplay setting is the engine's autoplay policy, for every
    // site; WebKit's gesture preference stays off, as there.
    page.settings.mediaPlaybackRequiresUserGesture = false
    page.settings.autoplayPolicy = autoplayPolicy(tab, tab.url)
  }

  /** The zoom kept for the site; a private tab keeps the one it has, and reads none (as on the desktops). */
  private fun siteZoom(tab: Tab, url: String) {
    if (tab.recorded) tab.zoom = SummitCore.pageZoom(url)
    tab.page?.let { works.airos.summit.extensions.ExtensionsNative.setPageZoom(it.engineHandle, tab.zoom) }
  }

  /** Page zoom (#950): kept for the site and shown by its other tabs too; a private tab's is its own. */
  fun setZoom(tab: Tab, zoom: Double): Boolean {
    val page = tab.page ?: return false
    if (!works.airos.summit.extensions.ExtensionsNative.setPageZoom(page.engineHandle, zoom)) return false
    tab.zoom = zoom
    if (tab.recorded) {
      SummitCore.setPageZoom(tab.url, zoom)
      for (other in tabs) if (other !== tab && other.recorded && other.page != null) siteZoom(other, other.url)
    }
    return true
  }

  /** One step larger (1), smaller (-1), or back to 100 % (0). */
  fun stepZoom(tab: Tab, direction: Int) = setZoom(tab, if (direction == 0) 1.0 else SummitCore.nextZoom(tab.zoom, direction))

  /** The site's own answer (#730), else Settings'. Private tabs keep only refusals, and Tor tabs no answers (#463). */
  private fun autoplayPolicy(tab: Tab, url: String): Int {
    val address = if (tab.tor) null else android.net.Uri.parse(url).takeIf { it.scheme == "https" || it.scheme == "http" }
    val answer = address?.let { SummitCore.sitePermission("autoplay", "${it.scheme}://${it.encodedAuthority?.substringAfterLast('@')}") }.orEmpty()
    return when (answer.takeUnless { it == "allow" && (tab.private || tab.visit != null) }.orEmpty().ifEmpty { SummitCore.setting("autoplay") }) {
      "allow" -> WebSettings.AUTOPLAY_ALLOW
      "block", "deny" -> WebSettings.AUTOPLAY_DENY
      else -> WebSettings.AUTOPLAY_ALLOW_WITHOUT_SOUND
    }
  }

  private fun presetAgent(id: String): String? {
    val list = JSONArray(SummitCore.userAgentPresets())
    for (i in 0 until list.length()) {
      val p = list.getJSONObject(i)
      if (p.getString("id") == id) return p.getString("agent").ifEmpty { null }
    }
    return null
  }

  private fun desktopUserAgent(): String = presetAgent("chrome-macos")
    ?: "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15"

  private fun containerData(container: Container) = Profiles.files(appContext).resolve("Containers/${container.id}")
  private fun containerCache(container: Container) = Profiles.cache(appContext).resolve("Containers/${container.id}")

  private fun containerContext(container: Container): WebContext = containers.getOrPut(container) {
    // Start the profile services first, including when a container is the restored selected tab.
    normalWebContext()
    val data = containerData(container).apply { mkdirs() }
    val cache = containerCache(container).apply { mkdirs() }
    WebContext(appContext, false, false, data.path, cache.path).also {
      it.isTrackingPreventionEnabled = SummitCore.flag("preventCrossSiteTracking")
      fingerprinting.containerCreated(container, it)
      hardened.contextCreated(it)
      contentBlocker.contextCreated(it, raiseOnly = false)
      extensions.containerStarted(it.networkSessionHandle)
    }
  }

  /** A clear includes data from a previous run, even before any container tabs are reopened. */
  fun persistentContexts() = listOf(normalWebContext()) + Container.entries
    .filter { it in containers || containerData(it).isDirectory || containerCache(it).isDirectory }
    .map { containerContext(it) }

  /** A page that no list has and nobody sees, for PageWatch: silent, with the session and the settings of ordinary tabs. */
  fun pageOutOfSight(url: String, container: Container?): Pair<Tab, WebPage> {
    val page = WebPage(if (container == null) normalWebContext() else containerContext(container))
    val tab = Tab(nextId++, false, url, container = container)
    tab.page = page
    applySettings(tab)
    page.settings.autoplayPolicy = WebSettings.AUTOPLAY_DENY
    page.setAudioMuted(true)
    return tab to page
  }

  private fun contextFor(private: Boolean, tor: Boolean = false): WebContext {
    if (tor) return torContext ?: createTorContext()
    if (private) return privateContext ?: WebContext(appContext, false, true).also {
      privateContext = it
      // Private tabs always prevent cross-site tracking, whatever Settings says (#463).
      it.isTrackingPreventionEnabled = true
      // Its own noise secret and choices, from the profile's (a new private session reads other values).
      fingerprinting.contextCreated(it, isPrivate = true)
      hardened.contextCreated(it, persistent = false)
      // The proxy an extension set for private windows (proxy.settings).
      extensions.privateSessionCreated(it.networkSessionHandle)
      // The blocker covers private tabs too, with only the sites' choices that raise protection (#463, #558).
      contentBlocker.contextCreated(it, raiseOnly = true)
    }
    // Normal tabs keep their cookies and storage (wpeview would make an
    // emulator's session ephemeral by default).
    return normalContext ?: WebContext(appContext, false, false, Profiles.files(appContext).apply { mkdirs() }.path,
      Profiles.cache(appContext).apply { mkdirs() }.path).also {
      normalContext = it
      it.isTrackingPreventionEnabled = SummitCore.flag("preventCrossSiteTracking")
      fingerprinting.contextCreated(it, isPrivate = false)
      hardened.contextCreated(it)
      // Before any page is made with the session: pages get the extensions when made.
      extensions.start(it.networkSessionHandle)
      // The blocker's lists compiled at an earlier start, from the first page on (every context), and the sites' choices.
      contentBlocker.contextCreated(it, raiseOnly = false)
    }
  }

  private fun endPrivateBrowsing() {
    if (privateContext != null) extensions.privateSessionCreated(0)
    privateContext?.let { contentBlocker.contextEnded(it) }
    privateContext?.let { hardened.contextEnded(it) }
    privateContext?.destroy()
    privateContext = null
    SummitCore.forgetPrivateProxySignIns()
    fingerprinting.privateContextEnded()
    darkPages.privateEnded()
    if (showingPrivate && selected?.private != true) showingPrivate = false
  }

  // ---- Tor tabs (#357, as air/OS's Tor windows, #330-#332) ----

  /** Summit's own tor, which runs while there are Tor tabs. */
  private val torService by lazy { TorService(appContext) { torStateChanged(it) } }
  /** tor's state, for the Tor page, the menu and Settings › Tor. */
  var torState by mutableStateOf(TorState())
    private set
  /** The Tor session's isolation secret and each host's "New Tor Connection for This Site" count. */
  private var torSecret = ""
  private val torGenerations = mutableMapOf<String, Int>()
  private var torCircuitCounter = 0
  private val torPreferences by lazy { appContext.getSharedPreferences(Profiles.preferenceName(appContext, "tor"), Context.MODE_PRIVATE) }
  /** Opens Settings › Tor (the Tor page's Tor Settings button). Set by BrowserScreen. */
  var showTorSettings: (() -> Unit)? = null
  var showNetworkSettings: (() -> Unit)? = null
  private var torSupported: Boolean? = null

  /** Whether this build has Tor tabs: the engine has the Tor session and the app has tor. */
  val torAvailable: Boolean
    get() {
      torSupported?.let { return it }
      // The engine is loaded with the first context: until then, it is not known.
      if (normalContext == null && privateContext == null) return false
      val supported = runCatching { TorNative.engineSupportsTor() }.getOrDefault(false) &&
        java.io.File(appContext.applicationInfo.nativeLibraryDir, "libtor.so").canExecute()
      torSupported = supported
      return supported
    }

  /** Settings › Tor: core tor::Settings' JSON (bridges, custom bridge lines, opening onion sites by themselves). */
  var torSettings: String
    get() = TorNative.normalizeSettings(torPreferences.getString("settings", null) ?: "{}")
    set(value) {
      val normalized = TorNative.normalizeSettings(value)
      val changed = normalized != torSettings
      torPreferences.edit().putString("settings", normalized).apply()
      // New bridges take a new tor, if Tor tabs are open.
      if (changed && torContext != null) restartTor()
    }

  fun torBuiltInBridges(): String = torService.builtInBridges()

  /** A new Tor tab, with url (which waits for tor) or the Tor page. */
  fun newTorTab(url: String = "", after: Tab? = null): Tab? {
    if (!torAvailable) return null
    return newTab(url, select = true, after = after, tor = true)
  }

  // Its network process is its own (#515): tor's circuits never meet normal tabs' TLS sessions or connections.
  private fun createTorContext(): WebContext = WebContext(appContext, false, true, null, null, true).also {
    torContext = it
    torSecret = TorNative.newSecret()
    torGenerations.clear()
    // Before its first page: nothing it loads goes anywhere but tor (and nowhere before tor is connected).
    giveTorSettings()
    it.isTrackingPreventionEnabled = true
    // The strictest fingerprinting protection, whatever the sites' shields say.
    FingerprintingNative.setSitePolicy(it.networkSessionHandle, "*", 1)
    // Hardened mode, always.
    hardened.torContextCreated(it)
    // The blocker, with only the sites' choices that raise protection (#463, #558).
    contentBlocker.contextCreated(it, raiseOnly = true)
    if (!torService.running) torService.start(torSettings)
  }

  private fun giveTorSettings() {
    val context = torContext ?: return
    val port = if (torState.ready) torState.socksPort else 0
    val generations = JSONObject()
    for ((host, generation) in torGenerations) generations.put(host, generation)
    Log.i(TAG, "Tor session: port $port, circuits renewed for ${generations.length()} sites")
    if (!TorNative.setSessionTor(context.networkSessionHandle, TorNative.engineSettings(port, torSecret, generations.toString())))
      Log.e(TAG, "the engine did not take the Tor session's settings")
  }

  private fun restartTor() {
    torService.start(torSettings)
  }

  private fun endTorBrowsing() {
    torContext ?: return
    // The session's pages are gone: its network settings go with the context.
    torContext?.let { contentBlocker.contextEnded(it) }
    if (downloads.leftRunning(tor = true)) torContext?.let { leftTorContexts += it } else torContext?.destroy()
    torContext = null
    torGenerations.clear()
    torSecret = ""
    if (leftTorContexts.isEmpty()) torService.stop()
  }

  /** The last download of closed Tor tabs ended: their sessions end too, and tor unless there are new Tor tabs. */
  private fun leftTorDownloadsEnded() {
    leftTorContexts.forEach { it.destroy() }
    leftTorContexts.clear()
    if (torContext == null) torService.stop()
  }

  private fun torStateChanged(state: TorState) {
    val before = torState
    torState = state
    if (torContext == null) return
    if (state.ready != before.ready || state.socksPort != before.socksPort) giveTorSettings()
    for (tab in tabs.filter { it.tor }) {
      val pending = tab.torPending
      if (state.ready && pending != null) {
        tab.torPending = null
        go(pending, tab)
      } else if (tab.url == TOR_PAGE && (state.phase != before.phase || state.progress != before.progress ||
          state.warning != before.warning || state.error != before.error)) {
        showTorPage(tab)
      }
    }
  }

  /** Typed text in a Tor tab: an onion site (a bare ….onion is http://), or a search with DuckDuckGo's onion service. */
  private fun torAddress(text: String): String? {
    TorNative.onionAddress(text).takeIf { it.isNotEmpty() }?.let { return it }
    val resolved = SummitCore.resolve(text)
    // A !bang's site search looks for its own terms.
    if (resolved.search) return TOR_SEARCH + java.net.URLEncoder.encode(resolved.terms.ifEmpty { text }, "UTF-8")
    return null
  }

  private fun waitForTor(tab: Tab, url: String) {
    tab.torPending = url
    if (!torService.running) restartTor()
    if (tab.page != null) showTorPage(tab) else if (tab === selected) show(tab)
  }

  /** The Tor page in a Tor tab: what tor does, its search once it is connected. */
  private fun showTorPage(tab: Tab) {
    val page = tab.page ?: return
    tab.url = TOR_PAGE
    tab.title = "Tor Tab"
    OwnPages.show(tab, page, TOR_PAGE) { TorNative.page(torState.json(), it) }
  }

  /** A button of a page of Summit's own. Those that leave the page count once. */
  private fun ownPageAction(tab: Tab, page: WebPage, button: String) {
    when (button) {
      // After this navigation is turned down: a load started inside its decision was cancelled with it.
      OwnPages.RELOAD -> handler.post { if (tab.page === page) reload(tab) }
      "summit-onion:open" -> tab.blockedOnion.takeIf { it.isNotEmpty() }?.let { newTorTab(it, after = tab) }
      "summit-tor:retry" -> restartTor()
      "summit-tor:settings" -> showTorSettings?.invoke()
      "summit-certificate:continue" -> certificates.ask(tab, page)
      "summit-proxy:settings" -> showNetworkSettings?.invoke()
      "summit-proxy:without" -> {
        OwnPages.used(tab)
        extensions.extensionProxiesKnown()
      }
      "summit-https:load" -> tab.httpOffer.takeIf { it.isNotEmpty() }?.let { http ->
        OwnPages.used(tab)
        // After this navigation is turned down: a load started inside its decision was cancelled with it.
        handler.post {
          if (tab.page !== page) return@post
          navigateResolved(tab, http)
          tab.httpContinued = http
        }
      }
      "summit-https:continue" -> {
        OwnPages.used(tab)
        privacy.httpsPageAction(tab)
      }
      "summit-otr:private", "summit-otr:normal" -> {
        OwnPages.used(tab)
        offTheRecord.pageAction(tab, page, button)
      }
    }
  }

  /** "New Tor Connection for This Site": the tab's site gets new circuits, and the tab loads again through them. */
  fun newTorConnection(tab: Tab) {
    if (!tab.tor || torContext == null) return
    val host = runCatching { java.net.URI(tab.url).host }.getOrNull()?.lowercase().orEmpty()
    if (host.isEmpty()) return
    torGenerations[host] = ++torCircuitCounter
    giveTorSettings()
    tab.reloadBySummit()
  }

  /** A loaded https page that names its onion service (Onion-Location): the address field offers it. */
  private fun onionLocationReceived(tab: Tab, page: WebPage, url: String) {
    if (!url.startsWith("https://") || !torAvailable) return
    val header = page.getMainResourceHeader("Onion-Location") ?: return
    val offer = TorNative.onionLocationOffer(url, header)
    tab.onionLocation = offer
    if (offer.isEmpty() || !tab.tor) return
    if (JSONObject(torSettings).optBoolean("openOnionAutomatically")) go(offer, tab)
  }

  /** The onion button: the site's onion address, in this Tor tab or in a new one. */
  fun openOnionLocation(tab: Tab) {
    val offer = tab.onionLocation.ifEmpty { return }
    if (tab.tor) go(offer, tab) else newTorTab(offer, after = tab)
  }

  /**
   * What Tor tabs turn off: WebRTC and WebTransport, which could connect outside tor. Protected media is off there too
   * (applySettings): Android would set it up outside tor.
   */
  private fun applyTorPageSettings(tab: Tab, page: WebPage) {
    // Hardened mode, for every page.
    page.settings.setFeatureEnabled("ForceLockdownMode", true)
    page.settings.setFeatureEnabled("PeerConnection", false)
    page.settings.setFeatureEnabled("WebTransport", false)
    page.settings.personalizedLearningEnabled = false
  }

  /** The common user agent (Chrome's reduced one), whatever Settings › User Agent says. */
  private fun torUserAgent(tab: Tab): String = if (tab.desktopSite) desktopUserAgent() else SummitCore.mobileUserAgent()

  val energySaver = EnergySaver(appContext, this)
  // Never destroy a page from inside its own engine callback.
  private val budgetCheck = object : Runnable {
    override fun run() {
      val next = enforcePageBudget(tabs.filter { it.live }, selected, maxLivePages, SystemClock.uptimeMillis(),
        onChanged = {}, discard = { if (inUse(it)) false else { memorySaver.unload(it, patience = 3_000); true } },
        othersWait = loadsLater.isNotEmpty())
      // One at a time: its page asks for the next check. In the background, Android wants pages gone, not new ones.
      val waiting = loadsLater.firstOrNull()
      if (waiting != null && host != null) {
        if (mayLoadMore()) {
          createPage(waiting)
          scheduleTabSync()
        } else handler.postDelayed(this, WAITING_TABS_MS)
      } else if (next != null) handler.postAtTime(this, next)
    }
  }

  fun scheduleBudgetCheck() {
    handler.removeCallbacks(budgetCheck)
    handler.post(budgetCheck)
  }

  private val syncTabState = Runnable { extensions.syncTabs() }

  private fun scheduleTabSync() {
    if (!handler.hasCallbacks(syncTabState)) handler.post(syncTabState)
  }

  internal fun pagesUnloaded() = scheduleTabSync()

  private fun discardPages(keepSelected: Boolean) {
    if (!keepSelected) preview?.let { finishPreview(it, restore = false) }
    // In front there is time to ask a page whether something was typed in it.
    else if (host != null) return tabs.filter { it.live && it !== selected && it !== preview }.forEach(memorySaver::unload)
    discardTabs(tabs.toList(), if (keepSelected) selected else null, onChanged = ::scheduleTabSync, discard = ::discard)
  }

  /** The page uses the camera, the microphone or the screen, sends a file, or its video is in the floating picture. */
  internal fun inUse(tab: Tab) = pictureInPicture.tab === tab || sending(tab) || tab.page?.let { EnergyNative.capturing(it.engineHandle) } == true

  internal fun heldByMedia(tab: Tab) = systemMedia.holds(tab)

  /** The page sends a file. */
  fun sending(tab: Tab) = tab.page?.let { EnergyNative.sending(it.engineHandle) } == true

  /** The downloads and uploads that went on after Summit was left are done: its pages go after a while, as without them. */
  internal fun transfersEnded() {
    handler.removeCallbacks(backgroundDiscard)
    handler.postDelayed(backgroundDiscard, BACKGROUND_DISCARD_MS)
  }

  /**
   * Release a page that is silent and not in use, keeping its history, title and picture. The caller publishes
   * the change.
   */
  fun discard(tab: Tab): Boolean {
    // Unloaded before it loaded: it loads when it is shown.
    loadsLater -= tab
    if (!tab.live || tab.playingAudio || systemMedia.holds(tab) || inUse(tab) || (preview != null && tab === selected)) return false
    if (view?.page === tab.page) view?.setPage(null)
    destroyPage(tab, keepState = true)
    return true
  }

  /** The tab's placeholder page (see Tab.placeholder), for a tab without a live page. */
  fun ensurePlaceholder(tab: Tab) {
    if (tab.page != null || tab.placeholder != null || tab.isolated) return
    extensions.preparePage("")
    tab.placeholder = WebPage(contextFor(tab.private))
  }

  private fun destroyPage(tab: Tab, keepState: Boolean) {
    translation.invalidate(tab)
    pictureInPicture.pageGone(tab)
    if (savedDetails.pending?.tab === tab) savedDetails.dismiss()
    pictures.invalidate(tab, keepPicture = keepState)
    if (!keepState) {
      loadsLater -= tab
      tab.placeholder?.let { tab.placeholder = null; it.destroy() }
    }
    val page = tab.page ?: return
    works.airos.summit.core.SignIns.cancel(page.engineHandle)
    permissionPrompts.removeAll { it.tab === tab }
    signIns.closed(tab)
    callMicrophone.closed(tab)
    secureFiles.closed(tab)
    externalLinks.closed(tab)
    contentBlocker.pageClosed(extensions.pageIdOf(tab))
    tab.stoppedRequests = 0
    forms.drop(tab)
    if (keepState) tab.state = tab.pageState()
    tab.formRefused = false
    tab.page = null
    hiddenPages.schedule()
    tab.askedToUnload = false
    tab.formKeptUntil = 0
    tab.editedForm = null
    tab.playingAudio = false
    tab.capture = 0
    callMicrophone.changed()
    tab.heardAt = 0
    systemMedia.changed()
    tab.loading = false
    page.destroy()
    Log.i(TAG, "discarded tab ${tab.id}")
  }

  /** Keeps a small picture of the page for the tab switcher. */
  fun capturePicture(tab: Tab) {
    val page = tab.page ?: return
    if (page.view == null || !pictures.begin(tab)) return
    page.captureSnapshot(WebPage.SNAPSHOT_REGION_VISIBLE, PICTURE_WIDTH, PICTURE_HEIGHT) { bitmap ->
      if (pictures.finish(tab, bitmap?.allocationByteCount ?: 0) && bitmap != null) tab.picture = bitmap.asImageBitmap()
    }
  }

  // ---------------------------------------------------------------- find in page

  var pickingElement by mutableStateOf<Tab?>(null)

  /**
   * The find bar: null when closed, else how many matches the page has. It is of the page it was opened on: another tab
   * or the next page closes it, as in Chrome.
   */
  var findMatches by mutableStateOf<Int?>(null)
    private set
  var findMore by mutableStateOf(false)
    private set
  /** The selected match's position among [findMatches], from 0, or -1 if not known. */
  var findIndex by mutableStateOf(-1)
    private set

  /** Counts the times the bar was asked for: while it is open, its text is selected again. */
  var findRequests by mutableStateOf(0)
    private set

  fun startFind() {
    findRequests++
    if (findMatches != null) return
    findMatches = 0
    findMore = false
    findIndex = -1
  }

  fun find(text: String) {
    val page = selected?.page ?: return
    if (text.isEmpty()) {
      page.clearMatches()
      findMatches = 0
      findIndex = -1
      return
    }
    page.findAllAsync(text, 0) { index, count, more ->
      findMatches = count
      findMore = more
      findIndex = index
    }
  }

  fun findNext(forward: Boolean) {
    selected?.page?.findNext(forward)
  }

  fun endFind() {
    if (findMatches == null) return
    selected?.page?.clearMatches()
    findMatches = null
  }

  // ---------------------------------------------------------------- files

  /** Lets the person pick documents for a file field (the activity's document picker). */
  fun interface FilePicker {
    fun pick(mimeTypes: List<String>, multiple: Boolean, done: (List<android.net.Uri>?) -> Unit)
  }
  var filePicker: FilePicker? = null

  /** Android's picker for a new file (#954), and for a folder; null when the person chose none. */
  fun interface PlacePicker { fun pick(name: String, type: String, done: (android.net.Uri?) -> Unit) }
  var placePicker: PlacePicker? = null
  fun interface FolderPicker { fun pick(start: android.net.Uri?, done: (android.net.Uri?) -> Unit) }
  private var folderDrop: FolderDrop? = null

  internal fun dropFolder(uri: android.net.Uri, x: Float, y: Float): Boolean {
    val page = visibleTab?.page ?: return false
    val drop = FolderDrop(page, uri)
    folderDrop = drop
    handler.postDelayed({ if (folderDrop === drop) folderDrop = null }, 5000)
    drop.dispatch(x, y)
    return true
  }

  var folderPicker: FolderPicker? = null

  // ---------------------------------------------------------------- context menus

  /** Text selected by a long press on the shown page (TextSelection), with its handles and bar. */
  var textSelection by mutableStateOf<TextSelection?>(null)
    private set

  private fun selectText(tab: Tab, page: WebPage, x: Float, y: Float) {
    textSelection?.end()
    val selection = TextSelection(tab, page, appContext.assets) { ended ->
      if (textSelection === ended) textSelection = null
    }
    textSelection = selection
    selection.start(x, y)
  }

  /** Searches for text (the selection's Web search) in a new tab after `after`, of the same kind. */
  fun searchInNewTab(after: Tab, text: String) {
    if (text.isBlank() || hides(after)) return
    val tab = newTab(private = after.private, after = after, tor = after.tor, container = after.container)
    tab.focusAddress = false
    // From an off-the-record visit the new tab is an ordinary one, as its address field's search is (#778).
    go(text, tab, privateEngine = after.private)
  }

  fun endTextSelection() {
    textSelection?.end()
  }

  // Scrolling moves the selection with the page: its handles wait until the page stops, then look where it is. The
  // page lays out again for the toolbars' new place once scrolling stops (applyCover), which moves what it reports
  // (not what it shows): look after that.
  private val refreshTextSelection = object : Runnable {
    override fun run() {
      if (handler.hasCallbacks(applyCover)) handler.postDelayed(this, TEXT_SELECTION_SETTLE_MS)
      else textSelection?.refresh()
    }
  }

  /** The shown page scrolled, was touched or laid out again: the selection's handles wait, then look again. */
  fun textSelectionMoved() {
    val selection = textSelection ?: return
    selection.moving = true
    handler.removeCallbacks(refreshTextSelection)
    handler.postDelayed(refreshTextSelection, TEXT_SELECTION_SETTLE_MS)
  }

  /** A long press on a link, an image, a video or a field (WebPageChromeClient.onContextMenu), shown by the interface. */
  class ContextMenu(val tab: Tab, val menu: org.wpewebkit.wpeview.WPEContextMenu,
    val extensionMenus: List<works.airos.summit.extensions.Extensions.ExtensionMenu> = emptyList())

  var contextMenu by mutableStateOf<ContextMenu?>(null)

  /** Downloads an address from the context menu, as the page would (its cookies, its referrer). */
  fun downloadFromPage(tab: Tab, url: String) {
    secureFiles.download(tab, url)
  }

  /** Downloads a file again that broke off or was cancelled: from its start, in the session it was in. */
  fun retryDownload(item: Downloads.Item) {
    val tab = selected?.takeIf { it.private == item.private && it.tor == item.tor }
      ?: tabs.firstOrNull { it.private == item.private && it.tor == item.tor }
      ?: return showBarMessage(BarMessage(if (item.tor) "Open a Tor tab to try again" else "Open a tab to try again"))
    downloads.items.remove(item)
    // A tab without a page, such as the start page, asks for the address as if it was typed.
    tab.page?.downloadUrl(item.url) ?: navigateResolved(tab, item.url)
  }

  /**
   * A question with two answers for the person (repeated downloads, risky files), one at a time. [closed]: a tab
   * closed; true when no one is left who wants the answer, and the question goes. [over]: whether a page of this tab
   * asked, so that the question shows over it; null for Summit's own questions.
   */
  class Question(val title: String, val text: String, val yes: String, val no: String, val closed: ((Tab) -> Boolean)? = null,
    val over: ((Tab) -> Boolean)? = null, val answer: (Boolean) -> Unit)

  private val questions = mutableStateListOf<Question>()
  /** The one to show now. A page's waits while its tab is not in front. */
  val question: Question? get() {
    val tab = visibleTab
    return questions.firstOrNull { it.over == null || tab != null && it.over.invoke(tab) }
  }

  fun ask(next: Question) {
    questions += next
  }

  /** The questions that a closed tab's pages asked go with it. */
  private fun questionsWithout(tab: Tab) {
    questions.removeAll { it.closed?.invoke(tab) == true }
  }

  /** Whoever asked no longer wants the answer. */
  fun withdraw(gone: Question) {
    questions.remove(gone)
  }

  /** The interface answered this question. */
  fun answerQuestion(answered: Question, yes: Boolean) {
    if (questions.remove(answered)) answered.answer(yes)
  }

  // Sites allowed to download several files by themselves, until Summit quits, and the downloads waiting for an answer:
  // each for tabs of one kind (Tab.kind).
  private val multipleDownloadSites = HashSet<Pair<Int, String>>()
  private val heldDownloads = HashMap<Pair<Int, String>, MutableList<Pair<Tab, WPEDownload>>>()

  /**
   * A page's download (#436), as air/OS and Linux: a page's second download without a tap in between waits behind
   * "SITE wants to download multiple files"; Allow saves the waiting ones and lets the site do it until Summit quits,
   * Block cancels them.
   */
  private fun pageDownload(tab: Tab, download: WPEDownload) {
    if (safeBrowsing.stopDownload(tab, download.url.toString())) {
      download.cancel()
      return
    }
    val site = (if (tab.url.startsWith("http")) contentBlocker.shieldChoices(tab.url).optString("site") else "")
      .ifEmpty { download.url.host.orEmpty() }
    if (download.hasGesture()) {
      tab.autoDownloadSite = site
      tab.autoDownloads = 0
    } else {
      if (tab.autoDownloadSite != site) {
        tab.autoDownloadSite = site
        tab.autoDownloads = 0
      }
      tab.autoDownloads++
      val asked = tab.kind to site
      if (tab.autoDownloads > 1 && asked !in multipleDownloadSites) {
        val held = heldDownloads.getOrPut(asked) { mutableListOf() }
        held += tab to download
        Log.i(TAG, "download held: $site wants to download multiple files")
        if (held.size == 1) ask(Question("$site wants to download multiple files",
          "It started another download by itself, without a tap.", "Allow", "Block", closed = { gone ->
          held.filter { it.first === gone }.forEach { it.second.cancel() }
          held.removeAll { it.first === gone }
          held.isEmpty().also { if (it) heldDownloads.remove(asked) }
        }, over = { shown -> held.any { it.first === shown } }) { allow ->
          val waiting = heldDownloads.remove(asked).orEmpty()
          if (allow) multipleDownloadSites += asked
          for ((owner, item) in waiting) {
            if (allow) downloads.start(item, owner.private, owner.tor, owner.url, owner.recorded, owner.id) else item.cancel()
          }
        })
        return
      }
    }
    downloads.start(download, tab.private, tab.tor, tab.url, tab.recorded, tab.id)
  }

  // ---------------------------------------------------------------- permissions

  /** A site's request waiting for an answer, shown by the interface. */
  class PermissionPrompt(val tab: Tab, val request: WPEPermissionRequest, val origin: String, val permissions: List<String>) {
    val site: String get() = SummitCore.shortAddress(origin)
  }

  // LAN and loopback can ask concurrently. Never overwrite an unanswered request.
  private val permissionPrompts = mutableStateListOf<PermissionPrompt>()
  /** The one to show now: a question is only over its own tab, and waits while another one is in front. */
  val permissionPrompt: PermissionPrompt? get() = visibleTab?.takeUnless { hides(it) }?.let { tab ->
    permissionPrompts.firstOrNull { it.tab === tab }
  }

  /** Grants Android runtime permissions (location, notifications) for page permissions. */
  fun interface SystemPermissions {
    fun request(permissions: List<String>, done: (Boolean) -> Unit)
  }
  var systemPermissions: SystemPermissions? = null

  private fun handlePermission(tab: Tab, request: WPEPermissionRequest) {
    val origin = request.origin.toString().trimEnd('/')
    val permissions = request.resources.map {
      when (it) {
        WPEPermissionRequest.RESOURCE_LOCATION -> "geolocation"
        WPEPermissionRequest.RESOURCE_NOTIFICATIONS -> "notifications"
        WPEPermissionRequest.RESOURCE_LOCAL_NETWORK -> "local-network"
        WPEPermissionRequest.RESOURCE_LOOPBACK -> "loopback-network"
        WPEPermissionRequest.RESOURCE_CAMERA -> "camera"
        WPEPermissionRequest.RESOURCE_MICROPHONE -> "microphone"
        WPEPermissionRequest.RESOURCE_CLIPBOARD -> "clipboard"
        WPEPermissionRequest.RESOURCE_PROTECTED_MEDIA -> "protected-media"
        else -> it
      }
    }
    if (tab.tor && permissions.any { it == "local-network" || it == "loopback-network" || it == "protected-media" }) {
      request.deny()
      return
    }
    if ("microphone" in permissions && callMicrophone.refuses(tab)) return request.deny()
    // Saved, timed and this visit's answers (#344, Permissions.kt).
    when (Permissions.get(this).answer(tab, origin, permissions)) {
      "allow" -> grantSystem(permissions) { granted -> if (granted) request.grant() else request.deny() }
      "deny" -> request.deny()
      else -> permissionPrompts += PermissionPrompt(tab, request, origin, permissions)
    }
  }

  /** The interface answered [permissionPrompt], for how long (null: this request only). */
  fun answerPermission(prompt: PermissionPrompt, allow: Boolean, duration: Permissions.Duration?) {
    if (!permissionPrompts.remove(prompt)) return
    // A player asks for audio and video apart, and again for each quality: one answer serves them all.
    val same = permissionPrompts.filter { it.tab === prompt.tab && it.origin == prompt.origin &&
      it.permissions == prompt.permissions && it.permissions == listOf("protected-media") }
    permissionPrompts.removeAll(same)
    same.forEach { if (allow) it.request.grant() else it.request.deny() }
    fun save(answer: Boolean) = Permissions.get(this).remember(prompt.tab, prompt.origin, prompt.permissions, answer, duration)
    if (!allow) {
      save(false)
      prompt.request.deny()
      return
    }
    grantSystem(prompt.permissions) { granted ->
      if (granted) save(true)
      if (granted) prompt.request.grant() else prompt.request.deny()
    }
  }

  /** Asks Android for what a web permission needs ("notifications", ...), as for a site. */
  fun requestSystemPermission(permission: String, done: (Boolean) -> Unit = {}) = grantSystem(listOf(permission), done)

  private fun grantSystem(permissions: List<String>, done: (Boolean) -> Unit) {
    val system = permissions.mapNotNull {
      when (it) {
        "geolocation" -> android.Manifest.permission.ACCESS_FINE_LOCATION
        "notifications" -> android.Manifest.permission.POST_NOTIFICATIONS
        "camera" -> android.Manifest.permission.CAMERA
        "microphone" -> android.Manifest.permission.RECORD_AUDIO
        else -> null
      }
    }
    val host = systemPermissions
    if (system.isEmpty() || host == null) done(system.isEmpty()) else host.request(system, done)
  }
}
