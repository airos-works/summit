package works.airos.summit.browser

import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.SystemClock
import android.util.Log
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import works.airos.summit.core.SummitCore

/** The shared rules and words (ExternalLinksJni.cpp, core/ExternalLinks.h, core/AndroidIntent.h). */
internal object ExternalLinksNative {
  @JvmStatic external fun own(url: ByteArray): Boolean
  @JvmStatic external fun link(url: ByteArray): String?
  @JvmStatic external fun decide(request: ByteArray): String
  @JvmStatic external fun allow(scheme: ByteArray, page: ByteArray, allowed: Boolean): Boolean
}

/**
 * Links for other apps (#815): mailto:, tel:, the ones that start a meeting, and Android's intent: links. The page
 * stays, and after a question that names the site and the app the link opens there.
 */
class ExternalLinks(private val browser: Browser) {
  class Question internal constructor(internal val tab: Tab, internal val page: String, internal val scheme: String,
      internal val intent: Intent, words: JSONObject) {
    val title: String = words.getString("title")
    val text: String = words.getString("text")
    /** "Always allow", or "" where nothing is kept. */
    val option: String = words.getString("option")
    internal val failed: String = words.getString("failed")
  }

  private var asking by mutableStateOf<Question?>(null)
  /** One at a time: a page cannot stack them. That of a tab behind waits there until another tab asks. */
  val question: Question? get() = asking?.takeIf { it.tab === browser.selected }

  /** When a page had its question. One that loads itself again without a key or touch is the same page still. */
  private val asked = HashMap<Tab, Long>()

  /** A button of Summit's own pages and cards, which is no other app's. */
  fun own(url: String): Boolean = ExternalLinksNative.own(url.encodeToByteArray())

  /** A page goes to [url]. True when that is another app's: then no page loads for it. */
  fun handsOn(tab: Tab, url: String, mainFrame: Boolean, gesture: Boolean): Boolean {
    if (own(url)) return false
    val link = JSONObject(ExternalLinksNative.link(url.encodeToByteArray()) ?: return false)
    // Not from inside the engine's question about the link. A preview has no place for one of Summit's.
    if (tab !== browser.preview) browser.later { handOn(tab, link, mainFrame, gesture) }
    return true
  }

  fun isOne(url: String): Boolean = ExternalLinksNative.link(url.encodeToByteArray()) != null

  /** From the menu of a held link. */
  fun chosen(tab: Tab, url: String) {
    ExternalLinksNative.link(url.encodeToByteArray())?.let { handOn(tab, JSONObject(it), mainFrame = true, gesture = true) }
  }

  /** The person entered or chose [url]. */
  fun entered(tab: Tab, url: String): Boolean {
    val link = JSONObject(ExternalLinksNative.link(url.encodeToByteArray()) ?: return false)
    if (tab === browser.preview) return true
    val web = link.getString("web")
    val app = intentFor(link)
    if (app == null && web.isNotEmpty()) browser.navigateResolved(tab, web)
    else ask(tab, link, app, page = "", otherFrame = false, gesture = true, shown = true)
    return true
  }

  private fun handOn(tab: Tab, link: JSONObject, mainFrame: Boolean, gesture: Boolean) {
    if (tab !in browser.tabs) return
    val shown = tab === browser.selected
    // A window that a page opened only for this link: the page asks, and the window goes.
    val opener = if (mainFrame && !tab.hasPage && tab.openerId != 0L) browser.tabs.firstOrNull { it.id == tab.openerId } else null
    if (opener != null) browser.close(tab)
    val asks = opener ?: tab
    val app = intentFor(link)
    val web = link.getString("web")
    if (app == null && web.isNotEmpty()) {
      // The way out is the page's own next page: as any that it goes to by itself.
      if (mainFrame) asks.page?.loadUrl(web)
      return
    }
    // The engine does not say which site a frame is of: its question names none.
    ask(asks, link, app, if (mainFrame) asks.committedUrl else "", !mainFrame, gesture, shown)
  }

  private fun ask(tab: Tab, link: JSONObject, app: App?, page: String, otherFrame: Boolean, gesture: Boolean, shown: Boolean) {
    val scheme = link.getString("scheme")
    val url = link.getString("url")
    if (url.isEmpty() || question != null) return
    val words = JSONObject(ExternalLinksNative.decide(JSONObject().put("scheme", scheme).put("page", page).put("gesture", gesture)
      .put("otherFrame", otherFrame).put("private", tab.private || tab.tor || tab.visit != null).put("shown", shown)
      .put("asked", tab in asked).put("program", app?.label.orEmpty()).put("url", url).toString().encodeToByteArray()))
    val answer = words.getString("answer")
    if (answer == "refuse") return
    if (app == null) {
      if (!gesture) asked[tab] = SystemClock.uptimeMillis()
      return notice(words.getString("none"))
    }
    val question = Question(tab, page, scheme, app.intent, words)
    if (answer == "open") start(question) else asking = question
  }

  fun answer(question: Question, open: Boolean, always: Boolean) {
    if (asking !== question) return
    asking = null
    asked[question.tab] = SystemClock.uptimeMillis()
    if (!open) return
    if (always && ExternalLinksNative.allow(question.scheme.encodeToByteArray(), question.page.encodeToByteArray(), true)) SummitCore.save()
    start(question)
  }

  /** The site asks again. */
  fun forget(scheme: String, origin: String) {
    ExternalLinksNative.allow(scheme.encodeToByteArray(), origin.encodeToByteArray(), false)
  }

  fun started(tab: Tab) {
    if (asking?.tab === tab) asking = null
    asked[tab]?.let { if (it < browser.lastInput) asked.remove(tab) }
  }

  fun closed(tab: Tab) {
    if (asking?.tab === tab) asking = null
    asked.remove(tab)
  }

  private class App(val intent: Intent, val label: String)

  /** Null when no other app opens the link. Only parts of apps that are meant for links from web pages. */
  private fun intentFor(link: JSONObject): App? {
    val url = link.getString("url").ifEmpty { return null }
    val intent = Intent(Intent.ACTION_VIEW, Uri.parse(url)).addCategory(Intent.CATEGORY_BROWSABLE).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
    link.getString("package").ifEmpty { null }?.let { intent.setPackage(it) }
    val packages = browser.packages
    val own = browser.ownPackage
    val found = packages.queryIntentActivities(intent, PackageManager.MATCH_DEFAULT_ONLY).filter { it.activityInfo.packageName != own }
    if (found.isEmpty()) return null
    val chosen = packages.resolveActivity(intent, PackageManager.MATCH_DEFAULT_ONLY)?.activityInfo?.packageName
    val one = found.firstOrNull { it.activityInfo.packageName == chosen } ?: found.singleOrNull()
    // Android asks which one.
    return App(intent, one?.loadLabel(packages)?.toString()?.ifBlank { null } ?: "another app")
  }

  private fun start(question: Question) {
    try {
      browser.startApp(question.intent)
    } catch (error: Exception) {
      Log.w("ExternalLinks", "an app did not start: ${error.javaClass.simpleName}")
      notice(question.failed)
    }
  }

  private fun notice(text: String) = browser.toast(text, Toast.LENGTH_LONG)
}
