package works.airos.summit.browser

import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.core.SummitCore
import java.util.concurrent.Executors

/**
 * Suggestions from the chosen search engine in the address field (#825), off until the person turns them on: what is
 * typed goes to the engine. What is asked for, and when, are core/SearchSuggest's rules. Main thread.
 */
class SearchSuggestions {
  /** The rows for the text [rowsFor]. */
  var rows by mutableStateOf<List<SummitCore.Page>>(emptyList())
    private set
  var rowsFor = ""
    private set
  private val handler = Handler(Looper.getMainLooper())
  // At most two requests a second, and one given up ends within a second.
  private val worker by lazy { Executors.newCachedThreadPool { Thread(it, "search-suggestions").apply { isDaemon = true } } }
  private var due: Runnable? = null

  /** The text in the field is now [text]. [site]: the field searches one site. */
  fun typed(tab: Tab?, text: String, site: Boolean) {
    stop()
    // The tab's address stands there before anything is typed.
    if (tab == null || !tab.recorded || site || text.isBlank() || text == tab.url) return
    val step = JSONObject(AddressNative.suggestTyped(text, tab.containerId))
    show(text, step.getJSONArray("rows"))
    val request = step.getLong("request")
    if (request == 0L) return
    due = Runnable {
      due = null
      val url = JSONArray(AddressNative.suggestDue(request)).getString(0)
      if (url.isEmpty()) return@Runnable
      worker.execute {
        AddressNative.suggestAsk(request, url)
        handler.post {
          val found = JSONArray(AddressNative.suggestAnswered(request))
          if (found.length() > 0) show(text, found)
        }
      }
    }.also { handler.postDelayed(it, step.getLong("wait")) }
  }

  private fun show(text: String, found: JSONArray) {
    rowsFor = text
    rows = (0 until found.length()).map { i ->
      found.getJSONObject(i).let { SummitCore.Page(it.getString("url"), it.getString("title"), label = it.getString("label"), search = true) }
    }
  }

  /** The field was left, or Summit; a request on its way ends. */
  fun stop(forget: Boolean = false) {
    due?.let(handler::removeCallbacks)
    due = null
    AddressNative.suggestStop(forget)
    if (rows.isNotEmpty()) rows = emptyList()
  }

  /** The line under the switch, with the engine's name. */
  fun note(): String = JSONArray(AddressNative.suggestNote()).getString(0)
}
