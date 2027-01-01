package works.airos.summit.browser

import android.os.Handler
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import org.json.JSONObject

/**
 * Tabs not used for a chosen time are closed and kept in a list, the archived tabs (#741), by the rules every Summit
 * shares (core/TabHygiene). Pinned tabs, tabs in groups, playing ones and the ones on screen stay, and so do private
 * tabs and tabs with a store of their own (containers), which would come back in another.
 */
class TabArchive(private val browser: Browser, private val handler: Handler) {
  class Page(val url: String, val title: String, val time: Long)

  /** Changes with the list, for the screens that show it. */
  var version by mutableIntStateOf(0)
    private set
  private val check = Runnable { run() }

  /** Archives what is due, and waits for the next: at the start, on coming back, and when the setting changes. */
  fun run() {
    handler.removeCallbacks(check)
    // One that still waits for its site stays too: Undo could not bring it back.
    val tabs = browser.tabs.filter { !it.private && !it.isolated && browser.answered(it) }
    val result = JSONObject(TabRules.archiveDue(JSONArray(tabs.map {
      JSONObject().put("id", it.id).put("lastUsed", it.lastUsed).put("pinned", it.pinned).put("grouped", it.group != null)
        .put("audible", it.playingAudio)
        .put("shown", it === browser.selected || it.activeInWindow || it.extensionWindow != 0L || !it.autoDiscardable)
    }).toString()))
    val ids = result.getJSONArray("due")
    val due = (0 until ids.length()).mapNotNull { i -> tabs.firstOrNull { it.id == ids.getLong(i) } }
    if (due.isNotEmpty()) {
      TabRules.recordArchived(JSONArray(due.filter { it.url.isNotEmpty() && it.url != "about:blank" }.map {
        JSONObject().put("url", it.url).put("title", it.displayTitle)
      }).toString())
      Log.i("Summit", "archived ${due.size} tabs")
      browser.closeTabs(due, undoable = true, done = if (due.size == 1) "1 unused tab archived" else "${due.size} unused tabs archived",
        undone = {
          val back = due.map { it.url }.toMutableList()
          for (page in pages()) if (back.remove(page.url)) TabRules.removeArchived(page.url, page.time)
          version++
        })
      version++
    }
    val delay = result.getLong("delay")
    // The clock of delayed messages stands still while the device sleeps: coming back checks again.
    if (delay >= 0) handler.postDelayed(check, delay * 1000)
  }

  fun pause() = handler.removeCallbacks(check)

  /** Newest first. */
  fun pages(): List<Page> {
    val list = JSONArray(TabRules.archived())
    return (0 until list.length()).map { list.getJSONObject(it) }
      .map { Page(it.getString("url"), it.optString("title"), it.optLong("time")) }
  }

  /** Opens one again and takes it off the list. */
  fun open(page: Page, select: Boolean = true) {
    browser.newTab(page.url, select = select)
    remove(page)
  }

  fun remove(page: Page?) {
    TabRules.removeArchived(page?.url ?: "", page?.time ?: 0)
    version++
    works.airos.summit.core.SummitCore.save()
  }
}
