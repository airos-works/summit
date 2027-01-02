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
 * tabs and tabs of a container with a history of its own. One of another container opens in it again.
 */
class TabArchive(private val browser: Browser, private val handler: Handler) {
  /** [space]: where it was, null when that is gone or not known. */
  data class Page(val id: String, val url: String, val title: String, val time: Long, val space: String?, val container: Container?)

  /** Changes with the list, for the screens that show it. */
  var version by mutableIntStateOf(0)
    private set
  private val check = Runnable { run() }

  /** Archives what is due, and waits for the next: at the start, on coming back, and when the setting changes. */
  fun run() {
    handler.removeCallbacks(check)
    val tabs = browser.tabs.filter { it.recorded }
    val result = JSONObject(TabRules.archiveDue(JSONArray(tabs.map {
      JSONObject().put("id", it.id).put("container", it.containerId).put("record", record(it)).put("lastUsed", it.lastUsed).put("pinned", it.pinned).put("grouped", it.group != null)
        .put("space", browser.spaces.spaceOf(it)).put("audible", it.playingAudio)
        .put("shown", it === browser.selected || it.activeInWindow || it.extensionWindow != 0L || !it.autoDiscardable)
    }).toString()))
    val ids = result.getJSONArray("due")
    val due = (0 until ids.length()).mapNotNull { i -> tabs.firstOrNull { it.id == ids.getLong(i) } }
    if (due.isNotEmpty()) {
      Log.i("Summit", "archived ${due.size} tabs")
      close(due, if (due.size == 1) "1 unused tab archived" else "${due.size} unused tabs archived")
    }
    val delay = result.getLong("delay")
    // The clock of delayed messages stands still while the device sleeps: coming back checks again.
    if (delay >= 0) handler.postDelayed(check, delay * 1000)
  }

  /**
   * Close Unpinned Tabs of a space (#1356). The tab on show stays, and so does one that plays, records, sends a file or
   * still waits for its site's answer.
   */
  fun clear(space: String) {
    val tabs = browser.tabs.filter { it.recorded && it.app == null && it.extensionWindow == 0L && !it.extensionPage }
    val ids = TabRules.toClear(JSONArray(tabs.map {
      JSONObject().put("id", it.id).put("container", it.containerId).put("pinned", it.pinned).put("audible", it.playingAudio).put("space", it.space).put("record", record(it))
        .put("capturing", browser.inUse(it) || it.capture != 0 || !browser.answered(it))
        .put("shown", it === browser.selected || it.activeInWindow)
    }).toString(), space).toSet()
    val due = tabs.filter { it.id in ids }
    if (due.isEmpty()) browser.showBarMessage(Browser.BarMessage("No tabs to close in this space"))
    else close(due, null)
  }

  /** Closes tabs with one Undo and lists their pages; not those of a container with its own history, nor those that never answered. */
  private fun close(due: List<Tab>, done: String?) {
    val pages = due.filter { record(it) == "allowed" && address(it).isNotEmpty() && address(it) != "about:blank" }
    TabRules.recordArchived(JSONArray(pages.map {
      JSONObject().put("url", address(it)).put("title", if (it.awaitingResponse) "" else it.displayTitle).put("space", it.space).put("container", it.containerId).put("record", record(it))
    }).toString())
    val urls = pages.map { address(it) to it.container }
    browser.closeTabs(due, undoable = true, done = done, undone = {
      val back = urls.toMutableList()
      for (page in pages()) if (back.remove(page.url to page.container)) TabRules.removeArchived(page.id)
      version++
    })
    version++
  }

  /** Asked again when it is written: the container's choice can change while the tab is open. */
  private fun record(tab: Tab) = browser.tabRecord(tab).let { if (it == "allowed" && tab.container in browser.ownHistories) "own" else it }

  /** The last one that answered: a tab can wait for its next page. */
  private fun address(tab: Tab) = if (tab.awaitingResponse) tab.lastCommittedUrl.ifEmpty { tab.url } else tab.url

  fun pause() = handler.removeCallbacks(check)

  /** Newest first, without those of a locked space; [onLocked] is told when there are some. */
  fun pages(onLocked: () -> Unit = {}): List<Page> {
    val archive = JSONObject(TabRules.archived())
    if (archive.getBoolean("locked")) onLocked()
    val list = archive.getJSONArray("tabs")
    return List(list.length()) { list.getJSONObject(it) }.map {
      Page(it.getString("id"), it.getString("url"), it.optString("title"), it.optLong("time"), it.getString("space").takeIf { _ -> it.getBoolean("known") },
        Container.find(it.getInt("container")))
    }
  }

  fun count() = TabRules.archivedCount()

  /** Opens one again, in its container, and in its space when that is still there, and takes it off the list. */
  fun open(page: Page) {
    val tab = browser.newTab(page.url, select = false, container = page.container)
    if (page.space != null) tab.space = page.space
    tab.title = page.title
    browser.select(tab)
    remove(page)
  }

  /** null for all. */
  fun remove(page: Page?) {
    TabRules.removeArchived(page?.id ?: "")
    version++
    works.airos.summit.core.SummitCore.save()
  }
}
