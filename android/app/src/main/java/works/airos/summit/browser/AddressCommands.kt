package works.airos.summit.browser

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import org.json.JSONArray
import works.airos.summit.core.SummitCore

/** AddressJni.cpp. */
internal object AddressNative {
  @JvmStatic external fun commands(typed: String, supported: String, page: Boolean, privateTab: Boolean, tor: Boolean): String
  @JvmStatic external fun commandPicked(typed: String, id: String)
  @JvmStatic external fun wordAddress(text: String): String
  // Where typed sites lead (#722).
  @JvmStatic external fun typed(tab: Long, url: String)
  @JvmStatic external fun forgetTyped(tab: Long)
  @JvmStatic external fun committed(tab: Long, url: String, title: String): Boolean
  @JvmStatic external fun titled(tab: Long, url: String, title: String): Boolean
  /** Whether Reload loads [url], the tab's address, and not the page it shows (#812, #821). */
  @JvmStatic external fun reloadLoads(asked: String, noPage: Boolean, url: String): Boolean
  // Searching one site, and engines of the person's own (#721).
  @JvmStatic external fun siteSearchHint(text: String, privateTab: Boolean): String
  @JvmStatic external fun siteSearchEnter(text: String, privateTab: Boolean): String
  @JvmStatic external fun siteSearchURL(text: String): String
  @JvmStatic external fun siteSearchLeave()
  // Suggestions from the search engine (#825): SearchSuggestions.
  @JvmStatic external fun suggestTyped(text: String): String
  @JvmStatic external fun suggestDue(request: Long): String
  @JvmStatic external fun suggestAsk(request: Long, url: String)
  @JvmStatic external fun suggestAnswered(request: Long): String
  @JvmStatic external fun suggestStop(forget: Boolean)
  @JvmStatic external fun suggestNote(): String
  @JvmStatic external fun engines(): String
  @JvmStatic external fun saveEngine(json: String): String
  @JvmStatic external fun removeEngine(id: String)
  @JvmStatic external fun openSearchScript(): String
  @JvmStatic external fun openSearchLinks(answer: String, page: String): String
  @JvmStatic external fun openSearchEngine(document: String): String
}

/**
 * Browser commands in the address field (#631, #723): the shared ids and words (core/Commands), those this app has.
 * [screen] shows what is not in the browser itself, such as History.
 */
class AddressCommands(private val browser: Browser, private val context: Context) {
  /** Set by BrowserScreen: opens a panel for a command, or false. */
  internal var screen: ((id: String) -> Unit)? = null

  private val onScreen = listOf("show-bookmarks", "show-history", "clear-history", "device-tabs", "show-reading-list", "downloads", "extensions", "privacy-report", "share",
    "settings:general", "settings:sync", "settings:browsing", "settings:languages", "settings:since-last-visit", "settings:privacy",
    "settings:security", "settings:network", "settings:data", "settings:sites", "settings:developer")
  private val actions: Map<String, (Tab) -> Unit> = mapOf(
    "new-tab" to { _ -> browser.newTab() },
    "new-private-window" to { _ -> browser.newTab(private = true) },
    "reopen-closed-tab" to { _ -> browser.reopenClosedTab() },
    "close-tab" to { tab -> browser.close(tab) },
    "duplicate-tab" to { tab -> browser.duplicate(tab) },
    "rename-tab" to { tab -> browser.labelEdit = Browser.LabelEdit(tab, icon = false) },
    "tab-icon" to { tab -> browser.labelEdit = Browser.LabelEdit(tab, icon = true) },
    "tidy-tabs" to { tab -> browser.groups.tidy(tab.private) },
    "mute-site" to { tab -> browser.siteSound.set(tab, !browser.siteSound.muted(tab)) },
    "reload" to { tab -> browser.reload(tab) },
    "reader" to { tab -> browser.reader.toggle(tab) },
    "find" to { _ -> browser.startFind() },
    "add-search-engine" to { tab -> browser.engines.offer(tab) },
    "capture-visible" to { tab -> browser.capture.visible(tab) },
    "capture-page" to { tab -> browser.capture.full(tab) },
    "bookmark" to { tab ->
      if (tab.url.startsWith("http") && !SummitCore.isBookmarked(tab.url)) {
        SummitCore.toggleBookmark(tab.url, tab.title)
        browser.extensions.bookmarksChanged()
        browser.showBarMessage(Browser.BarMessage("Bookmark added"))
      }
    },
    "add-reading-list" to { tab -> SummitCore.addToReadingList(tab.url, tab.title) },
    "copy-clean-link" to { tab -> copy(browser.privacy.cleanLink(tab.url)) },
    "copy-address" to { tab -> copy(browser.privacy.copiedAddress(tab, tab.url)) },
  )
  // On a phone these open tabs, not windows.
  private val names = mapOf("new-private-window" to "New Private Tab")
  private val supported = JSONArray(actions.keys + onScreen).toString()

  /** The rows for typed text; the one Enter runs is [SummitCore.Page.preferred]. */
  fun rows(typed: String, tab: Tab): List<SummitCore.Page> {
    val page = tab.live && (tab.url.startsWith("https://") || tab.url.startsWith("http://"))
    val list = JSONArray(AddressNative.commands(typed, supported, page, tab.private, tab.tor))
    return (0 until list.length()).map { list.getJSONObject(it) }.map {
      val id = it.getString("id")
      SummitCore.Page(it.getString("url"), names[id] ?: it.getString("title"), command = id, preferred = it.getBoolean("preferred"))
    }
  }

  fun run(tab: Tab, row: SummitCore.Page, typed: String) {
    if (row.command == "=") return copy(row.url)
    if (!tab.private && !tab.tor) {
      AddressNative.commandPicked(typed, row.command)
      SummitCore.save()
    }
    run(tab, row.command)
  }

  /** A command by its id, for a key. */
  fun run(tab: Tab, id: String) {
    actions[id]?.invoke(tab) ?: screen?.invoke(id)
  }

  private fun copy(text: String) {
    context.getSystemService(ClipboardManager::class.java)?.setPrimaryClip(ClipData.newPlainText("Link", text))
  }
}
