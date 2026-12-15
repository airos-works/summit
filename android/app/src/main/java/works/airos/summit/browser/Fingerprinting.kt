package works.airos.summit.browser

import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WebContext
import works.airos.summit.core.SummitCore

/** libsummit's FingerprintingJni.cpp: the engine's webkit_summit_fingerprinting_* API. */
object FingerprintingNative {
  @JvmStatic external fun setSitePolicy(session: Long, site: String, value: Int)
  @JvmStatic external fun giveScriptSites(): Int
  @JvmStatic external fun salt(session: Long, url: String): Long
  // Hardened mode (#519): site "*" or a site, 1 on, 0 off, -1 the default.
  @JvmStatic external fun setHardenedSitePolicy(session: Long, site: String, value: Int)
}

/**
 * Fingerprinting protection (#322, #323, #350), as on air/OS: on by default, a
 * protected page reads canvas, WebGL and audio with a little noise of its site
 * and session, and sees reduced machine details (the screen as the window, 8
 * processors, Android's standard fonts, ...); the scripts of known
 * fingerprinting services get less still. The engine decides per main-frame
 * navigation from what each context is told here: the profile's switch and
 * the sites it is off for (core/Fingerprinting), shared with air/OS's
 * profile.json. Each context (the normal one, each private session) has its
 * own noise secret in the engine, so a new session reads other values.
 *
 * A private tab's own choice for a site lasts as long as its private session
 * and is not saved; a normal tab's is saved and does not apply to private
 * tabs, which are protected everywhere (#463, as air/OS's private windows).
 */
class Fingerprinting {
  companion object {
    private const val TAG = "Summit"
  }

  private var normal: WebContext? = null
  private var private: WebContext? = null
  private var scriptsGiven = false

  /**
   * A new engine context: the profile's choices, before its first page. A private session is protected everywhere,
   * whatever Settings or the sites turned off in normal tabs say (#463, as air/OS's private windows); its own
   * choices last the session.
   */
  fun contextCreated(context: WebContext, isPrivate: Boolean) {
    if (isPrivate) private = context else normal = context
    if (isPrivate) FingerprintingNative.setSitePolicy(context.networkSessionHandle, "*", 1)
    else give(context)
    // Every web process (of any context) gets the known scripts' list.
    if (!scriptsGiven) {
      scriptsGiven = true
      val count = FingerprintingNative.giveScriptSites()
      Log.i(TAG, "fingerprinting protection: ${if (enabled()) "on" else "off"}, $count known script sites")
    }
  }

  /** The private session ended: its context and its own choices are gone. */
  fun privateContextEnded() {
    private = null
  }

  private val given = mutableSetOf<String>()
  fun refreshPolicies() {
    given.toList().forEach { applyShieldPolicy(it, -1) }
    normal?.let(::give)
  }

  private fun give(context: WebContext) {
    val policies = JSONArray(SummitCore.fingerprintingPolicies())
    for (i in 0 until policies.length()) {
      val entry = policies.getJSONArray(i)
      if (entry.getString(0) != "*") given += entry.getString(0)
      FingerprintingNative.setSitePolicy(context.networkSessionHandle, entry.getString(0), entry.getInt(1))
    }
  }

  // The contexts the profile's choices go to: the normal one (#463: not private sessions).
  private val containers = mutableMapOf<Container, WebContext>()

  fun containerCreated(container: Container, context: WebContext) {
    containers[container] = context
    give(context)
  }

  private fun contexts() = listOfNotNull(normal) + containers.values

  /** A site's policy from its shields (#346: shields down turn protection off there; -1 gives the default back). */
  fun applyShieldPolicy(site: String, value: Int) {
    if (value >= 0) given += site else given -= site
    for (context in contexts()) FingerprintingNative.setSitePolicy(context.networkSessionHandle, site, value)
  }

  /** Settings › Privacy › Protect against fingerprinting. From each page's next load. */
  fun enabled(): Boolean = SummitCore.flag("fingerprintingProtection")

  fun setEnabled(on: Boolean) {
    if (!SummitCore.setSetting("fingerprintingProtection", on.toString())) return
    SummitCore.save()
    for (context in contexts()) FingerprintingNative.setSitePolicy(context.networkSessionHandle, "*", if (on) 1 else 0)
  }

  /** Whether the tab's next load of its address is protected (the site menu's switch). */
  fun protects(tab: Tab): Boolean {
    val context = tab.visit?.context ?: containers[tab.container] ?: (if (tab.private) private else normal) ?: return false
    return FingerprintingNative.salt(context.networkSessionHandle, tab.url) != 0L
  }

  /** Whether the site menu offers the switch: http(s) pages only are protected. */
  fun applies(tab: Tab): Boolean = !tab.extensionPage && (tab.url.startsWith("https://") || tab.url.startsWith("http://"))

  /**
   * The site menu's (or the shield's) switch for the tab's site: off or on again from the next load. A private tab's
   * choice stays in its private session; a normal tab's is saved and given to the normal context.
   */
  fun setSiteProtected(tab: Tab, protect: Boolean) {
    if (tab.private) {
      val context = tab.visit?.context ?: private ?: return
      val site = siteOf(tab.url) ?: return
      FingerprintingNative.setSitePolicy(context.networkSessionHandle, site, if (protect) 1 else 0)
      return
    }
    setSiteOff(tab.url, !protect)
  }

  /** Settings › Privacy › Sites where it is off. */
  fun sitesOff(): List<String> {
    val array = JSONArray(SummitCore.fingerprintingSitesOff())
    return (0 until array.length()).map { array.getString(it) }
  }

  /** Adds (off) or removes a site (a host name, or an address) from the sites where it is off. */
  fun setSiteOff(siteOrUrl: String, off: Boolean): Boolean {
    val url = if (siteOrUrl.contains("://")) siteOrUrl else "https://${siteOrUrl.trim()}/"
    val answer = JSONObject(SummitCore.setFingerprintingSiteOff(url, off))
    val site = answer.optString("site").ifEmpty { return false }
    SummitCore.save()
    applyShieldPolicy(site, answer.getInt("value"))
    return true
  }

  // The host name the profile keys a site by (core CrossSiteCookieSite: lower-case, without "www."); it covers its
  // subdomains in the engine.
  private fun siteOf(url: String): String? {
    val host = runCatching { android.net.Uri.parse(url).host }.getOrNull()?.lowercase()?.removePrefix("www.")
    return host?.ifEmpty { null }
  }
}
