package works.airos.summit.browser

import android.app.Activity
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInstaller
import android.content.pm.PackageManager
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import works.airos.summit.BuildConfig
import works.airos.summit.core.SummitCore
import java.io.File
import java.security.MessageDigest
import java.time.LocalDateTime
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.time.format.ResolverStyle
import java.util.Locale

/** Daily check for side-loaded releases (#481). Google Play handles its own updates. */
class UpdateCheck(private val context: Context, private val activeWindow: () -> Activity?, private val offered: (Offer?) -> Unit) {
  class Offer(val version: String, val versionCode: Long, val name: String, val sha256: String)

  companion object {
    private const val DAY_MS = 24 * 60 * 60 * 1000L
    private const val LAST_CHECK = "updateLastCheck"
    private const val NEXT_CHECK = "updateNextCheck"

    // Persist the first deadline as well. Repeated short visits should
    // neither contact the store at every launch nor keep moving it away.
    internal fun deadline(now: Long, last: Long, saved: Long, delay: () -> Int): Long {
      val earliest = if (last in 1..now) last + DAY_MS else 0L
      if (last <= now && saved > 0 && saved >= earliest && saved <= maxOf(now, earliest) + 3_600_000) return saved
      return maxOf(now, earliest) + delay() * 1000L
    }
    // The side-load certificate also checked by tools/android/ci-sign.sh.
    private const val SIDELOAD_CERT = "a882957347b8cb4d579c68b84fa7f1d348d20543b1c8aa1f78633d4f90f8e458"
    private val versionFormat = Regex("""\d+\.\d+\.\d+\.git(\d{8}\.\d{4})""")
    private val timestamp = DateTimeFormatter.ofPattern("uuuuMMdd.HHmm", Locale.ROOT).withResolverStyle(ResolverStyle.STRICT)

    // ci-build-apk.sh uses the UTC commit minute. Its Unix minute is the Android version code.
    internal fun versionCode(version: String): Long? {
      val date = versionFormat.matchEntire(version)?.groupValues?.get(1) ?: return null
      return runCatching { LocalDateTime.parse(date, timestamp).toEpochSecond(ZoneOffset.UTC) / 60 }.getOrNull()
    }

    private fun fromPlay(context: Context): Boolean = runCatching {
      context.packageManager.getInstallSourceInfo(context.packageName).installingPackageName == "com.android.vending"
    }.getOrDefault(true)

    internal fun supportsUpdates(buildType: String, code: Int, play: Boolean) =
      buildType == "sideload" && code > 1 && !play

    fun supported(context: Context): Boolean = supportsUpdates(BuildConfig.BUILD_TYPE, BuildConfig.VERSION_CODE, fromPlay(context))

    fun enabled(context: Context): Boolean = supported(context) &&
      AndroidSettings.flag(context, AndroidSettings.CHECK_FOR_UPDATES, default = true)
  }

  private val main = Handler(Looper.getMainLooper())
  private val tick = Runnable { checkIfDue() }
  var running by mutableStateOf(false)
    private set

  fun pause() = main.removeCallbacks(tick)

  fun checkIfDue() = runCheck(manual = false)
  fun checkNow() = runCheck(manual = true)

  private fun runCheck(manual: Boolean) {
    if (!enabled(context) || running || downloading || sessionId != null) return
    pause()
    val off = SummitCore.ownConnectionOff("updates")
    if (off.isNotEmpty()) {
      if (manual) notice(off)
      return
    }
    val now = System.currentTimeMillis()
    if (!manual) {
      val wait = SummitCore.scheduledConnectionWait()
      if (wait > 0) {
        main.postDelayed(tick, wait * 1000)
        return
      }
      val last = AndroidSettings.long(context, LAST_CHECK)
      val saved = AndroidSettings.long(context, NEXT_CHECK)
      val next = deadline(now, last, saved) { SummitCore.updateCheckDelaySeconds(true) }
      if (last > now) AndroidSettings.setLong(context, LAST_CHECK, 0)
      if (saved != next) AndroidSettings.setLong(context, NEXT_CHECK, next)
      if (next > now) {
        main.postDelayed(tick, next - now)
        return
      }
    }
    running = true
    AndroidSettings.setLong(context, LAST_CHECK, now)
    val next = deadline(now, now, 0) { SummitCore.updateCheckDelaySeconds(true) }
    AndroidSettings.setLong(context, NEXT_CHECK, next)
    main.postDelayed(tick, next - now)
    Thread({
      val result = runCatching {
        // Native code verifies the signed manifest and selects the APK for our ABI.
        val apk = JSONObject(requireNotNull(SummitCore.androidUpdate()))
        val version = apk.getString("version")
        val code = requireNotNull(versionCode(version))
        if (code > BuildConfig.VERSION_CODE) Offer(version, code, apk.getString("name"), apk.getString("sha256")) else null
      }.onFailure { Log.i("Summit", "Could not verify the Android release") }
      main.post {
        running = false
        if (!enabled(context)) return@post
        if (result.isSuccess) offered(result.getOrNull())
        if (manual) notice(when {
          result.isFailure -> "Could not verify the latest Summit release."
          result.getOrNull() == null -> "Summit is up to date."
          else -> "An update is available. Choose Update Summit in the menu."
        })
      }
    }, "Summit update check").start()
  }

  private fun matchesRelease(file: File, offer: Offer): Boolean {
    val flags = PackageManager.PackageInfoFlags.of(PackageManager.GET_SIGNING_CERTIFICATES.toLong())
    val info = context.packageManager.getPackageArchiveInfo(file.path, flags) ?: return false
    val signer = info.signingInfo?.apkContentsSigners?.singleOrNull() ?: return false
    val hash = MessageDigest.getInstance("SHA-256").digest(signer.toByteArray())
    return info.packageName == context.packageName && info.versionName == offer.version &&
      info.longVersionCode == offer.versionCode && hash.joinToString("") { "%02x".format(it) } == SIDELOAD_CERT
  }

  var downloading by mutableStateOf(false)
    private set
  private val installer get() = context.packageManager.packageInstaller
  private var sessionId: Int? = null
  private var confirmation by mutableStateOf<Intent?>(null)
  val ready get() = confirmation != null
  @Volatile private var cancelled = false

  fun cancelDownload() {
    if (downloading) {
      cancelled = true
      SummitCore.cancelAndroidDownload(true)
    }
    sessionId?.let { abandon(it) }
    sessionId = null
    confirmation = null
  }

  private fun abandon(id: Int) {
    runCatching { installer.abandonSession(id) }
  }

  /** Only a menu tap starts the transfer. No external storage or file grants. */
  fun download(offer: Offer) {
    if (downloading || sessionId != null || !enabled(context) || offer.versionCode <= BuildConfig.VERSION_CODE) return
    downloading = true
    cancelled = false
    SummitCore.cancelAndroidDownload(false)
    Toast.makeText(context, "Downloading Summit ${offer.version}…", Toast.LENGTH_SHORT).show()
    Thread({
      val id = runCatching {
        val file = File.createTempFile("summit-update-", ".apk", context.cacheDir)
        try {
          if (SummitCore.downloadAndroidUpdate(offer.name, offer.sha256, file.path) && matchesRelease(file, offer) &&
            !cancelled && enabled(context)) stage(file) else null
        } finally {
          file.delete()
        }
      }.getOrNull()
      main.post {
        if (id != null && !cancelled && enabled(context)) commit(id)
        else {
          if (id != null) abandon(id)
          downloading = false
          notice(if (cancelled) "Update download cancelled." else "Could not download and verify the Summit update.")
        }
      }
    }, "Summit update download").start()
  }

  /** Android owns the verified copy and always asks the user before replacing Summit. */
  private fun stage(file: File): Int {
    val params = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL).apply {
      setAppPackageName(context.packageName)
      setPackageSource(PackageInstaller.PACKAGE_SOURCE_DOWNLOADED_FILE)
      setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_REQUIRED)
      setSize(file.length())
    }
    val id = installer.createSession(params)
    try {
      installer.openSession(id).use { session ->
        session.openWrite("base.apk", 0, file.length()).use { out ->
          file.inputStream().use { check(it.copyTo(out) == file.length()) }
          session.fsync(out)
        }
      }
      return id
    } catch (error: Exception) {
      abandon(id)
      throw error
    }
  }

  private fun commit(id: Int) {
    sessionId = id
    // Android adds status and confirmation extras. Only the installer gets this
    // explicit callback to a non-exported receiver, unique to this session.
    runCatching {
      val result = PendingIntent.getBroadcast(context, id, Intent(context, UpdateResult::class.java),
        PendingIntent.FLAG_MUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
      installer.openSession(id).use { it.commit(result.intentSender) }
    }.onFailure {
      abandon(id)
      sessionId = null
      downloading = false
      notice("Could not open Android’s installer.")
    }
  }

  internal fun result(intent: Intent) {
    if (intent.getIntExtra(PackageInstaller.EXTRA_SESSION_ID, -1) != sessionId) return
    downloading = false
    confirmation = null
    when (intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)) {
      PackageInstaller.STATUS_PENDING_USER_ACTION -> {
        confirmation = intent.getParcelableExtra(Intent.EXTRA_INTENT, Intent::class.java)
        if (!ready || !enabled(context)) cancelDownload()
        else if (activeWindow()?.hasWindowFocus() == true) install()
        else notice("Verified update ready. Open the Summit menu to install it.")
      }
      PackageInstaller.STATUS_SUCCESS, PackageInstaller.STATUS_FAILURE_ABORTED -> sessionId = null
      else -> {
        sessionId = null
        notice("Android could not install the Summit update.")
      }
    }
  }

  fun install() {
    val intent = confirmation ?: return
    if (!enabled(context)) return cancelDownload()
    // Start in our active task. NEW_TASK can resume a stale Settings screen
    // from an earlier install. In the background, wait for another menu tap.
    val activity = activeWindow() ?: return
    // A system settings change can restart the app. Check now remains
    // available for an immediate retry without clearing the daily stamp.
    runCatching { activity.startActivity(intent) }.onFailure {
      cancelDownload()
      notice("Could not open Android’s installer.")
    }
  }

  private fun notice(message: String) = Toast.makeText(context, message, Toast.LENGTH_LONG).show()
}

/** Registered only in the downloadable APK's manifest. */
class UpdateResult : BroadcastReceiver() {
  override fun onReceive(context: Context, intent: Intent) {
    Browser.instanceOrNull()?.updateCheck?.result(intent)
  }
}
