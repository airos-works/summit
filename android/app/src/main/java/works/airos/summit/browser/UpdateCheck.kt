package works.airos.summit.browser

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.util.Log
import org.json.JSONObject
import works.airos.summit.BuildConfig
import java.net.HttpURLConnection
import java.net.URL

/**
 * Summit for Android looks for a newer build of itself (#481): the rolling release latest-android, which CI
 * publishes for every build of main (docs/android.md, "Published builds"), once a day while Summit is used. A newer one
 * is offered in the page menu; the release page has the APKs and their SHA-256. Installs from Google Play update
 * through Play and do not check. Builds of one's own (version code 1) do not check either.
 */
class UpdateCheck(private val context: Context, private val offered: (Offer) -> Unit) {
  class Offer(val version: String, val versionCode: Long, val pageUrl: String)

  companion object {
    private const val RELEASE_API = "https://api.github.com/repos/airos-works/summit/releases/tags/latest-android"
    const val RELEASE_PAGE = "https://github.com/airos-works/summit/releases/tag/latest-android"
    private const val DAY_MS = 24 * 60 * 60 * 1000L
    private const val LAST_CHECK = "updateLastCheck"
    private val VERSION_CODE = Regex("""version code (\d+)""")
    private val VERSION_NAME = Regex("""version (\d+\.\d+\.\d+[^\s,)]*)""")

    /** Whether this install updates through Google Play (which must not be bypassed) rather than from the releases. */
    fun fromPlay(context: Context): Boolean = runCatching {
      context.packageManager.getInstallSourceInfo(context.packageName).installingPackageName == "com.android.vending"
    }.getOrDefault(false)

    /** On unless turned off, for side-loaded release builds. */
    fun enabled(context: Context): Boolean = BuildConfig.VERSION_CODE > 1 && !fromPlay(context) &&
      AndroidSettings.flag(context, AndroidSettings.CHECK_FOR_UPDATES, default = true)

    /** What the release's notes say: (version name, version code), or null. */
    fun parseRelease(body: String): Pair<String, Long>? {
      val code = VERSION_CODE.find(body)?.groupValues?.get(1)?.toLongOrNull() ?: return null
      return (VERSION_NAME.find(body)?.groupValues?.get(1) ?: code.toString()) to code
    }
  }

  private val main = Handler(Looper.getMainLooper())
  @Volatile private var running = false

  /** Checks when the last check is a day old (or now, when asked); the answer comes on the main thread. */
  fun checkIfDue(force: Boolean = false) {
    if (!force && !enabled(context)) return
    val now = System.currentTimeMillis()
    if (!force && now - AndroidSettings.long(context, LAST_CHECK) < DAY_MS) return
    if (running) return
    running = true
    Thread({
      try {
        val offer = fetch()
        AndroidSettings.setLong(context, LAST_CHECK, now)
        if (offer != null && offer.versionCode > BuildConfig.VERSION_CODE) main.post { offered(offer) }
      } catch (e: Exception) {
        Log.i("Summit", "update check: $e")
      } finally {
        running = false
      }
    }, "Summit update check").start()
  }

  private fun fetch(): Offer? {
    val connection = URL(RELEASE_API).openConnection() as HttpURLConnection
    try {
      connection.connectTimeout = 15_000
      connection.readTimeout = 15_000
      connection.setRequestProperty("Accept", "application/vnd.github+json")
      // No cookies, nothing about the device beyond what a request needs.
      connection.setRequestProperty("User-Agent", "Summit-Android-update-check")
      if (connection.responseCode != 200) return null
      val release = JSONObject(connection.inputStream.bufferedReader().use { it.readText() })
      val (name, code) = parseRelease(release.optString("body")) ?: return null
      return Offer(name, code, RELEASE_PAGE)
    } finally {
      connection.disconnect()
    }
  }
}

