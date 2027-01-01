package works.airos.summit.browser

import android.content.Context
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import org.json.JSONTokener
import org.wpewebkit.wpeview.WebPage
import works.airos.summit.core.SummitCore

/**
 * Reader view (#639, docs/reader-mode.md): once a page has loaded, a light probe asks whether it is an article; the
 * button in the address field then shows the article alone, taken out and cleaned by the same scripts as on the desktops
 * (resources/reader, core ReaderScripts.h), in a world of its own. The article stands in for the page at its address, so
 * the address, the back/forward list, bookmarks and the saved session have the page's own; leaving loads the page again.
 */
internal class Reader(private val browser: Browser, private val context: Context) {
  private fun asset(name: String) = context.assets.open("reader/$name").bufferedReader().use { it.readText() }
  private val probe by lazy { SummitCore.readerProbe(asset("Readability-readerable.js")) }
  private val extraction by lazy { SummitCore.readerExtraction(asset("Readability.js"), asset("purify.js"), asset("extract.js")) }

  /** A page starts to load in the tab: the article just made, or anything else (which ends Reader view). */
  fun pageStarted(tab: Tab, url: String) {
    tab.readerGeneration++
    tab.readerActive = tab.readerComing && url == tab.readerShown
    tab.readerComing = false
    tab.readerAvailable = tab.readerActive
    if (!tab.readerActive) tab.readerState = null
  }

  fun pageFinished(tab: Tab, page: WebPage, url: String) {
    if (tab.readerActive || tab.extensionPage || !url.startsWith("http") || url == tab.failedLoad) return
    // Not opened by itself again for the page it was opened for (#639), until the tab shows another one.
    if (tab.readerShown != url) tab.readerShown = ""
    val generation = tab.readerGeneration
    page.evaluateJavascriptInWorld(WORLD, probe) { answer ->
      if (tab.page !== page || tab.readerGeneration != generation || answer != "true") return@evaluateJavascriptInWorld
      tab.readerAvailable = true
      // Private and Tor tabs start from the defaults (#463).
      if (tab.readerShown.isEmpty() && !tab.private && !tab.tor && browser.contentBlocker.shieldChoices(url).optBoolean("reader"))
        show(tab, page) { Log.i(TAG, "Reader view for this site: $it") }
    }
  }

  /** The button: shows the article, or the page again. */
  fun toggle(tab: Tab) {
    val page = tab.page ?: return
    if (tab.readerActive) leave(tab)
    else if (tab.readerAvailable) show(tab, page) { android.widget.Toast.makeText(context, it, android.widget.Toast.LENGTH_SHORT).show() }
  }

  /** The look sheet (ReaderLook.kt) is open. */
  var choosing by mutableStateOf(false)

  /** Changes a part of how articles look (#1366), at once in those that are open. */
  fun setLook(part: String, value: Any) {
    val script = SummitCore.setReaderLook(JSONObject(SummitCore.readerLook()).put(part, value).toString())
    SummitCore.save()
    for (tab in browser.tabs) if (tab.readerActive) tab.page?.evaluateJavascriptInWorld(WORLD, script) { }
  }

  fun leave(tab: Tab) {
    tab.page?.loadUrl(tab.readerShown)
  }

  private fun show(tab: Tab, page: WebPage, failed: (String) -> Unit) {
    val generation = tab.readerGeneration
    page.evaluateJavascriptInWorld(WORLD, extraction) { answer ->
      if (tab.page !== page) return@evaluateJavascriptInWorld
      if (tab.readerGeneration != generation) return@evaluateJavascriptInWorld failed("The article changed while entering Reader view.")
      val article = answer?.takeIf { it.length <= MAX_ANSWER }?.let {
        runCatching { JSONObject(JSONTokener(it).nextValue() as String) }.getOrNull()
      }
      val html = article?.optString("html").orEmpty()
      val url = page.url
      if (html.isEmpty() || html.length > MAX_HTML || article?.optString("url") != url)
        return@evaluateJavascriptInWorld failed("The page has no article for Reader view.")
      tab.readerShown = url
      tab.readerComing = true
      tab.readerState = runCatching { page.saveState() }.getOrNull()
      page.loadAlternateHtml(SummitCore.withReaderLook(html), url, url)
    }
  }

  private companion object {
    const val TAG = "Summit"
    const val WORLD = "summit-reader"
    const val MAX_ANSWER = 8_000_000
    const val MAX_HTML = 3_500_000
  }
}
