package works.airos.summit.browser

import org.json.JSONArray
import org.wpewebkit.wpeview.WebContext
import works.airos.summit.core.SummitCore

/**
 * Hardened mode (#456, #519), as on air/OS and Linux: WebKit's Lockdown Mode for a site's pages, in a web process of
 * their own without the JavaScript JIT and WebAssembly, and without the riskier web features (WebGL, WebGPU, Web Audio,
 * PDF.js, ...). Settings › Privacy selects chosen sites, unfamiliar sites or every site. A site's own choice (the shield's
 * switch) turns it on or off there. The engine applies it to main-frame http(s) navigations from what each context is
 * told here: "*" for every site, then each site's choice, from the profile (core SiteShields, shared with air/OS's
 * profile.json). Only persistent sessions get exact-host familiarity exceptions (#517). Tor tabs are always hardened.
 */
class Hardened {
  private val contexts = mutableMapOf<WebContext, Boolean>()
  private var familiar = emptySet<String>()
  // Sync can remove an exception that was last applied in this session.
  private val given = mutableSetOf<String>()

  fun contextCreated(context: WebContext, persistent: Boolean = true) {
    if (persistent) refreshFamiliarHosts()
    contexts[context] = persistent
    give(context)
    if (persistent) for (host in familiar)
      FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "/$host", 0)
  }

  /**
   * Tor tabs: always and for every site, before the context's first page. Neither Settings nor a site's choice reaches this
   * context, as it is not one of `contexts`.
   */
  fun torContextCreated(context: WebContext) {
    FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "*", 1)
  }

  fun contextEnded(context: WebContext) {
    contexts -= context
  }

  fun refreshPolicies() {
    given.toList().forEach { applyShieldPolicy(it, -1) }
    contexts.keys.forEach(::give)
  }

  private fun give(context: WebContext) {
    FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "*", if (mode() == "chosen") -1 else 1)
    val policies = JSONArray(SummitCore.shieldPolicies())
    for (i in 0 until policies.length()) {
      val entry = policies.getJSONArray(i)
      if (entry.getString(1) != "hardened") continue
      FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, entry.getString(0), entry.getInt(2))
      given += entry.getString(0)
    }
  }

  /** A site's choice from the shields (core ShieldSitePolicies "hardened": 1 on, 0 off, -1 the default). */
  fun applyShieldPolicy(site: String, value: Int) {
    if (site != "*") {
      if (value >= 0) given += site else given -= site
    }
    for (context in contexts.keys) FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, site, value)
  }

  fun mode(): String = SummitCore.setting("hardenedMode")

  fun setMode(mode: String) {
    if (!SummitCore.setSetting("hardenedMode", mode)) return
    SummitCore.save()
    refreshFamiliarHosts()
    applyShieldPolicy("*", if (mode == "chosen") -1 else 1)
  }

  /** Apply changes on the next navigation without reloading the current page. */
  fun refreshFamiliarHosts() {
    if (mode() != "unfamiliar" && familiar.isEmpty()) return
    val hosts = JSONArray(SummitCore.familiarHosts())
    val next = (0 until hosts.length()).mapTo(mutableSetOf()) { hosts.getString(it) }
    if (next == familiar) return
    val removed = familiar - next
    val added = next - familiar
    for ((context, persistent) in contexts) {
      if (!persistent) continue
      for (host in removed) FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "/$host", -1)
      for (host in added) FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "/$host", 0)
    }
    familiar = next
  }

  /** Whether the shield offers the site's own choice. */
  fun applies(tab: Tab): Boolean = !tab.private && !tab.tor && tab.visit == null && !tab.extensionPage &&
    (tab.url.startsWith("https://") || tab.url.startsWith("http://"))
}
