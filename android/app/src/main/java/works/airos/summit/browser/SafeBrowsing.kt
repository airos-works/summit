package works.airos.summit.browser

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.wpewebkit.wpeview.WebPage
import works.airos.summit.core.SummitCore
import java.util.concurrent.Executors

/** The same local page, frame and download checks as the desktops (#435). */
class SafeBrowsing(private val context: Context, private val blocker: ContentBlocker) {
  /** [block]: a filter list blocks the page whole (#636), rather than a Safe Browsing list. */
  class Warning(val url: String, val malware: Boolean, val canVisit: Boolean, val block: ContentBlocker.PageBlock? = null)

  private val handler = Handler(Looper.getMainLooper())
  private val worker = Executors.newSingleThreadExecutor { Thread(it, "Site warning lists") }
  private val directory = Profiles.directory(context).resolve("SafeBrowsing").absolutePath
  private val refresh = object : Runnable {
    override fun run() {
      val wait = SummitCore.scheduledConnectionWait()
      if (wait > 0) handler.postDelayed(this, wait * 1000) else updateNow()
    }
  }
  private val certificates = object : Runnable {
    override fun run() {
      worker.execute {
        val delay = PrivacyNative.revocationCheckDelay(directory, true)
        handler.postDelayed(this, delay * 1000L)
      }
    }
  }
  var enabled by mutableStateOf(AndroidSettings.flag(context, AndroidSettings.SAFE_BROWSING, true))
    private set
  var updating by mutableStateOf(false)
    private set
  var failed by mutableStateOf(false)
    private set
  /** Why the lists were not asked for: their switch in Summit's own connections is off. */
  var off by mutableStateOf("")
    private set
  var updated by mutableLongStateOf(0L)
    private set

  // Only the first cached read can be on a navigation's critical path.
  // Never wait for the network, even on a fresh install.
  private val loaded = worker.submit {
    val last = PrivacyNative.loadSafeBrowsing(directory) * 1000L
    handler.postDelayed(certificates, PrivacyNative.revocationCheckDelay(directory, false) * 1000L)
    handler.post {
      updated = last
      if (enabled && !updating) schedule()
    }
  }

  private fun schedule() {
    handler.removeCallbacks(refresh)
    val age = System.currentTimeMillis() - updated
    val delay = when {
      failed || off.isNotEmpty() -> 30 * 60_000L
      age in 0 until HOUR -> HOUR - age
      else -> 10_000L
    }
    handler.postDelayed(refresh, delay)
  }

  fun setActive(on: Boolean) {
    enabled = on
    handler.removeCallbacks(refresh)
    if (on) schedule() else PrivacyNative.stopSafeBrowsingUpdate(true)
  }

  fun updateNow() {
    if (!enabled || updating) return
    handler.removeCallbacks(refresh)
    updating = true
    PrivacyNative.stopSafeBrowsingUpdate(false)
    worker.execute {
      val complete = PrivacyNative.updateSafeBrowsing(directory)
      handler.post {
        updating = false
        off = SummitCore.ownConnectionOff("site-warnings")
        failed = !complete && enabled && off.isEmpty()
        if (complete) updated = System.currentTimeMillis()
        if (enabled) schedule()
      }
    }
  }

  private fun check(tab: Tab, url: String): String? {
    if (!enabled || !(url.startsWith("https://") || url.startsWith("http://"))) return null
    loaded.get()
    val threat = PrivacyNative.safeBrowsingThreat(url) ?: return null
    if (!tab.private && !tab.tor) PrivacyReport.get(context).dangerousBlocked()
    return threat
  }

  fun stopNavigation(tab: Tab, page: WebPage, url: String, method: String, mainFrame: Boolean): Boolean {
    if (mainFrame) {
      val allowed = tab.allowedNavigation
      tab.allowedNavigation = null
      if (allowed == url && method == "GET") return false
    }
    val threat = check(tab, url)
    val block = if (threat == null) blocker.pageBlock(tab, url) ?: return false else null
    if (block != null) {
      if (block.dangerous && !tab.private && !tab.tor) PrivacyReport.get(context).dangerousBlocked()
      if (!mainFrame) blocker.frameStopped(tab, url, block)
    }
    if (mainFrame) {
      tab.loading = false
      tab.awaitingResponse = false
      tab.appLoad = false
      // The previous document is still visible. Never label it with the blocked URL.
      tab.url = tab.committedUrl.takeUnless { it == url || it.isEmpty() } ?: "about:blank"
      tab.safetyWarning = Warning(url, threat == "malware", method == "GET", block)
    }
    return true
  }

  fun stopDownload(tab: Tab, url: String): Boolean {
    if (check(tab, url) == null) return false
    Toast.makeText(context, "Summit stopped a dangerous download", Toast.LENGTH_LONG).show()
    return true
  }

  private companion object {
    const val HOUR = 60 * 60_000L
  }
}
