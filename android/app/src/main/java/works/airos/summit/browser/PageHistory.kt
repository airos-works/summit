package works.airos.summit.browser

import org.json.JSONArray
import org.wpewebkit.wpeview.WebPage

internal object PageHistoryNative {
  @JvmStatic external fun pages(view: Long, forward: Boolean): String
  @JvmStatic external fun go(view: Long, offset: Int)
}

/** The pages a tab was on before this one, and those after it (#829), as its Back and Forward buttons list them. */
object PageHistory {
  /** [offset] is the way there from the page shown. */
  class Entry(val title: String, val url: String, val offset: Int)

  /** The nearest first. */
  fun pages(browser: Browser, tab: Tab, forward: Boolean): List<Entry> =
    if (browser.hides(tab)) emptyList() else list(tab, forward)

  private fun list(tab: Tab, forward: Boolean): List<Entry> {
    val pages = JSONArray(PageHistoryNative.pages(tab.page?.engineHandle ?: return emptyList(), forward))
    val entries = (0 until pages.length()).map { i ->
      val page = pages.getJSONObject(i)
      Entry(page.optString("title"), page.optString("url"), if (forward) i + 1 else -i - 1)
    }
    // The engine counts each try to load a page that fails as one more page.
    return if (OwnPages.shown(tab)) entries.dropWhile { it.url == tab.url } else entries
  }

  /** Whether the tab has a page before (or after) the one shown. */
  fun has(tab: Tab, page: WebPage, forward: Boolean) =
    (if (forward) page.canGoForward() else page.canGoBack()) && (!OwnPages.shown(tab) || list(tab, forward).isNotEmpty())

  fun step(tab: Tab, forward: Boolean) {
    val page = tab.page ?: return
    tab.loadStart = FormResends.PERSON
    tab.byForgetting.starts(person = true)
    if (OwnPages.shown(tab)) list(tab, forward).firstOrNull()?.let { go(tab, it) }
    else if (forward) page.goForward() else page.goBack()
  }

  fun go(tab: Tab, entry: Entry) {
    tab.loadStart = FormResends.PERSON
    tab.byForgetting.starts(person = true)
    PageHistoryNative.go(tab.page?.engineHandle ?: 0, entry.offset)
  }
}
