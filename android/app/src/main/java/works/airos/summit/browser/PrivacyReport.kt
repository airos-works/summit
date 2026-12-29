package works.airos.summit.browser

import android.content.Context
import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import java.util.concurrent.Executors

/** Native side: android/app/src/main/cpp/PrivacyReportJni.cpp. */
object PrivacyReportNative {
  init { System.loadLibrary("summit") }

  @JvmStatic external fun load(path: String)
  @JvmStatic external fun countPage(page: Long, counted: Boolean)
  @JvmStatic external fun parametersStripped()
  @JvmStatic external fun dangerousBlocked()
  @JvmStatic external fun saveIfChanged(): Boolean
  @JvmStatic external fun forgetSince(since: Long)
  @JvmStatic external fun forgetSite(site: String)
  @JvmStatic external fun card(): String
  @JvmStatic external fun setCardShown(shown: Boolean)
  @JvmStatic external fun report(limit: Int): String
}

/**
 * Privacy statistics (#342, as air/OS's and Linux's core PrivacyStats): what the blocker stopped on normal tabs' pages
 * and the other protections did, for the last 30 days, in profile/privacy-stats.json. The new tab's card shows the
 * totals and opens the Privacy Report. Private and Tor tabs are not counted. One per process, made by [get].
 */
class PrivacyReport private constructor(appContext: Context) {
  companion object {
    /** Written at most every half minute while something changes, as Linux's. */
    private const val SAVE_MS = 30_000L

    @Volatile private var instance: PrivacyReport? = null

    fun get(context: Context): PrivacyReport =
      instance ?: synchronized(this) { instance ?: PrivacyReport(context.applicationContext).also { instance = it } }

    fun instanceOrNull(): PrivacyReport? = instance
  }

  private val handler = Handler(Looper.getMainLooper())
  private val writer = Executors.newSingleThreadExecutor { Thread(it, "Privacy statistics") }
  private val save = object : Runnable {
    override fun run() {
      writer.execute { PrivacyReportNative.saveIfChanged() }
      handler.postDelayed(this, SAVE_MS)
    }
  }

  /** The Privacy Report is on screen. */
  var reportShown by mutableStateOf(false)
  /** Bumped when the card's totals or its visibility change (the card reads them again). */
  var changes by mutableIntStateOf(0)
    private set

  init {
    // Off the main thread (the first page's start comes here); events before it is read are not counted.
    val path = Profiles.directory(appContext).resolve("privacy-stats.json").absolutePath
    writer.execute {
      PrivacyReportNative.load(path)
      handler.post { changes++ }
    }
    handler.postDelayed(save, SAVE_MS)
  }

  /** A tab's page starts a load (ContentBlocker.pageStarted): only normal tabs' pages count. */
  fun pageStarted(page: Long, tab: Tab) {
    PrivacyReportNative.countPage(page, !tab.private && !tab.tor)
    changes++
  }

  fun pageClosed(page: Long) = PrivacyReportNative.countPage(page, false)

  /** Link tracking protection removed parameters from a normal tab's navigation. */
  fun parametersStripped(tab: Tab) {
    if (!tab.private && !tab.tor) PrivacyReportNative.parametersStripped()
  }

  /** Ordered after the initial load even when the first attempted page was stopped. */
  fun dangerousBlocked() {
    writer.execute {
      PrivacyReportNative.dangerousBlocked()
      handler.post { changes++ }
    }
  }

  /** Writes what changed, then calls [then] on the main thread. */
  fun saveNow(then: () -> Unit) = writer.execute {
    PrivacyReportNative.saveIfChanged()
    handler.post(then)
  }

  /** Clear Browsing Data with history (seconds since 1970, 0 for all time), as air/OS's Clear History. */
  fun forgetSince(since: Long) {
    PrivacyReportNative.forgetSince(since)
    changes++
  }

  fun forgetSite(site: String) {
    PrivacyReportNative.forgetSite(site)
    changes++
  }

  fun card(): JSONObject = JSONObject(PrivacyReportNative.card())

  fun setCardShown(shown: Boolean) {
    PrivacyReportNative.setCardShown(shown)
    changes++
  }

  fun report(): JSONObject = JSONObject(PrivacyReportNative.report(20))
}
