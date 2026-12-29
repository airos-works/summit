package works.airos.summit.browser

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshots.Snapshot
import org.json.JSONArray
import org.json.JSONObject

/** A group of tabs next to each other (#741). It lives as long as it has tabs; the session keeps it with them. */
class TabGroup(val id: Long, title: String, color: String, collapsed: Boolean = false) {
  var title by mutableStateOf(title)
    internal set
  /** One of [TabGroups.COLORS], as chrome.tabGroups names them. */
  var color by mutableStateOf(color)
    internal set
  /** Closed up in a desktop window's tab strip: kept, not shown here. */
  var collapsed by mutableStateOf(collapsed)
    internal set
}

/**
 * The group of a tab that was put between two others: the one both are in; else its own while it is still beside it
 * ([alone]: it is the whole group, which goes with it); else none.
 */
internal fun <G : Any> groupBetween(own: G?, before: G?, after: G?, alone: Boolean = false): G? = when {
  before != null && before == after -> before
  own != null && (alone || own == before || own == after) -> own
  else -> null
}

/** Tab groups (#741) and Tidy Tabs (#723): what the interface does with them, by the shared rules (TabRules). */
class TabGroups(private val browser: Browser) {
  companion object {
    val COLORS = listOf("blue", "red", "yellow", "green", "pink", "purple", "cyan", "orange", "grey")
  }

  private var nextId = 1L

  /** The group being named ([group]), or a new one for [tabs] (TabGroupDialogs). */
  class Edit(val group: TabGroup?, val tabs: List<Tab>)
  var editing by mutableStateOf<Edit?>(null)
  /** The tab whose group is being chosen (TabGroupDialogs). */
  var choosing by mutableStateOf<Tab?>(null)

  /** Normal and private tabs have groups of their own. */
  private fun kind(private: Boolean) = browser.windowTabs.filter { it.private == private }

  fun all(private: Boolean): List<TabGroup> = kind(private).mapNotNull { it.group }.distinct()
  fun tabs(group: TabGroup): List<Tab> = browser.tabs.filter { it.group === group }

  internal fun make(title: String, color: String, collapsed: Boolean = false) =
    TabGroup(nextId++, TabRules.cleanName(title), color.takeIf { it in COLORS } ?: COLORS.last(), collapsed)

  fun freeColor(private: Boolean): String {
    val used = all(private).map { it.color }
    return COLORS.firstOrNull { it !in used } ?: COLORS[used.size % COLORS.size]
  }

  fun create(tabs: List<Tab>, title: String, color: String) {
    val group = make(title, color)
    change(tabs) { it.group = group }
  }

  fun add(tab: Tab, group: TabGroup) = change(listOf(tab)) {
    // After the group's others, wherever it was.
    val last = tabs(group).lastOrNull()
    it.group = null
    if (last != null) placeAfter(it, last)
    it.group = group
  }

  fun remove(tab: Tab) = change(listOf(tab)) {
    val group = it.group
    it.group = null
    group?.let { left -> tabs(left).lastOrNull() }?.let { last -> placeAfter(it, last) }
  }

  fun ungroup(group: TabGroup) = change(tabs(group)) { it.group = null }

  fun close(group: TabGroup) = browser.closeTabs(tabs(group), undoable = true)

  fun edit(group: TabGroup, title: String, color: String) {
    group.title = TabRules.cleanName(title)
    if (color in COLORS) group.color = color
    changed(tabs(group))
  }

  /**
   * Unload Tabs (#735): its pages go, and load again when they are shown. One with typed text, sound or a camera stays
   * awake, and the message says how many and why (#919).
   */
  fun unload(group: TabGroup) {
    val asked = tabs(group).filter { it.live && it !== browser.visibleTab }
    val pages = asked.map { it.page }
    val answers = arrayOfNulls<Set<String>>(asked.size)
    fun finish() {
      var unloaded = 0
      val kept = JSONArray()
      asked.forEachIndexed { i, tab ->
        // Shown, closed or unloaded by the time of the answer.
        if (tab.page == null || tab.page !== pages[i] || tab === browser.visibleTab) return@forEachIndexed
        val losses = answers[i].orEmpty()
        if (losses.isEmpty() && browser.discard(tab)) unloaded++ else kept.put(JSONArray(losses.ifEmpty { setOf("sound") }))
      }
      if (unloaded > 0) browser.pagesUnloaded()
      browser.showBarMessage(Browser.BarMessage(EnergyNative.unloadedText(unloaded, kept.toString())))
    }
    if (asked.isEmpty()) return finish()
    asked.forEachIndexed { i, tab ->
      browser.memorySaver.askLosses(tab) {
        answers[i] = it
        if (answers.none { answer -> answer == null }) finish()
      }
    }
  }

  /** A name for a group of these tabs, from what they share (#723); "" when they share nothing. */
  fun suggestName(tabs: List<Tab>): String = TabRules.suggestName(tidyJson(tabs))

  /** Tidy Tabs (#723): loose tabs of one site go together. One Undo in the message bar takes it back. */
  fun tidy(private: Boolean) {
    if (private && browser.privateLocked) return
    val tabs = kind(private)
    val plan = JSONArray(TabRules.planTidy(tidyJson(tabs), JSONArray(all(private).map { it.color }).toString()))
    if (plan.length() == 0) {
      browser.showBarMessage(Browser.BarMessage("No tabs to tidy"))
      return
    }
    val before = tabs.map { it to it.group }
    val groups = all(private).associateBy { it.id }
    val byId = tabs.associateBy { it.id }
    val moved = mutableListOf<Tab>()
    for (i in 0 until plan.length()) {
      val entry = plan.getJSONObject(i)
      val group = groups[entry.optLong("id")] ?: make(entry.optString("name"), entry.optString("color"))
      val ids = entry.getJSONArray("tabs")
      for (j in 0 until ids.length()) byId[ids.getLong(j)]?.let {
        it.group = group
        moved += it
      }
    }
    arrange()
    changed(moved)
    val text = if (moved.size == 1) "1 tab tidied" else "${moved.size} tabs tidied into " +
      moved.mapNotNull { it.group }.distinct().size.let { if (it == 1) "1 group" else "$it groups" }
    browser.showBarMessage(Browser.BarMessage(text, "Undo") {
      for ((tab, group) in before) tab.group = group
      reorder(TabRules.orderAfterUndo(browser.tabs.map { it.id }.toLongArray(), before.map { it.first.id }.toLongArray()))
      arrange()
      changed(before.map { it.first })
    })
  }

  private fun tidyJson(tabs: List<Tab>): String = JSONArray().apply {
    for (tab in tabs) put(JSONObject().put("id", tab.id).put("url", tab.url).put("title", tab.title)
      .put("group", tab.group?.id ?: 0).put("fixed", tab.pinned || tab.playingAudio || tab.visit != null))
  }.toString()

  /** A tab was moved among the others: it joins the group it is in the middle of, and leaves one it is away from. */
  internal fun settle(tab: Tab) {
    if (tab.pinned) {
      tab.group = null
      return
    }
    val list = kind(tab.private)
    val index = list.indexOf(tab)
    val own = tab.group
    tab.group = groupBetween(own, list.getOrNull(index - 1)?.group, list.getOrNull(index + 1)?.group,
      own != null && list.none { it !== tab && it.group === own })
  }

  /** Moves a tab, or the whole group when it is in one, to where [other] (or its group) is: the tab switcher's cards. */
  fun moveEntry(tab: Tab, other: Tab) {
    val group = tab.group
    if (group == null && other.group == null) return browser.moveTab(tab, browser.tabs.indexOf(other))
    val moving = if (group == null) listOf(tab) else tabs(group)
    val place = other.group?.let { tabs(it) } ?: listOf(other)
    val forward = browser.tabs.indexOf(other) > browser.tabs.indexOf(tab)
    val rest = browser.tabs.filter { it !in moving }
    val at = if (forward) rest.indexOf(place.last()) + 1 else rest.indexOf(place.first())
    val pinned = rest.count { it.pinned }
    reorder((rest.toMutableList().apply { addAll(at.coerceAtLeast(pinned), moving) }).map { it.id }.toLongArray())
    changed(moving)
  }

  private fun placeAfter(tab: Tab, other: Tab) {
    browser.tabs.remove(tab)
    browser.tabs.add(browser.tabs.indexOf(other) + 1, tab)
  }

  /** The tabs of each group next to each other, where the first of them is. */
  internal fun arrange() = reorder(TabRules.arranged(browser.tabs.map { it.id }.toLongArray(),
    browser.tabs.map { it.group?.id ?: 0L }.toLongArray()))

  private fun reorder(ids: LongArray) {
    val byId = browser.tabs.associateBy { it.id }
    val order = ids.toList().mapNotNull { byId[it] }
    if (order.size != byId.size || order == browser.tabs.toList()) return
    Snapshot.withMutableSnapshot {
      browser.tabs.clear()
      browser.tabs.addAll(order)
    }
  }

  private fun change(tabs: List<Tab>, each: (Tab) -> Unit) {
    val changing = tabs.filter { it in browser.tabs && !it.pinned && !(it.private && browser.privateLocked) }
    Snapshot.withMutableSnapshot { changing.forEach(each) }
    arrange()
    changed(changing)
  }

  private fun changed(tabs: List<Tab>) {
    tabs.firstOrNull { !it.private }?.let { browser.sessionChanged(it) }
    browser.extensions.syncTabs()
  }
}
