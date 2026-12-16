package works.airos.summit.browser

import android.content.Context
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
class UpdateCheck(private val context: Context, private val offered: (Offer?) -> Unit) {
  class Offer(val version: String, val versionCode: Long, val name: String, val sha256: String)

  companion object {
    private const val DAY_MS = 24 * 60 * 60 * 1000L
    private const val LAST_CHECK = "updateLastCheck"
    // The side-load certificate also checked by tools/android/ci-sign.sh.
    private const val SIDELOAD_CERT = "a882957347b8cb4d579c68b84fa7f1d348d20543b1c8aa1f78633d4f90f8e458"
    private val versionFormat = Regex("""\d+\.\d+\.\d+\.git(\d{8}\.\d{4})""")
    private val timestamp = DateTimeFormatter.ofPattern("uuuuMMdd.HHmm", Locale.ROOT).withResolverStyle(ResolverStyle.STRICT)

    // ci-build-apk.sh uses the UTC commit minute. Its Unix minute is the Android version code.
    internal fun versionCode(version: String): Long? {
      val date = versionFormat.matchEntire(version)?.groupValues?.get(1) ?: return null
      return runCatching { LocalDateTime.parse(date, timestamp).toEpochSecond(ZoneOffset.UTC) / 60 }.getOrNull()
    }

    fun fromPlay(context: Context): Boolean = runCatching {
      context.packageManager.getInstallSourceInfo(context.packageName).installingPackageName == "com.android.vending"
    }.getOrDefault(true)

    fun enabled(context: Context): Boolean = BuildConfig.VERSION_CODE > 1 && !fromPlay(context) &&
      AndroidSettings.flag(context, AndroidSettings.CHECK_FOR_UPDATES, default = true)
  }

  private val main = Handler(Looper.getMainLooper())
  @Volatile private var running = false

  fun checkIfDue() {
    if (!enabled(context) || running) return
    val now = System.currentTimeMillis()
    if (now - AndroidSettings.long(context, LAST_CHECK) in 0 until DAY_MS) return
    running = true
    AndroidSettings.setLong(context, LAST_CHECK, now)
    Thread({
      val offer = runCatching {
        // Native code verifies the signed manifest and selects the APK for our ABI.
        val apk = JSONObject(requireNotNull(SummitCore.androidUpdate()))
        val version = apk.getString("version")
        val code = requireNotNull(versionCode(version))
        if (code > BuildConfig.VERSION_CODE) Offer(version, code, apk.getString("name"), apk.getString("sha256")) else null
      }.onFailure { Log.i("Summit", "Could not verify the Android release") }.getOrNull()
      main.post {
        running = false
        offered(offer?.takeIf { enabled(context) })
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
  var savedVersion by mutableStateOf<String?>(null)
    private set
  @Volatile private var cancelled = false

  fun cancelDownload() {
    if (!downloading) return
    cancelled = true
    SummitCore.cancelAndroidDownload(true)
  }

  /** Only a tap downloads an APK. Keep it private until the bytes, package, version and signer agree. */
  fun download(offer: Offer, downloads: Downloads) {
    if (downloading || !enabled(context) || offer.versionCode <= BuildConfig.VERSION_CODE) return
    downloading = true
    cancelled = false
    SummitCore.cancelAndroidDownload(false)
    Toast.makeText(context, "Downloading Summit ${offer.version}…", Toast.LENGTH_SHORT).show()
    Thread({
      val saved = runCatching {
        val file = File.createTempFile("summit-update-", ".apk", context.cacheDir)
        try {
          SummitCore.downloadAndroidUpdate(offer.name, offer.sha256, file.path) && matchesRelease(file, offer) &&
            !cancelled && enabled(context) && downloads.saveUpdate(file, offer.name)
        } finally {
          file.delete()
        }
      }.getOrDefault(false)
      main.post {
        downloading = false
        if (saved) savedVersion = offer.version
        val status = when {
          saved -> "Verified Summit ${offer.version}. Open Downloads to install it."
          cancelled -> "Update download cancelled."
          else -> "Could not download and verify the Summit update."
        }
        Toast.makeText(context, status, Toast.LENGTH_LONG).show()
      }
    }, "Summit update download").start()
  }
}
