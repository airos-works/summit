package works.airos.summit.browser

import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WebContext
import works.airos.summit.core.SummitCore

/**
 * Hardened mode (#456, #519), as on air/OS and Linux: WebKit's Lockdown Mode for a site's pages, in a web process of
 * their own without the JavaScript JIT and WebAssembly, and without the riskier web features (WebGL, WebGPU, Web Audio,
 * PDF.js, ...). Off by default; Settings › Privacy turns it on everywhere, and a site's own choice (the shield's
 * switch) turns it on or off there. The engine applies it to main-frame http(s) navigations from what each context is
 * told here: "*" for every site, then each site's choice, from the profile (core SiteShields, shared with air/OS's
 * profile.json). Private sessions get the same choices but do not change them, as on Linux.
 */
class Hardened {
  private val sessions = mutableSetOf<WebContext>()
  // The sites given a choice of their own, so a forgotten one can be given -1.
  private var familiar = emptySet<String>()
  private val given = mutableSetOf<String>()

  fun contextCreated(context: WebContext) {
    sessions += context
    refreshFamiliarHosts()
    give(context)
  }

  fun contextEnded(context: WebContext) {
    sessions -= context
  }

  private fun contexts() = sessions

  private fun give(context: WebContext) {
    FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "*", if (mode() != 0) 1 else -1)
    for (host in familiar) FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "=$host", 0)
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
    if (value >= 0) given += site else given -= site
    for (context in contexts()) FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, site, value)
  }

  fun mode() = when {
    SummitCore.flag("hardenedEverywhere") -> 2
    SummitCore.flag("hardenUnfamiliar") -> 1
    else -> 0
  }

  fun setMode(mode: Int) {
    SummitCore.setSetting("hardenedEverywhere", (mode == 2).toString())
    SummitCore.setSetting("hardenUnfamiliar", (mode == 1).toString())
    SummitCore.save()
    refreshFamiliarHosts()
    for (context in contexts()) FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "*", if (mode != 0) 1 else -1)
  }

  fun refreshFamiliarHosts() {
    if (mode() != 1 && familiar.isEmpty()) return
    val hosts = JSONArray(SummitCore.familiarHosts())
    val next = (0 until hosts.length()).map { hosts.getString(it) }.toSet()
    if (next == familiar) return
    for (context in contexts()) {
      for (host in familiar - next) FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "=$host", -1)
      for (host in next - familiar) FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "=$host", 0)
    }
    familiar = next
  }

  fun defaultFor(site: String) = mode() == 2 || (mode() == 1 && site !in familiar)

  /** Whether the shield offers the switch: normal tabs' http(s) pages. */
  fun applies(tab: Tab): Boolean = !tab.private && !tab.tor && !tab.extensionPage &&
    (tab.url.startsWith("https://") || tab.url.startsWith("http://"))

  /** Whether the tab's site is hardened: everywhere unless turned off there, or turned on there. */
  fun isOn(tab: Tab): Boolean {
    val shields = JSONObject(SummitCore.shieldChoices(tab.url))
    return if (defaultFor(shields.optString("site"))) !shields.optBoolean("hardenedOff") else shields.optBoolean("hardened")
  }
}
