package works.airos.summit.browser

import org.json.JSONArray

/** The shared rules for tabs (core TabOrganizer, docs/tabs-and-links.md), through libsummit's TabsJni.cpp. */
object TabRules {
  init {
    // Its library, loaded by the core's bridge.
    works.airos.summit.core.SummitCore
  }

  @JvmStatic private external fun cleanLabel(name: String, icon: String): String

  /** What a typed name becomes: one line, trimmed; "" for the page's own title (#712). */
  fun cleanName(typed: String): String = JSONArray(cleanLabel(typed, "")).getString(0)

  /** What a typed or picked icon becomes: its first emoji whole, or one or two letters; "" for the site's own (#712). */
  fun cleanIcon(typed: String): String = JSONArray(cleanLabel("", typed)).getString(1)
}
