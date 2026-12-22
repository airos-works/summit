package works.airos.summit.browser

import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import works.airos.summit.core.SummitCore

/** Native side: android/app/src/main/cpp/PermissionsJni.cpp. */
object PermissionsNative {
  init { System.loadLibrary("summit") }

  @JvmStatic external fun dropExpired(): Boolean
  @JvmStatic external fun setAnswer(permission: String, origin: String, answer: String, until: Long): Boolean
  @JvmStatic external fun rememberable(permission: String): Boolean
  @JvmStatic external fun preloadPages(): Boolean
  @JvmStatic external fun setPreloadPages(on: Boolean)
  @JvmStatic external fun muteSite(url: String): String
  @JvmStatic external fun mutedSites(): String
  @JvmStatic external fun setSiteMuted(url: String, mute: Boolean): Boolean
  @JvmStatic external fun notificationsDenied(origin: String): Boolean
}

/**
 * How long a site's answer to a permission question lasts (#344, as air/OS's and Linux's Remember menu, Firefox's and
 * Safari's): this visit, 24 hours, a week or always in normal tabs; this visit or until private (Tor) tabs close in
 * private and Tor tabs, where nothing reaches the profile. Timed and lasting answers are the shared profile's
 * (sitePermissions with an "until"), and go when their time is up; this visit's stay here and end once no tab of the
 * kind shows the site (its registrable domain) and the answer is more than 10 seconds old. Camera, microphone,
 * location and local connections start on This visit (#485, #544). One per process.
 */
class Permissions private constructor(private val browser: Browser) {
  companion object {
    private const val SWEEP_MS = 5_000L
    private const val VISIT_GRACE_MS = 10_000L

    @Volatile private var instance: Permissions? = null

    fun get(browser: Browser): Permissions =
      instance ?: synchronized(this) { instance ?: Permissions(browser).also { instance = it } }

    /** The shortest answer for what lets a site see, hear or locate the person, as Brave and Firefox (air/OS). */
    fun defaultDuration(permissions: List<String>, kept: Boolean): Duration =
      if (!kept || permissions.any { it == "camera" || it == "microphone" || it == "geolocation"
          || it == "local-network" || it == "loopback-network" }) Duration.VISIT
      else Duration.ALWAYS
  }

  enum class Duration(val seconds: Long) {
    VISIT(0), DAY(24 * 3600L), WEEK(7 * 24 * 3600L), ALWAYS(0),
    /** Private and Tor tabs: until the last tab of the kind closes. */
    SESSION(0);

    fun label(tor: Boolean): String = when (this) {
      VISIT -> "This visit"
      DAY -> "For 24 hours"
      WEEK -> "For a week"
      ALWAYS -> "Always"
      SESSION -> if (tor) "Until Tor tabs close" else "Until private tabs close"
    }
  }

  /**
   * The choices the question offers a tab: nothing is saved from private and Tor tabs. None for screen sharing and the
   * clipboard, which are asked every time (the profile never keeps them: SitePermissionNames).
   */
  fun durations(tab: Tab, permissions: List<String>): List<Duration> = when {
    !rememberable(permissions) -> emptyList()
    tab.visit != null -> listOf(Duration.VISIT)
    tab.private -> listOf(Duration.VISIT, Duration.SESSION)
    else -> listOf(Duration.VISIT, Duration.DAY, Duration.WEEK, Duration.ALWAYS)
  }

  fun rememberable(permissions: List<String>) = permissions.isNotEmpty() && permissions.all { PermissionsNative.rememberable(it) }

  private data class Key(val permission: String, val origin: String, val kind: String)
  private class Grant(val allowed: Boolean, val site: String, val session: Boolean) {
    val given = SystemClock.uptimeMillis()
  }

  private val grants = HashMap<Key, Grant>()
  private val handler = Handler(Looper.getMainLooper())
  private val sweep = Runnable { sweep() }

  private fun kind(tab: Tab) = when {
    tab.visit != null -> "visit-" + tab.visit.id
    tab.tor -> "tor"
    tab.private -> "private"
    else -> "normal"
  }

  /**
   * The answer the site already has for every permission asked: "allow", "deny" or "" (ask). In private and Tor tabs a
   * saved Block applies and a saved Allow does not (#463: what lowers protection is not taken there).
   */
  fun answer(tab: Tab, origin: String, permissions: List<String>): String {
    if (permissions.isEmpty()) return ""
    sweep()
    if (PermissionsNative.dropExpired()) SummitCore.save()
    val kind = kind(tab)
    val answers = permissions.map { permission ->
      grants[Key(permission, origin, kind)]?.let { if (it.allowed) "allow" else "deny" } ?: SummitCore.sitePermission(permission, origin)
        .takeIf { kind == "normal" || it == "deny" }.orEmpty()
        .ifEmpty { if (permission == "notifications" && PermissionsNative.notificationsDenied(origin)) "deny" else "" }
    }
    return when {
      answers.any { it == "deny" } -> "deny"
      answers.all { it == "allow" } -> "allow"
      else -> ""
    }
  }

  /** The question was answered: for duration (null: this request only). */
  fun remember(tab: Tab, origin: String, permissions: List<String>, allowed: Boolean, duration: Duration?) {
    when (duration) {
      null -> return
      Duration.VISIT, Duration.SESSION -> {
        val site = PrivacyNative.domainOf(origin).ifEmpty { origin }
        for (p in permissions) grants[Key(p, origin, kind(tab))] = Grant(allowed, site, duration == Duration.SESSION)
        handler.removeCallbacks(sweep)
        handler.postDelayed(sweep, SWEEP_MS)
      }
      Duration.DAY, Duration.WEEK, Duration.ALWAYS -> {
        if (tab.private) return
        val until = if (duration.seconds > 0) System.currentTimeMillis() / 1000 + duration.seconds else 0L
        var changed = false
        for (p in permissions) {
          grants.remove(Key(p, origin, "normal"))
          changed = PermissionsNative.setAnswer(p, origin, if (allowed) "allow" else "deny", until) || changed
        }
        if (changed) SummitCore.save()
      }
    }
  }

  /** Ends the visits no tab is on any more, and private and Tor tabs' answers once those tabs are gone. */
  private fun sweep() {
    handler.removeCallbacks(sweep)
    if (grants.isEmpty()) return
    val now = SystemClock.uptimeMillis()
    val open = HashMap<String, MutableSet<String>>()
    for (tab in browser.tabs) open.getOrPut(kind(tab)) { HashSet() }.add(PrivacyNative.domainOf(tab.url))
    grants.entries.removeAll { (key, grant) ->
      val sites = open[key.kind]
      if (grant.session) sites == null else now - grant.given > VISIT_GRACE_MS && sites?.contains(grant.site) != true
    }
    if (grants.isNotEmpty()) handler.postDelayed(sweep, SWEEP_MS)
  }

  /** Settings › Site Permissions changed or removed an answer: this visit's for it go too. */
  fun forget(permission: String, origin: String) {
    grants.keys.removeAll { it.permission == permission && it.origin == origin }
  }
}
