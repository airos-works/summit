package works.airos.summit.browser

import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import org.wpewebkit.wpeview.WebPageClient
import works.airos.summit.core.SummitCore

/** The shared rules and words (SignInQuestionJni.cpp, core/HttpSignIn.h). */
internal object HttpSignInNative {
  @JvmStatic external fun asks(request: ByteArray, page: ByteArray): Boolean
  @JvmStatic external fun question(request: ByteArray): String
  @JvmStatic external fun take(url: ByteArray): String?
  @JvmStatic external fun fills(server: ByteArray, request: ByteArray): Boolean
}

/**
 * Servers and proxies that ask for a name and password by HTTP (#800). The question is over the tab that loads from
 * them; a tab behind asks when it is shown. Nothing is saved: the engine keeps an answer in memory for its session.
 */
class HttpSignIns(private val browser: Browser) {
  data class Space(val host: String, val port: Int, val realm: String, val proxy: Boolean, val secure: Boolean, val basic: Boolean) {
    internal fun request(failed: Boolean = false): ByteArray = JSONObject().put("host", host).put("port", port).put("realm", realm)
      .put("proxy", proxy).put("secure", secure).put("basic", basic).put("failed", failed).toString().encodeToByteArray()
  }

  class Question internal constructor(val tab: Tab, val space: Space, internal val handler: WebPageClient.HttpAuthHandler,
      failed: Boolean, user: String, password: String) {
    private val words = JSONObject(HttpSignInNative.question(space.request(failed)))
    val heading: String = words.getString("heading")
    val lines: List<String> = words.getJSONArray("lines").let { lines -> List(lines.length()) { lines.getString(it) } }
    var user by mutableStateOf(user)
    var password by mutableStateOf(password)
  }

  private class Refused(val tab: Tab, val space: Space, val at: Long)
  private class Account(val server: String, val user: String, val password: String)

  private val waiting = mutableStateListOf<Question>()
  /** Cancelled in a tab until it loads a page after another key or touch: a page that loads itself again asks no more. */
  private val refused = mutableListOf<Refused>()
  /** The name last tried in a tab, for the question after a refusal. */
  private val tried = HashMap<Tab, Pair<Space, String>>()
  /** The name and password that the address a tab goes to had. */
  private val accounts = HashMap<Tab, Account>()

  /** The one to show now. A proxy is asked by one tab for all of its session, so any of them shows its question. */
  val question: Question? get() = browser.selected?.let { tab ->
    waiting.firstOrNull { it.tab === tab } ?: waiting.firstOrNull { it.space.proxy && sameSession(it.tab, tab) }
  }

  private fun sameSession(a: Tab, b: Tab) = a.private == b.private && a.tor == b.tor && a.visit === b.visit && a.container == b.container

  fun asked(tab: Tab, handler: WebPageClient.HttpAuthHandler, host: String, realm: String) {
    // How a proxy is reached is not known, so its question warns.
    val space = Space(host, handler.port, realm, handler.isProxy, !handler.isProxy && handler.scheme == "https", handler.isBasic)
    val pages = listOf(tab.arriving, if (tab.arriving.isEmpty()) "" else tab.lastNavigationTarget, tab.committedUrl)
    // A link preview has no place for a question.
    if (tab !in browser.tabs || refused.any { it.tab === tab && it.space == space } ||
      pages.none { it.isNotEmpty() && HttpSignInNative.asks(space.request(), it.encodeToByteArray()) }) return handler.cancel()
    val before = tried[tab]?.takeIf { it.first == space }
    // The engine does not say so of every proxy.
    val failed = handler.isRetry || before != null
    val account = accounts[tab]?.takeIf { !failed && HttpSignInNative.fills(it.server.encodeToByteArray(), space.request()) }
    waiting += Question(tab, space, handler, failed, before?.second ?: account?.user.orEmpty(), account?.password.orEmpty())
  }

  /** One answer serves all requests of the tab, for a proxy of the session, that wait for the same server and realm. */
  fun answer(question: Question, signIn: Boolean) {
    if (question !in waiting) return
    val same = waiting.filter { it.space == question.space && (it.tab === question.tab || it.space.proxy && sameSession(it.tab, question.tab)) }
    waiting.removeAll(same)
    if (signIn && question.space.proxy && !question.tab.tor) SummitCore.proxySignedIn(question.tab.private || question.tab.visit != null,
      question.space.host, question.space.port, question.user.encodeToByteArray(), question.password.encodeToByteArray())
    if (signIn) tried[question.tab] = question.space to question.user
    else refused += Refused(question.tab, question.space, SystemClock.uptimeMillis())
    same.forEach { if (signIn) it.handler.proceed(question.user, question.password) else it.handler.cancel() }
  }

  /** The engine let go of the request: its load ended, or the tab goes elsewhere. */
  fun gone(handler: WebPageClient.HttpAuthHandler) {
    waiting.removeAll { it.handler === handler }
  }

  fun started(tab: Tab) {
    refused.removeAll { it.tab === tab && it.at < browser.lastInput }
  }

  fun arrived(tab: Tab) {
    tried.remove(tab)
    accounts.remove(tab)
  }

  fun closed(tab: Tab) {
    arrived(tab)
    refused.removeAll { it.tab === tab }
    waiting.removeAll { it.tab === tab }
  }

  /** [url] without a name and password, which only fill in the question of that very server. */
  fun take(tab: Tab?, url: String): String {
    if ('@' !in url) return url
    val taken = JSONObject(HttpSignInNative.take(url.encodeToByteArray()) ?: return url)
    val account = Account(taken.getString("server"), taken.getString("user"), taken.getString("password"))
    if (tab != null && (account.user.isNotEmpty() || account.password.isNotEmpty())) accounts[tab] = account
    return taken.getString("url")
  }

  /** A link with a name and password loads without them. The address field stays with the page until the next is there. */
  fun followed(tab: Tab, url: String): Boolean {
    val page = tab.page ?: return false
    val clean = take(tab, url)
    if (clean == url) return false
    // Not from inside the engine's question about the link.
    browser.later { if (tab.page === page) page.loadUrl(clean) }
    return true
  }
}
