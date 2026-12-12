package works.airos.summit.browser

import android.content.Context
import android.util.Log
import java.io.File

/**
 * Certificate Transparency's log list (#408): the APK's assets/ct/logs.cnf (resources/ct, tools/ct-log-list.py),
 * copied to the app's files where the network process reads it, as Linux's Browser::ctLogListFile writes its
 * built-in one. It is copied on the first start and after an app update (a new build may bring a new list).
 */
object CertificateTransparency {
  private const val TAG = "Summit"
  private const val ASSET = "ct/logs.cnf"
  private const val COPIED = "ctLogListCopiedFor"

  private var path: String? = null

  /** The list's file, or "" without one (the engine then checks no certificates; asked again next time). */
  @Synchronized
  fun logListFile(context: Context): String {
    path?.let { return it }
    val appContext = context.applicationContext
    val file = File(appContext.filesDir, "ct-logs.cnf")
    val preferences = appContext.getSharedPreferences("certificate-transparency", Context.MODE_PRIVATE)
    val build = runCatching {
      appContext.packageManager.getPackageInfo(appContext.packageName, 0).lastUpdateTime
    }.getOrDefault(0L)
    if (!file.isFile || preferences.getLong(COPIED, -1L) != build) {
      val copied = runCatching {
        val temporary = File(appContext.filesDir, "ct-logs.cnf.new")
        appContext.assets.open(ASSET).use { input -> temporary.outputStream().use { input.copyTo(it) } }
        check(temporary.renameTo(file)) { "rename failed" }
      }
      if (copied.isFailure) {
        Log.w(TAG, "no Certificate Transparency log list: ${copied.exceptionOrNull()}")
        return ""
      }
      preferences.edit().putLong(COPIED, build).apply()
    }
    return file.absolutePath.also { path = it }
  }
}
