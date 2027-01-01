package works.airos.summit.browser

import android.util.Base64
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.ImageBitmap
import org.wpewebkit.wpeview.WebPage

/**
 * A tab. Its [page] exists only while the tab is "live": Summit keeps a
 * bounded number of pages and discards the least recently used ones, keeping
 * the address, title, picture and back/forward list ([state]), as air/OS's
 * Summit unloads tabs when memory is low. A discarded tab loads again when it
 * is shown.
 */
class Tab(val id: Long, val private: Boolean, url: String, title: String = "", val tor: Boolean = false,
  val visit: Visit? = null, container: Container? = null) {
  /** Shared only by the tabs opened within one off-the-record visit. */
  class Visit(val id: Long, val site: String, val context: org.wpewebkit.wpeview.WebContext)
  // A private link opened from a container must never inherit a persistent store.
  val container = container.takeUnless { private || tor || visit != null }
  val containerId get() = container?.id ?: 0
  // Tabs in a separate store must never be reported as the extension's
  // default cookie store, including when they have been discarded.
  val isolated get() = tor || visit != null || container != null
  /** summit::BrowsingKind: what the person answers in a tab counts in tabs of its kind only. */
  val kind get() = if (tor) 2 else if (private || visit != null) 1 else 0
  /** Kept with the closed tabs: nothing of private and Tor tabs or of a visit off the record is. */
  val recorded get() = !private && !tor && visit == null
  /** HTTPS can still ask for an off-the-record visit until the response commits. */
  var awaitingResponse = false
  /** Restored before its site ever answered: until a page of it is there, it counts as one that still waits. */
  internal var neverAnswered = false
  /**
   * A site has answered in the tab at least once: lastCommittedUrl is the last that did. Not yet one that waits, was
   * stopped before, or has not begun to load.
   */
  internal val hasAnswered get() = !neverAnswered && (lastCommittedUrl.isNotEmpty() || !url.startsWith("https://"))
  /** The previous page is still safe to restore if Android stops us during that load. */
  var lastCommittedUrl = ""
  internal var safetyWarning by mutableStateOf<SafeBrowsing.Warning?>(null)
  internal var allowedNavigation: String? = null
  var url by mutableStateOf(url)
  /** The address of the page the tab shows (its last committed load), private tabs' too; a new tab's to begin with. */
  internal var committedUrl = url
  /** The address of a load that has started while the previous page still shows; "" once its page is there. */
  internal var arriving = ""
  /** The app itself loads [url] (typed, a bookmark, a new tab): it shows before its page is there. */
  internal var appLoad = false
  /** The live page has shown one (or is blank for the page that opened it), not only an address it will load (#821). */
  internal var hasPage = false
  var title by mutableStateOf(title)
  /** The name and the icon (an emoji, or one or two letters) the person gave it (#712); "" for the page's own. */
  var name by mutableStateOf("")
    internal set
  var emblem by mutableStateOf("")
    internal set
  /** When it was last in front or opened, in seconds since the epoch; kept with the session (TabArchive). */
  internal var lastUsed = System.currentTimeMillis() / 1000
  var progress by mutableIntStateOf(0)
  internal var translation by mutableStateOf<PageTranslation.State?>(null)
  var loading by mutableStateOf(false)
  var canGoBack by mutableStateOf(false)
  var canGoForward by mutableStateOf(false)
  /** The page as it was last seen, for the tab switcher. */
  var picture by mutableStateOf<ImageBitmap?>(null)
  var icon by mutableStateOf<ImageBitmap?>(null)
  /** The icons of the sites it was on, for its Back and Forward lists (#829); the latest [ICONS]. */
  private val icons = object : LinkedHashMap<String, ImageBitmap>() {
    override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ImageBitmap>?) = size > ICONS
  }
  internal fun iconOf(url: String): ImageBitmap? = icons[android.net.Uri.parse(url).host.orEmpty()]
  internal fun keepIcon(url: String) {
    val host = android.net.Uri.parse(url).host.orEmpty()
    icon?.takeIf { host.isNotEmpty() }?.let { icons[host] = it }
  }
  internal var mediaDocument by mutableIntStateOf(0)
  /** The mediaDocument of the page that is shown: a load that has only started has its own already. */
  internal var committedDocument = 0
  /** When it last began to sound (uptime), 0 for a page that has not (SystemMedia). */
  internal var heardAt = 0L
  var playingAudio by mutableStateOf(false)
  /** The devices the page uses: 1 the camera, 2 the microphone, 3 both (#832). */
  var capture by mutableIntStateOf(0)
  /** The page's web process ended while the tab was shown. */
  var crashed by mutableStateOf(false)
  /**
   * Downloads the tab's page started by itself on this site since the last one a tap started (#436): a second one
   * waits for the person's leave.
   */
  var autoDownloadSite = ""
  var autoDownloads = 0
  /** The tab whose page opened this one; Back on the first page closes this tab and returns there. */
  var openerId: Long = 0
  /** Pending window creation request, consumed by the first page. */
  var openerCommand = ""
  /** A blank tab the person opened: the address field takes the focus (and the keyboard comes up). */
  var focusAddress by mutableStateOf(false)
  /** Asks sites for their desktop layout (the desktop user agent). */
  /** Whether the page was made for an extension's own pages (it shows no others). */
  var extensionPage = false
  /**
   * While the tab has no live page (discarded, or restored and not shown yet):
   * an empty page that never loads, so that extensions see the tab as on air/OS
   * (whose discarded tabs keep an unloaded view). It becomes the tab's page when
   * the tab is shown.
   */
  var placeholder: org.wpewebkit.wpeview.WebPage? = null
  /** Last placeholder reported to extensions, "" for a live page, null before the first report. */
  var reportedDiscarded: String? = null
  /** When the tab's live page was made (SystemClock.uptimeMillis). */
  var pageCreated = 0L
  /** The stores' card (Extensions.updateStoreOffer): shown on this page, or dismissed for this address. */
  var storeOfferShown = false
  var storeOfferDismissed = ""
  var desktopSite by mutableStateOf(false)
  /** Pinned (tabs.update({pinned})): kept before the other tabs, as Chrome does. */
  var space by mutableStateOf("")
  var pinTitle by mutableStateOf("")
  var pinId by mutableStateOf("")
  var pinned by mutableStateOf(false)
  var pinTarget by mutableStateOf("")
  /** At another page than its pin's (#1357): it has a mark then. */
  val leftPin by androidx.compose.runtime.derivedStateOf { pinned && pinTarget.isNotEmpty() && TabRules.leftPin(pinTarget, this.url) }
  /** The group the tab is in (#741); its tabs are next to each other. Pinned tabs are in none. */
  var group by mutableStateOf<TabGroup?>(null)
    internal set
  var selectionOrder = 0L
  /** The active tab of this logical browser window and its additional highlighted tabs. */
  var activeInWindow = false
  var highlighted by mutableStateOf(false)
  /** What extensions were last told of the tab's pin (BWebKitContext::SetBrowserTabPinned), by its page. */
  var reportedPinned = ""
  /**
   * The window extensions see the tab in: 0 for the app's window (Extensions.WINDOW), or a window of its own for a
   * tab windows.create({type: "popup"}) opened (an identity.launchWebAuthFlow sign-in page), which windows.remove
   * then closes.
   */
  var extensionWindow by mutableStateOf(0L)
  /** The app from the Home screen whose window the tab is in (#951); extensions see that as a popup's. */
  var app: WebApps.App? = null
  /** Extensions' settings (TABS command): unloaded by the memory budget, Firefox's successorTabId, zoom mode. */
  var autoDiscardable = true
  var successorId = 0L
  var zoomMode = "automatic"
  /** The page's zoom, 1 for 100 %. */
  var zoom by mutableStateOf(1.0)
  /**
   * A Tor tab's address that waits for tor to connect (#357): the tab shows the Tor page (summit:tor) until then, and
   * nothing it loads goes out before.
   */
  var torPending: String? = null
  /** The onion address the page's Onion-Location header offers (#357), or "". */
  var onionLocation by mutableStateOf("")
  /** The onion address the tab could not load outside Tor (its error page's Open in a Tor Tab). */
  var blockedOnion = ""
  /** The address whose main-frame load failed and whose error page shows (or is about to): not a visit. */
  var failedLoad = ""
  /** The address its last main-frame navigation asked for, before the engine tried https in its place (#1016). */
  internal var askedUrl = ""
  /** Typed without a scheme, and loaded over https alone, as the host has had it: the http address its error page offers. */
  internal var httpOffer = ""
  /** The http address chosen on that page: when https is what fails again, the site demands it. */
  internal var httpContinued = ""
  /** Its error page says that there is no network, and loads the page again when there is one. */
  internal var offline = false
  /** The error page's own load (loadAlternateHtml) has yet to start. */
  var errorPageComing = false
  /** What the buttons of Summit's own page in the tab are known by (OwnPages), or "". */
  internal var ownPageToken = ""
  /** The address in whose place it is. */
  internal var ownPageAddress = ""
  /** It is not there yet. */
  internal var ownPageComing = false
  /** HTTPS-Only (#529): the https address it sent the tab to instead of an http one, until that loads or fails. */
  var httpsOnlyUrl = ""
  /** The http address the HTTPS-Only page shown in the tab offers. */
  var httpsOnlyHttpUrl = ""
  /** Where its last main-frame navigation went: the source of a server redirect that follows it (bounce tracking). */
  var lastNavigationTarget = ""
  /** How the document came (#415): the address field's lock and the certificate sheet; null for http or unknown. */
  var connection by mutableStateOf<Connection?>(null)
  /** Requests Summit's content blocker stopped on the page (the shield's count, #346). */
  var stoppedRequests by mutableIntStateOf(0)
  /** A script read can change the open shield without changing its badge. */
  var protectionsVersion by mutableIntStateOf(0)

  var page: WebPage? = null
    internal set
  /** The back/forward list and scroll positions of a discarded page, or of a tab restored and not shown yet. */
  internal var state: ByteArray? = null

  /** Summit loads the page again by itself: a form is not sent for that. */
  internal fun reloadBySummit() {
    loadStart = FormResends.SUMMIT
    page?.reload()
  }

  /** The back/forward list now (#627), the live page's first; null for a tab whose visits are not kept. */
  internal fun sessionState(): ByteArray? =
    if (private || tor || visit != null) null else pageState() ?: state

  /** The live page's back/forward list; in Reader view as it was before, with the page's own scroll place and zoom. */
  internal fun pageState(): ByteArray? =
    if (readerActive) readerState else page?.let { page -> runCatching { page.saveState() }.getOrNull() }
  /** Reader view (#639, Reader.kt): the page is an article; the article is shown; it is about to load; the page it was
   * last shown for. The generation tells answers of a page that has gone. */
  var readerAvailable by mutableStateOf(false)
    internal set
  var readerActive by mutableStateOf(false)
    internal set
  internal var readerComing = false
  internal var readerShown = ""
  internal var readerGeneration = 0
  /** The back/forward list with the page's scroll place, from before the article took its place. */
  internal var readerState: ByteArray? = null
  /** The page is, and the page being loaded will be, the answer to a form sent (POST): Energy Saver keeps it loaded. */
  internal var postPage = false
  internal var postPending = false
  /** Who wanted the load (#912, FormResends), and the page's no to a form sent again, until another page shows. */
  internal var loadStart = FormResends.PAGE
  internal var formRefused = false
  /** What Forget This Site loads in the tab is not recorded. */
  internal val byForgetting = LoadedByForgetting()
  /** The page stays loaded until then (uptime): a form has changes, or the page did not answer. */
  internal var formKeptUntil = 0L
  /** Whether something was typed in the page, as it said since the tab was last shown (HiddenPages). */
  internal var editedForm: Boolean? = null
  /** The page is being asked for changed forms, and goes when it has none (MemorySaver.unload). */
  internal var askedToUnload = false
  /** Uptime when the tab was last on screen, for choosing which pages to discard. */
  var lastShown: Long = 0
    internal set

  internal val use = MemorySaver.Use()

  val live: Boolean get() = page != null

  private val onItsWay get() = awaitingResponse && hasAnswered && lastCommittedUrl.isNotEmpty()

  /** As kept with closed tabs: the last page that answered while the next is on its way. One without any is in no file. */
  internal fun closedRecord() = org.json.JSONObject().put("url", if (onItsWay) lastCommittedUrl else url).put("title", if (onItsWay) "" else title)
    .put("unanswered", !hasAnswered).put("name", name).put("icon", emblem)
    .put("space", space).put("pinTitle", pinTitle).put("state", textOf(state)).put("pinned", pinned).put("pinTarget", pinTarget).put("container", container?.id ?: 0)
    .put("group", group?.let { org.json.JSONObject().put("title", it.title).put("color", it.color) })

  /** The name and icon a session or a closed tab kept. */
  internal fun takeLabel(saved: org.json.JSONObject?) {
    name = saved?.optString("name").orEmpty()
    emblem = saved?.optString("icon").orEmpty()
  }

  companion object {
    private const val ICONS = 40
    /** A back/forward list as the profile's JSON has it; null for none. */
    internal fun textOf(state: ByteArray?): String? = state?.let { Base64.encodeToString(it, Base64.NO_WRAP) }
    /** The "state" of a saved tab (SummitCore.session, takeClosedSession). */
    internal fun stateOf(text: Any?): ByteArray? =
      (text as? String)?.let { runCatching { Base64.decode(it, Base64.DEFAULT) }.getOrNull() }?.takeIf { it.isNotEmpty() }
  }

  /**
   * The tab's own name, else the page's title: a blank tab (about:blank, the new tab page) is a New Tab, as in Chrome.
   * One that a page opened is not: that page can write into it.
   */
  val displayTitle: String
    get() = pinTitle.ifEmpty { name.ifEmpty { pageTitle } }
  val pageTitle: String
    get() = title.ifBlank { url.takeUnless { it.isBlank() || it == "about:blank" } ?: if (openerId != 0L) "about:blank" else if (tor) "Tor Tab" else "New Tab" }
}
