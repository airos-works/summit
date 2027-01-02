package works.airos.summit.browser

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.core.SummitCore

/** A view of the shared profile. Only tabs that have been opened have a Tab. */
class Spaces(private val browser: Browser) {
  /** hours: after how long its unused tabs are archived (#1361); -1 as in Settings. */
  data class Space(val id: String, val name: String, val icon: String, val color: String, val hours: Int = -1,
    /** Whether it has a lock (#1377), and is locked now. */
    val lock: Boolean = false, val shut: Boolean = false)
  data class Pin(val id: String, val space: String, val parent: String, val folder: Boolean,
    val title: String, val name: String, val url: String, val container: String,
    /** Of a locked space: shown nowhere. */
    val hidden: Boolean = false)
  var list by mutableStateOf(listOf(Space("", "Home", "", "")))
    private set
  var pins by mutableStateOf<Map<String, Pin>>(emptyMap())
    private set
  var active by mutableStateOf("")
    private set
  /** The locked spaces, deleted ones too, whose tabs keep their place. */
  var shut by mutableStateOf<Set<String>>(emptySet())
    private set
  var gone by mutableStateOf<List<String>>(emptyList())
    private set
  val current get() = list.firstOrNull { it.id == active } ?: list.first()
  private var imported = emptySet<Long>()
  var canUndo by mutableStateOf(false)
    private set

  private fun resolve(id: String) = if (id in gone) id else list.firstOrNull { it.id == id.ifEmpty { "home" } }?.id ?: list.first().id

  internal fun spaceOf(tab: Tab) = resolve(tab.space)

  /** "Archive tabs not used for" of one space; goes with the space to other devices. */
  fun setHours(id: String, hours: Int) {
    change("spaceHours", id, hours.toString())
    browser.archive.run()
  }

  /** One that is in the list. */
  private fun place(id: String) = resolve(id).takeUnless { it in gone } ?: list.first().id

  /** Where a tab that nobody put anywhere goes: not into a locked space, out of sight, while there is another. */
  fun forNewTab() = if (active in shut) list.firstOrNull { !it.shut }?.id ?: active else active

  fun refresh(shown: String = active) {
    val data = JSONObject(SummitCore.sidebar())
    val spaces = data.getJSONArray("spaces")
    list = List(spaces.length()) {
      val s = spaces.getJSONObject(it)
      Space(s.getString("id"), s.getString("name"), s.getString("icon"), s.getString("color"), s.getInt("hours"), s.getBoolean("lock"), s.getBoolean("shut"))
    }
    gone = data.getJSONArray("gone").let { ids -> List(ids.length()) { ids.getString(it) } }
    shut = list.filter { it.shut }.map { it.id }.toSet() + gone
    active = place(shown)
    val rows = data.getJSONArray("pins")
    pins = List(rows.length()) {
      val p = rows.getJSONObject(it)
      Pin(p.getString("id"), p.getString("space"), p.getString("parent"), p.getBoolean("folder"),
        p.getString("title"), p.getString("name"), p.getString("url"), p.getString("container"), p.getBoolean("hidden"))
    }.associateBy { it.id }
    // Deleting a pin on another device must never discard a live page.
    for (tab in browser.tabs.toList()) {
      if (!tab.recorded || tab.app != null) continue
      tab.space = resolve(tab.space)
      if (tab.pinId.isEmpty()) continue
      val pin = pins[tab.pinId]
      if (pin == null || pin.folder || pin.container != tab.container?.title.orEmpty())
        browser.attachPin(tab, false, "")
      else {
        tab.pinTarget = pin.url
        tab.pinTitle = pin.name
        if (pin.space != "*") tab.space = pin.space
      }
    }
    browser.selected?.let(::follow)
  }

  fun visible(tab: Tab) = tab.private || tab.app != null || when (val id = pins[tab.pinId]?.space) {
    "*" -> true
    null -> tab.space == active
    else -> id == active
  }

  fun follow(tab: Tab) {
    if (!tab.recorded || tab.app != null) return
    val id = pins[tab.pinId]?.space ?: tab.space
    if (id != "*") active = place(id)
  }

  fun switchTo(id: String) {
    active = place(id)
    val next = browser.windowTabs.filter { !it.private && pins[it.pinId]?.space != "*" }.maxByOrNull { it.selectionOrder }
    if (next != null) browser.select(next) else if (!current.shut) browser.newTab(browser.homeUrl())
    browser.saveSession()
  }

  private fun edit(action: String, id: String = "", name: String = "", space: String = active,
    parent: String = "", tab: Tab? = null): String {
    val data = JSONObject().put("action", action).put("id", id).put("name", name).put("space", space).put("parent", parent)
    if (tab != null) data.put("url", tab.url).put("title", tab.title).put("container", tab.container?.id ?: 0)
    return SummitCore.editSidebar(data.toString().toByteArray())
  }

  fun change(action: String, id: String = "", name: String = "", space: String = active, parent: String = "") {
    val result = edit(action, id, name, space, parent)
    if (result.isEmpty()) {
      browser.showBarMessage(Browser.BarMessage("Could not make that change"))
      return
    }
    refresh()
    if (action == "newSpace") switchTo(result) else browser.saveSession()
  }

  fun pin(tab: Tab, favorite: Boolean) {
    if (!tab.recorded || tab.app != null || tab !in browser.tabs || tab.pinned) return
    if (tab.awaitingResponse || browser.offTheRecord.asking(tab)) {
      browser.showBarMessage(Browser.BarMessage("Wait for the page to load before pinning it"))
      return
    }
    val id = edit("pin", name = tab.name, space = if (favorite) "*" else tab.space, tab = tab)
    if (id.isEmpty()) {
      browser.showBarMessage(Browser.BarMessage("Could not pin this page"))
      return
    }
    refresh()
    browser.attachPin(tab, true, id)
    browser.saveSession()
  }

  fun open(id: String): Boolean {
    val pin = pins[id]?.takeUnless { it.folder } ?: return false
    val container = Container.entries.find { it.title == pin.container }
    if (container == null && pin.container.isNotEmpty()) {
      browser.showBarMessage(Browser.BarMessage("This pin needs the " + pin.container + " container"))
      return false
    }
    val tab = browser.tabs.find { it.pinId == id } ?: browser.newTab(pin.url, select = false, container = container).also {
      browser.attachPin(it, true, id)
    }
    browser.select(tab)
    return true
  }

  /** The open tabs of [space] that are no pins and whose address may be written down, for links. */
  private fun openTabs(space: String) = links(browser.tabs.filter {
    it.recorded && it.app == null && it.pinId.isEmpty() && resolve(it.space) == space && browser.tabRecord(it) == "allowed"
  })

  private fun links(tabs: List<Tab>) = JSONArray(tabs.map {
    JSONObject().put("url", if (it.awaitingResponse) it.lastCommittedUrl.ifEmpty { it.url } else it.url)
      .put("title", if (it.awaitingResponse) "" else it.title).put("name", it.name)
  })

  /** Copy Links (#1363), as a nested Markdown list: a space's pins and then its open tabs; a folder's pins; a group's tabs. */
  fun copySpace(id: String) = browser.bookmarkFiles.copyLinks(JSONObject().put("pins", true).put("space", id).put("tabs", openTabs(id)))
  fun copyFolder(pin: Pin) = browser.bookmarkFiles.copyLinks(JSONObject().put("pins", true).put("space", pin.space).put("folder", pin.id))
  fun copyGroup(group: TabGroup) =
    browser.bookmarkFiles.copyLinks(JSONObject().put("name", group.title).put("tabs", links(browser.groups.tabs(group).filter { it.private || browser.tabRecord(it) == "allowed" })))

  /** For Export Spaces. */
  fun openTabs() = JSONObject().apply { for (space in list) put(space.id, openTabs(space.id)) }

  /** Open All: the pins in a folder and its folders, and whether to ask first. */
  fun pinsIn(folder: String): Pair<List<String>, Boolean> {
    val found = JSONObject(BookmarkFilesNative.pinsIn(folder))
    val ids = found.getJSONArray("pins")
    return List(ids.length()) { ids.getString(it) } to found.getBoolean("ask")
  }

  /** Shows the first one; the others load when they are opened. */
  fun openAll(ids: List<String>): Boolean {
    for (id in ids) {
      val pin = pins[id] ?: continue
      val container = Container.entries.find { it.title == pin.container }
      if (container == null && pin.container.isNotEmpty() || browser.tabs.any { it.pinId == id }) continue
      val tab = browser.newTab(pin.url, select = false, container = container)
      tab.title = pin.title
      browser.attachPin(tab, true, id)
    }
    val shown = ids.firstOrNull { id -> browser.tabs.any { it.pinId == id } }
    return shown != null && open(shown)
  }

  /** Back to Pinned Page. */
  fun backToPin(tab: Tab) {
    if (tab !in browser.tabs || !tab.pinned || tab.pinTarget.isEmpty() || tab.url == tab.pinTarget) return
    // An unloaded one loads when it is opened: until then it has the pin's title.
    if (!tab.live) tab.title = pins[tab.pinId]?.title.orEmpty()
    browser.navigateResolved(tab, tab.pinTarget)
  }

  /** Return All Pinned Tabs to Their Pages (#1357), those on view here; not one that plays or records. Unloaded ones load when opened. */
  fun returnPins() {
    val away = browser.windowTabs.filter { !it.private && it.leftPin }
    val (busy, free) = away.partition { it.playingAudio || it.capture != 0 || browser.inUse(it) }
    free.forEach(::backToPin)
    browser.saveSession()
    fun tabs(count: Int) = if (count == 1) "1 pinned tab" else "$count pinned tabs"
    browser.showBarMessage(Browser.BarMessage(when {
      away.isEmpty() -> "All pinned tabs are on their pages"
      busy.isEmpty() -> tabs(free.size) + " returned"
      else -> tabs(free.size) + " returned, " + busy.size + " in use"
    }))
  }

  fun restorePin(tab: Tab, kept: JSONObject) {
    val target = kept.optString("pinTarget").ifEmpty { tab.url }
    val candidates = pins.values.filter { !it.folder && it.url == target && it.container == tab.container?.title.orEmpty() }
    val match = candidates.singleOrNull() ?: candidates.firstOrNull { it.title == kept.optString("pinTitle") }
    if (match != null && browser.tabs.none { it.pinId == match.id }) browser.attachPin(tab, true, match.id)
  }

  fun imported(result: JSONObject) {
    refresh()
    val opened = result.getJSONArray("tabs")
    imported = List(opened.length()) {
      val t = opened.getJSONObject(it)
      browser.newTab(t.getString("url"), select = false).also { tab ->
        tab.space = resolve(t.getString("space"))
        tab.title = t.getString("title")
      }.id
    }.toSet()
    canUndo = true
    browser.saveSession()
  }

  fun undoImport() {
    SummitCore.undoSidebar()
    val unused = browser.tabs.filter { it.id in imported && it.selectionOrder == 0L && !it.pinned && !it.live && it.group == null }
    if (unused.isNotEmpty()) browser.closeTabs(unused)
    imported = emptySet()
    canUndo = false
    refresh()
    browser.saveSession()
  }
}
