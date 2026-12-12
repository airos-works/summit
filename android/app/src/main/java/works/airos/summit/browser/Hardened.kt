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
  private var normal: WebContext? = null
  private var private: WebContext? = null
  // The sites given a choice of their own, so a forgotten one can be given -1.
  private val given = mutableSetOf<String>()

  fun contextCreated(context: WebContext, isPrivate: Boolean) {
    if (isPrivate) private = context else normal = context
    give(context)
  }

  fun privateContextEnded() {
    private = null
  }

  private fun contexts() = listOfNotNull(normal, private)

  private fun give(context: WebContext) {
    FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "*", if (everywhere()) 1 else -1)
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

  /** Settings › Privacy › Hardened mode on every site. From each page's next load. */
  fun everywhere(): Boolean = SummitCore.flag("hardenedEverywhere")

  fun setEverywhere(on: Boolean) {
    if (!SummitCore.setSetting("hardenedEverywhere", on.toString())) return
    SummitCore.save()
    for (context in contexts()) FingerprintingNative.setHardenedSitePolicy(context.networkSessionHandle, "*", if (on) 1 else -1)
  }

  /** Whether the shield offers the switch: normal tabs' http(s) pages. */
  fun applies(tab: Tab): Boolean = !tab.private && !tab.tor && !tab.extensionPage &&
    (tab.url.startsWith("https://") || tab.url.startsWith("http://"))

  /** Whether the tab's site is hardened: everywhere unless turned off there, or turned on there. */
  fun isOn(tab: Tab): Boolean {
    val shields = JSONObject(SummitCore.shieldChoices(tab.url))
    return if (everywhere()) !shields.optBoolean("hardenedOff") else shields.optBoolean("hardened")
  }
}
