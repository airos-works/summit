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
  @JvmStatic external fun recordArchived(pages: String)
  /** [{"url", "title", "time"}], newest first. */
  @JvmStatic external fun archived(): String
  /** Takes one off the list; "" clears it. */
  @JvmStatic external fun removeArchived(url: String, time: Long)
  /** The tab that already shows url (#731) by the profile's setting, 0 for none. */
  @JvmStatic external fun findOpenTab(tabs: String, url: String, container: Int): Long

  /** [{"title", "url"}]: the sites visited most of late, for the start page (#741). */
  @JvmStatic external fun frequentSites(limit: Int): String

  /** What a typed name becomes: one line, trimmed; "" for the page's own title (#712). */
  fun cleanName(typed: String): String = JSONArray(cleanLabel(typed, "")).getString(0)

  /** What a typed or picked icon becomes: its first emoji whole, or one or two letters; "" for the site's own (#712). */
  fun cleanIcon(typed: String): String = JSONArray(cleanLabel("", typed)).getString(1)
}
