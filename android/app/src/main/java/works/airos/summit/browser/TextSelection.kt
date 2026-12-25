package works.airos.summit.browser

import android.content.res.AssetManager
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import org.json.JSONTokener
import org.wpewebkit.wpeview.WebPage
import works.airos.summit.core.SummitCore

/**
 * Text selected by touch on a page. WPE has no selection interface of its own on Android, so a long press on text
 * selected nothing and page text could not be copied. A long press on text with no link, image or media under it now
 * selects the word there, as in Chrome; ui/TextSelection.kt shows handles that move the selection's ends and a bar
 * that copies, shares, searches for or selects all of it. The page side is assets/selection/selection.js, in Summit's
 * own world of the page; positions are in the page view's logical pixels.
 */
class TextSelection internal constructor(
  val tab: Tab,
  private val page: WebPage,
  private val assets: AssetManager,
  private val ended: (TextSelection) -> Unit,
) {
  /** Where the selection is: its text, the bottom corners of its start and end, and its bounds. */
  class Geometry(json: JSONObject) {
    val text: String = json.optString("text")
    /** What the page says of its language there, or "". */
    val language: String = json.optString("language")
    val startX = json.optDouble("startX").toFloat()
    val startY = json.optDouble("startY").toFloat()
    val startHeight = json.optDouble("startHeight").toFloat()
    val endX = json.optDouble("endX").toFloat()
    val endY = json.optDouble("endY").toFloat()
    val endHeight = json.optDouble("endHeight").toFloat()
    val left = json.optDouble("left").toFloat()
    val top = json.optDouble("top").toFloat()
    val right = json.optDouble("right").toFloat()
    val bottom = json.optDouble("bottom").toFloat()
    /** The end a handle being dragged became (they swap when they cross): "start", "end" or "". */
    val dragged: String = json.optString("dragged")
  }

  var geometry by mutableStateOf<Geometry?>(null)
    private set
  /** The page is scrolling: the handles and the bar wait until it stops, where the selection will be. */
  var moving by mutableStateOf(false)
    internal set
  var active = true
    private set

  private fun evaluate(script: String, result: (JSONObject?) -> Unit) {
    if (!active || page.isDestroyed) return
    page.evaluateJavascriptInWorld(WORLD, script) { json ->
      if (!active) return@evaluateJavascriptInWorld
      result(runCatching { JSONObject(json) }.getOrNull())
    }
  }

  private fun show(json: JSONObject?) {
    val next = json?.let { Geometry(it) }
    if (next == null || next.text.isEmpty()) end(clearPage = false) else geometry = next
  }

  internal fun start(x: Float, y: Float) {
    val script = assets.open("selection/selection.js").bufferedReader().use { it.readText() }
    evaluate("$script\n;summitSelection.wordAt($x, $y)", ::show)
  }

  // One move at a time: a drag asks for the latest point once the previous one is answered.
  private var moveInFlight = false
  private var pendingMove: Triple<String, Float, Float>? = null

  /** Moves the selection's start or end to the text nearest (x, y); `done` gets the end the handle now is. */
  fun moveEnd(which: String, x: Float, y: Float, done: (String) -> Unit = {}) {
    if (moveInFlight) {
      pendingMove = Triple(which, x, y)
      return
    }
    moveInFlight = true
    evaluate("summitSelection.moveEnd(${JSONObject.quote(which)}, $x, $y)") { json ->
      moveInFlight = false
      json?.let { geometry = Geometry(it) }
      geometry?.dragged?.takeIf { it.isNotEmpty() }?.let(done)
      pendingMove?.let { (w, px, py) ->
        pendingMove = null
        moveEnd(w, px, py, done)
      }
    }
  }

  fun selectAll() = evaluate("summitSelection.selectAll()", ::show)

  /** Looks where the selection is now (after scrolling, or a touch that may have ended it). */
  fun refresh() = evaluate("summitSelection.state()") { json ->
    moving = false
    show(json)
  }

  /**
   * Copy Link with Highlight (#644): a link to the page that scrolls to the selection and highlights it, from
   * resources/text-fragment/selection-link.js in a world of its own, on the page's address without tracking
   * parameters. `done` gets the link, or why there is none.
   */
  fun highlightLink(cleanAddress: String, done: (link: String?, message: String) -> Unit) {
    if (!active || page.isDestroyed) return
    val url = page.url
    val script = assets.open("text-fragment/selection-link.js").bufferedReader().use { it.readText() }
    page.evaluateJavascriptInWorld("summit-text-fragment", script) { json ->
      if (page.isDestroyed || page.url != url) return@evaluateJavascriptInWorld
      val answer = runCatching { JSONObject(JSONTokener(json).nextValue() as String) }.getOrNull()
      val link = answer?.optString("directive")?.ifEmpty { null }?.let { SummitCore.linkWithTextDirective(cleanAddress, it) }
      if (link != null) return@evaluateJavascriptInWorld done(link, "")
      done(null, answer?.optString("error").orEmpty().ifEmpty { "Summit could not make a link to this selection." })
    }
  }

  /** Ends the selection; the page's too unless it already ended there. */
  fun end(clearPage: Boolean = true) {
    if (!active) return
    if (clearPage && !page.isDestroyed) page.evaluateJavascriptInWorld(WORLD, "globalThis.summitSelection?.clear()", null)
    active = false
    geometry = null
    ended(this)
  }

  companion object {
    /** Summit's own world of each page, which ContentBlocker.attachEmbeds keeps (selection.js). */
    const val WORLD = "summit-embeds"
  }
}
