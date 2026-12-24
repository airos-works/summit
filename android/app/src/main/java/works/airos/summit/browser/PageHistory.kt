package works.airos.summit.browser

import org.json.JSONArray

internal object PageHistoryNative {
  @JvmStatic external fun pages(view: Long, forward: Boolean): String
  @JvmStatic external fun go(view: Long, offset: Int)
}

/** The pages a tab was on before this one, and those after it (#829), as its Back and Forward buttons list them. */
object PageHistory {
  /** [offset] is the way there from the page shown. */
  class Entry(val title: String, val url: String, val offset: Int)

  /** The nearest first. */
  fun pages(browser: Browser, tab: Tab, forward: Boolean): List<Entry> {
    if (tab.private && browser.privateLocked) return emptyList()
    val pages = JSONArray(PageHistoryNative.pages(tab.page?.engineHandle ?: return emptyList(), forward))
    return (0 until pages.length()).map { i ->
      val page = pages.getJSONObject(i)
      Entry(page.optString("title"), page.optString("url"), if (forward) i + 1 else -i - 1)
    }
  }

  fun go(tab: Tab, entry: Entry) = PageHistoryNative.go(tab.page?.engineHandle ?: 0, entry.offset)
}
