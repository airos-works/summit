package works.airos.summit

import android.content.ComponentCallbacks2
import android.system.Os
import android.util.Log
import java.io.File
import org.wpewebkit.WPEApplication
import works.airos.summit.browser.Browser
import works.airos.summit.browser.CrashReports

/**
 * The engine's auxiliary processes (web content, network, GPU) are services of
 * this app in their own processes; WPEApplication loads the right native
 * libraries for each. Only the main process runs the browser.
 */
class SummitApplication : WPEApplication() {
  override fun onCreate() {
    // The browser and GPU services both need this before loading WPE.
    // A failure to set up isolation must stop startup, as a failed bind does.
    if (BuildConfig.ISOLATE_WEB_PROCESSES)
      Os.setenv("SUMMIT_ISOLATE_WEB_PROCESSES", "1", true)
    // Debug builds: the engine's SUMMIT_* switches, as on air/OS, from
    // files/summit.env (KEY=VALUE lines), set before the engine starts.
    if (BuildConfig.DEBUG && !android.os.Process.isIsolated()) {
      runCatching {
        File(filesDir, "summit.env").takeIf { it.isFile }?.readLines()?.forEach { line ->
          val key = line.substringBefore('=', "").trim()
          if (key.isNotEmpty() && !key.startsWith("#")) {
            Os.setenv(key, line.substringAfter('='), true)
            Log.i("Summit", "environment: $key")
          }
        }
      }
    }
    super.onCreate()
    if (processKind == ProcessKind.MAIN) CrashReports.watch(this)
  }

  override fun onTrimMemory(level: Int) {
    super.onTrimMemory(level)
    if (processKind == ProcessKind.MAIN) Browser.instanceOrNull()?.onTrimMemory(level)
  }

  @Suppress("OVERRIDE_DEPRECATION")
  override fun onLowMemory() {
    super.onLowMemory()
    if (processKind == ProcessKind.MAIN) Browser.instanceOrNull()?.onTrimMemory(ComponentCallbacks2.TRIM_MEMORY_COMPLETE)
  }
}
