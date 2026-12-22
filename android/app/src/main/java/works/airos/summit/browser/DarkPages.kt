package works.airos.summit.browser

import android.content.Context
import android.content.ComponentCallbacks
import android.content.res.Configuration
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import org.wpewebkit.wpeview.WebPage
import works.airos.summit.core.SummitCore

/**
 * Dark Pages (#739, docs/page-tweaks.md), off until chosen: with Android's dark theme, sites without a dark version are
 * shown dark, by the shared rules and style (core/DarkPages). What was learned of a site is remembered, so that its
 * next page is dark from the first paint; for private tabs only until they close. Never in Tor tabs.
 */
class DarkPages(private val browser: Browser, private val context: Context) {
  var enabled by mutableStateOf(readEnabled())
    private set
  /** Counts changes of sites, for the menu. */
  var version by mutableStateOf(0)
    private set
  private val scripts by lazy { JSONArray(PagesNative.darkScripts()) }
  private val script by lazy { PageScript(scripts) }
  private val given = java.util.WeakHashMap<WebPage, Boolean>()

  init {
    context.registerComponentCallbacks(object : ComponentCallbacks {
      override fun onConfigurationChanged(configuration: Configuration) = changed()
      @Deprecated("Android's") override fun onLowMemory() = Unit
    })
  }

  private fun readEnabled() = SummitCore.flag("darkPages")
  private fun active(tab: Tab) = enabled && !tab.tor && !tab.extensionPage && context.resources.configuration.isNightModeActive
  private fun patterns(privateTab: Boolean) = JSONArray(PagesNative.darkPatterns(privateTab)).let { list -> (0 until list.length()).map { list.getString(it) } }

  /** The setting (here or by sync) or Android's theme changed. */
  internal fun changed() {
    enabled = readEnabled()
    for (tab in browser.tabs) tab.page?.let { apply(tab, it) }
  }

  /** The page was made, or [changed]. */
  internal fun apply(tab: Tab, page: WebPage) {
    val wanted = active(tab)
    if (wanted == (given[page] == true)) return
    given[page] = wanted
    if (wanted) {
      page.setUserStyle(STYLE, scripts.getString(4), patterns(tab.private))
      page.addStartScript(script.world, script.handler, script.start) { body, reply ->
        reply.reply(null)
        // Of a page that is on its way out, too: what it says is of the site it names.
        if (tab.page === page && active(tab)) learned(tab.private, PagesNative.darkMessage(body, tab.private))
      }
      if (tab.url.startsWith("http")) page.evaluateJavascriptInWorld(script.world, script.start, null)
    } else {
      page.setUserStyle(STYLE, "", emptyList())
      page.removeWorldScript(script.handler)
      page.evaluateJavascriptInWorld(script.world, script.stop, null)
    }
  }

  private fun learned(privateTab: Boolean, sitesChanged: Boolean) {
    if (sitesChanged) restyle(privateTab)
    if (!privateTab && PagesNative.darkUnsaved()) SummitCore.save()
  }

  private fun restyle(privateTab: Boolean?) {
    version++
    val css = scripts.getString(4)
    for (tab in browser.tabs) {
      val page = tab.page ?: continue
      if (given[page] == true && (privateTab == null || tab.private == privateTab)) page.setUserStyle(STYLE, css, patterns(tab.private))
    }
  }

  /** Whether the menu offers the site's switch: not from a private tab, since the answer is kept. */
  fun offered(tab: Tab) = active(tab) && !tab.private && tab.live && tab.url.startsWith("http")
  fun darkens(tab: Tab) = PagesNative.darkens(tab.url, tab.private)

  fun setSite(tab: Tab, dark: Boolean) {
    if (!PagesNative.setDarkSite(tab.url, tab.private, dark)) return
    SummitCore.save()
    restyle(null)
  }

  internal fun privateEnded() = PagesNative.forgetPrivateDark()

  private companion object {
    const val STYLE = "dark-pages"
  }
}
