package works.airos.summit.browser

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.core.SummitCore

/** Search engines of the person's own (#721): kept in the shared profile, synced. */
class OwnEngines(private val browser: Browser) {
  /** Counts changes, for the lists that show engines. */
  var version by mutableStateOf(0)
    private set
  /** The engine in the dialog (EngineDialog): {"id", "name", "keyword", "address", "suggestions"}, id empty for a new one. */
  var editing by mutableStateOf<JSONObject?>(null)

  fun list(): List<JSONObject> = JSONArray(AddressNative.engines()).let { all -> (0 until all.length()).map { all.getJSONObject(it) } }

  /** What is wrong with it, "" when it was saved. */
  fun save(engine: JSONObject): String {
    val problem = JSONArray(AddressNative.saveEngine(engine.toString())).getString(0)
    if (problem.isEmpty()) changed()
    return problem
  }

  fun remove(id: String) {
    AddressNative.removeEngine(id)
    changed()
  }

  private fun changed() {
    SummitCore.save()
    version++
  }

  /**
   * Add Search Engine on a page: the one the site describes (OpenSearch), read by the page itself with its own session,
   * or an empty form. Nothing is added before the person saves it.
   */
  fun offer(tab: Tab) {
    val page = tab.page
    if (page == null || tab.private || tab.tor) {
      editing = JSONObject()
      return
    }
    val url = tab.url
    val prepared = page.addWorldScript(WORLD, HANDLER, "void 0") { body, reply ->
      reply.reply(null)
      if (tab.page === page && tab.url == url) editing = JSONObject(AddressNative.openSearchEngine(body))
    }
    if (prepared) offering += page
    if (page !in offering) {
      editing = JSONObject()
      return
    }
    val script = JSONArray(AddressNative.openSearchScript()).getString(0)
    page.evaluateJavascriptInWorld(WORLD, script) { value ->
      browser.later {
        if (tab.page !== page || tab.url != url) return@later
        val answer = if (value?.startsWith('"') == true) JSONArray("[$value]").getString(0) else value.orEmpty()
        val links = JSONArray(AddressNative.openSearchLinks(answer, url))
        if (links.length() == 0) editing = JSONObject()
        else page.evaluateJavascriptInWorld(WORLD, FETCH.replace("ADDRESS", JSONObject.quote(links.getString(0))), null)
      }
    }
  }

  private val offering = java.util.Collections.newSetFromMap(java.util.WeakHashMap<org.wpewebkit.wpeview.WebPage, Boolean>())

  private companion object {
    const val WORLD = "summit-open-search"
    const val HANDLER = "summitOpenSearch"
    // An unreadable or large document is an empty one: the form is then empty. 64 KiB is core's limit.
    const val FETCH = """void fetch(ADDRESS).then((answer) => answer.ok ? answer.text() : '').catch(() => '')
      .then((text) => webkit.messageHandlers.summitOpenSearch.postMessage(text.length > 65536 ? '' : text))"""
  }
}
