package works.airos.summit.browser

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.core.SummitCore

/** The rules' native side (RoutingJni.cpp, core/LinkRouting.h). */
internal object RoutingNative {
  /** LinkRules.ROUTES and REWRITES: asked first, so that a link costs nothing while there is no rule. */
  @JvmStatic external fun inUse(): Int
  @JvmStatic external fun rules(): String
  @JvmStatic external fun setRules(json: String)
  @JvmStatic external fun route(url: String, app: String, page: String): String
  @JvmStatic external fun rewrite(url: String): String
  @JvmStatic external fun explain(url: String, app: String): String
  @JvmStatic external fun problem(json: String): String
}

/**
 * Link rules (#715): where a link from another app, or one followed to another site, opens, and hosts rewritten before
 * they load. In the shared profile, so a rule for a window, a space or another profile made on a computer is kept, and
 * here does what a phone can: a tab, or the usual place.
 */
class LinkRules(private val browser: Browser, private val context: Context) {
  /** Counts changes, for the settings page. */
  var version by mutableStateOf(0)
    private set
  /** The apps that opened links since the start, last first: their package names, for a rule's editor. */
  var recentApps by mutableStateOf(emptyList<String>())
    private set

  fun rules() = JSONObject(RoutingNative.rules())

  fun save(rules: JSONObject) {
    RoutingNative.setRules(rules.toString())
    SummitCore.save()
    version++
  }

  /** The address to load for url, or null. For what loads in the main frame, but not where a server redirects. */
  fun rewrite(url: String): String? =
    if (RoutingNative.inUse() and REWRITES != 0) JSONArray(RoutingNative.rewrite(url)).optString(0).ifEmpty { null } else null

  private val profileName by lazy {
    Profiles.entries(context).getJSONObject("profiles").optJSONObject(Profiles.id(context))?.optString("name").orEmpty()
  }

  private class Place(val private: Boolean, val container: Container?)

  /** Null for the usual place: no rule, or one for something this phone does not have. */
  private fun place(url: String, app: String, page: String): Place? {
    if (RoutingNative.inUse() and ROUTES == 0) return null
    val decision = JSONObject(RoutingNative.route(url, app, page))
    val to = decision.getString("to")
    if (to == "default") return null
    // Always private, also with a profile or container this phone lacks.
    if (to == "private") return Place(true, null)
    val profile = decision.getString("profile")
    if (profile.isNotEmpty() && !profile.equals(profileName, ignoreCase = true)) return null
    val name = decision.getString("container")
    val container = Container.entries.firstOrNull { it.title.equals(name, ignoreCase = true) }
    if (name.isNotEmpty() && container == null) return null
    return Place(false, container)
  }

  /** Opens a link from another app where a rule says; false when none does. */
  fun openFromApp(url: String, app: String): Boolean {
    if (app.isNotEmpty()) recentApps = (listOf(app) + recentApps).distinct().take(5)
    val place = place(url, app, "") ?: return false
    if (!place.private && browser.switchToOpenTab(url, null, place.container)) return true
    browser.go(url, browser.newTab(private = place.private, container = place.container.takeUnless { _ -> place.private }))
    return true
  }

  /** A link followed in a page to another site; false to follow it there. Private and Tor tabs keep their links. */
  fun openFromPage(tab: Tab, url: String): Boolean {
    if (tab.private || tab.tor || tab.visit != null || tab.extensionWindow != 0L || tab === browser.preview) return false
    if (!url.startsWith("http")) return false
    val place = place(url, "", tab.url) ?: return false
    // Already where the rule wants it.
    if (!place.private && place.container != null && place.container == tab.container) return false
    // Not from inside the engine's question about the link.
    browser.later {
      if (tab !in browser.tabs) return@later
      if (!place.private && browser.switchToOpenTab(url, null, place.container)) return@later
      browser.go(url, browser.newTab(private = place.private, after = tab, container = place.container.takeUnless { _ -> place.private }))
    }
    return true
  }

  companion object {
    private const val ROUTES = 1
    private const val REWRITES = 2
  }
}
