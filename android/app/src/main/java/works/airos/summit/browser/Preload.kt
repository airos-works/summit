package works.airos.summit.browser

import org.wpewebkit.wpeview.WebPage
import works.airos.summit.core.SummitCore

/**
 * Settings › Preload pages and connect ahead (#416, as air/OS's Preferences › Privacy): one switch for rel=prefetch,
 * speculation rules, rel=preconnect (and Early Hints') and rel=dns-prefetch (the engine's LinkLoader asks the preconnect
 * preference for it). Off in private and Tor tabs and with the blocker set to aggressive, whatever the switch says.
 * `<a ping>` is off for every page (the engine's SummitWebPagePreferences, shared with air/OS).
 */
object Preload {
  private val features = listOf("LinkPrefetch", "SpeculationRulesPrefetch", "LinkPreconnect", "LinkPreconnectEarlyHints")

  fun enabled(tab: Tab): Boolean =
    !tab.private && PermissionsNative.preloadPages() && SummitCore.setting("contentBlocking") != "aggressive"

  /** For the page's next loads. */
  fun apply(tab: Tab, page: WebPage) {
    val on = enabled(tab)
    for (feature in features) page.settings.setFeatureEnabled(feature, on)
  }
}
