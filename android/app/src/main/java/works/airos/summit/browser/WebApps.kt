package works.airos.summit.browser

import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.ui.WebAppActivity

/** WebAppsJni.cpp. */
internal object WebAppsNative {
  @JvmStatic external fun plan(page: String): String
  @JvmStatic external fun icon(page: String, url: String): ByteArray?
}

/**
 * Sites that are apps (#951): a page whose web app manifest asks for a window of its own gets one from the Home screen
 * ([WebAppActivity]), with the session of the tab it was added from. Its tab belongs to that window ([Tab.app]): it is
 * in no list of tabs, not in the saved session, and closes with the window.
 */
object WebApps {
  /** An app on the Home screen. [url] is where it starts, which also tells one from another. */
  data class App(val url: String, val name: String, val container: Int)

  /** What a page's manifest says; [window]: the site wants a window of its own. */
  class Plan(val name: String, val url: String, val window: Boolean, val icon: Bitmap?)

  private const val NAME = "summit.app.name"
  private const val CONTAINER = "summit.app.container"
  private const val WORLD = "summit-web-app"

  fun intent(context: Context, app: App): Intent = Intent(Intent.ACTION_VIEW, Uri.parse(app.url)).setClass(context, WebAppActivity::class.java)
    .putExtra(NAME, app.name).putExtra(CONTAINER, app.container).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)

  /** The app of the window's intent, which only Summit makes (the activity is not exported). */
  fun of(intent: Intent?): App? {
    val url = intent?.dataString?.takeIf { it.startsWith("https://") || it.startsWith("http://") } ?: return null
    return App(url, intent.getStringExtra(NAME).orEmpty(), intent.getIntExtra(CONTAINER, 0))
  }

  // As linux/common/WebApps.cpp's; the engine's answer to a script does not wait for a promise here.
  private const val ASK = """
(() => {
  globalThis.summitWebApp = '';
  (async () => {
    const link = document.querySelector('link[rel~="manifest"]');
    let manifest = null, manifestURL = '';
    if (link && link.href) {
      manifestURL = link.href;
      try {
        const response = await fetch(link.href, { credentials: link.crossOrigin === 'use-credentials' ? 'include' : 'same-origin' });
        if (response.ok) manifest = await response.json();
      } catch (error) { }
    }
    const icons = [...document.querySelectorAll('link[rel~="icon"], link[rel~="apple-touch-icon"]')]
      .map((icon) => ({ src: icon.href, sizes: icon.sizes ? icon.sizes.value : '', type: icon.type || '' }));
    const named = document.querySelector('meta[name="application-name"], meta[name="apple-mobile-web-app-title"]');
    globalThis.summitWebApp = JSON.stringify({ manifest, manifestURL, icons, title: document.title, appName: named ? named.content : '', url: location.href });
  })();
  return '';
})()"""

  /** What the tab's page says of itself, or null when it does not answer within a few seconds. Main thread. */
  suspend fun plan(tab: Tab): Plan? {
    val page = tab.page ?: return null
    suspend fun run(script: String): String {
      val answer = CompletableDeferred<String>()
      page.evaluateJavascriptInWorld(WORLD, script) { answer.complete(it.orEmpty()) }
      return answer.await()
    }
    val info = withTimeoutOrNull(4000) {
      run(ASK)
      var text = ""
      while (text.isEmpty()) {
        text = runCatching { JSONArray("[${run("globalThis.summitWebApp || ''")}]").optString(0) }.getOrDefault("")
        if (text.isEmpty()) delay(100)
      }
      text
    } ?: return null
    val plan = JSONObject(WebAppsNative.plan(info))
    val name = plan.optString("name").ifEmpty { return null }
    val window = plan.optString("display") in setOf("standalone", "minimal-ui", "fullscreen")
    val address = plan.optString("icon")
    val from = tab.url
    val icon = if (address.isEmpty()) null else withContext(Dispatchers.IO) {
      WebAppsNative.icon(from, address)?.let { decode(it) }
    }
    return Plan(name, plan.optString("url"), window, icon)
  }

  /** A site's picture may be far larger than an icon. */
  private fun decode(bytes: ByteArray): Bitmap? {
    val size = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size, size)
    var sample = 1
    while (maxOf(size.outWidth, size.outHeight) / (sample * 2) >= 216) sample *= 2
    return BitmapFactory.decodeByteArray(bytes, 0, bytes.size, BitmapFactory.Options().apply { inSampleSize = sample })
  }
}
