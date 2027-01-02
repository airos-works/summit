package works.airos.summit.browser

import org.json.JSONArray

/** The shared rules for tabs (core TabOrganizer, docs/tabs-and-links.md), through libsummit's TabsJni.cpp. */
object TabRules {
  init {
    // Its library, loaded by the core's bridge.
    works.airos.summit.core.SummitCore
  }

  @JvmStatic private external fun cleanLabel(name: String, icon: String): String

  /** The tabs to archive now, {"due": [ids], "delay": seconds until the next or -1} (#741). */
  @JvmStatic external fun archiveDue(tabs: String): String
  /** The unpinned tabs of a space that close with Close Unpinned Tabs (#1356). */
  @JvmStatic external fun toClear(tabs: String, space: String): LongArray
  /** Whether [page] is another page than the pin's (#1357). */
  @JvmStatic external fun leftPin(pin: String, page: String): Boolean
  @JvmStatic external fun recordArchived(pages: String)
  /** [{"url", "title", "time"}], newest first. */
  @JvmStatic external fun archived(): String
  /** Takes one off the list; "" clears it. */
  /** "" for all. */
  @JvmStatic external fun removeArchived(id: String)
  @JvmStatic external fun archivedCount(): Int
  /** Whether a link leads from a pinned tab's site to another (#632). */
  @JvmStatic external fun leavesPinnedSite(page: String, destination: String): Boolean
  /** The tab that already shows url (#731) by the profile's setting, 0 for none. */
  @JvmStatic external fun findOpenTab(tabs: String, url: String, container: Int): Long

  /** [{"title", "url"}]: the sites visited most of late, for the start page (#741). */
  @JvmStatic external fun frequentSites(limit: Int, container: Int): String

  /** Tidy Tabs' plan (#723): [{"id", "name", "color", "tabs": [ids]}]; id 0 for a new group. */
  @JvmStatic external fun planTidy(tabs: String, usedColors: String): String
  @JvmStatic private external fun suggestedName(tabs: String): String
  /** The order that keeps every group's tabs together; groups is each tab's group, 0 for none. */
  @JvmStatic external fun arranged(tabs: LongArray, groups: LongArray): LongArray
  /** The order that goes back to saved, tabs opened since staying after their neighbours. */
  @JvmStatic external fun orderAfterUndo(now: LongArray, saved: LongArray): LongArray

  /** A name for a group of these tabs, from what they share, or "" (#723). */
  fun suggestName(tabs: String): String = JSONArray(suggestedName(tabs)).getString(0)

  /** What a typed name becomes: one line, trimmed; "" for the page's own title (#712). */
  fun cleanName(typed: String): String = JSONArray(cleanLabel(typed, "")).getString(0)

  /** What a typed or picked icon becomes: its first emoji whole, or one or two letters; "" for the site's own (#712). */
  fun cleanIcon(typed: String): String = JSONArray(cleanLabel("", typed)).getString(1)
}
