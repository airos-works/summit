package works.airos.summit.browser

import android.net.Uri
import android.os.Handler
import android.os.Looper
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
  private companion object {
    /** How long a page in front waits before it shows another tab's question. */
    const val OWN_QUESTION_MS = 2000L
    const val LOOK_MS = 500L
  }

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

  /** Since when a tab's load waits, and the tabs that have asked in it. */
  private val since = HashMap<Tab, Long>()
  private val hasAsked = mutableSetOf<Tab>()
  /** Another tab's question that the tab in front shows ([behind]). */
  private var borrowed by mutableStateOf<Question?>(null)
  private val handler = Handler(Looper.getMainLooper())
  private val look = Runnable { look() }

  /** The one to show now. A proxy is asked by one tab for all of its session, so any of them shows its question. */
  val question: Question? get() = browser.selected?.let { tab ->
    waiting.firstOrNull { it.tab === tab } ?: waiting.firstOrNull { it.space.proxy && sameSession(it.tab, tab) }
      ?: borrowed?.takeIf { it in waiting && behind(tab, it) }
  }

  /**
   * The engine has six connections to a server, and a page that asks keeps its own. With enough of them behind it, the
   * page in front never gets as far as asking: it shows the question of one of them. Only a page from that very server
   * that has nothing yet and has not asked itself, and only in the same session.
   */
  private fun behind(tab: Tab, question: Question): Boolean {
    if (question.space.proxy || question.tab === tab || !tab.loading || tab.arriving.isEmpty() || tab in hasAsked ||
      !sameSession(question.tab, tab)) return false
    val address = Uri.parse(tab.arriving)
    val port = if (address.port > 0) address.port else if (address.scheme == "https") 443 else 80
    return address.scheme == (if (question.space.secure) "https" else "http") && port == question.space.port &&
      address.host.equals(question.space.host, ignoreCase = true)
  }

  private fun look() {
    handler.removeCallbacks(look)
    val tab = browser.selected
    // Usually its own comes in a moment.
    val waits = tab != null && SystemClock.uptimeMillis() - since.getOrPut(tab, SystemClock::uptimeMillis) >= OWN_QUESTION_MS
    borrowed = if (waits) borrowed?.takeIf { it in waiting && behind(tab, it) } ?: waiting.firstOrNull { behind(tab, it) } else null
    if (waiting.any { !it.space.proxy }) handler.postDelayed(look, LOOK_MS)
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
    if (!handler.isProxy) hasAsked += tab
    waiting += Question(tab, space, handler, failed, before?.second ?: account?.user.orEmpty(), account?.password.orEmpty())
    look()
  }

  /**
   * A name and password serve every request of the session that waits for the same server and realm: the engine uses
   * them for all. A no is for the tab, and for a proxy also for the session.
   */
  fun answer(question: Question, signIn: Boolean) {
    if (question !in waiting) return
    val same = waiting.filter { it.space == question.space && (it.tab === question.tab || (signIn || it.space.proxy) && sameSession(it.tab, question.tab)) }
    waiting.removeAll(same)
    // The tab in front has a connection soon, and asks itself.
    browser.selected?.let { since[it] = SystemClock.uptimeMillis() }
    if (signIn && question.space.proxy && !question.tab.tor) SummitCore.proxySignedIn(question.tab.private || question.tab.visit != null,
      question.space.host, question.space.port, question.user.encodeToByteArray(), question.password.encodeToByteArray())
    if (signIn) same.forEach { tried[it.tab] = question.space to question.user }
    else refused += Refused(question.tab, question.space, SystemClock.uptimeMillis())
    same.forEach { if (signIn) it.handler.proceed(question.user, question.password) else it.handler.cancel() }
  }

  /** The engine let go of the request: its load ended, or the tab goes elsewhere. */
  fun gone(handler: WebPageClient.HttpAuthHandler) {
    waiting.removeAll { it.handler === handler }
  }

  fun started(tab: Tab) {
    since[tab] = SystemClock.uptimeMillis()
    hasAsked -= tab
    refused.removeAll { it.tab === tab && it.at < browser.lastInput }
  }

  fun arrived(tab: Tab) {
    // The engine can have the answer from elsewhere, and does not say then that it asks no more.
    waiting.removeAll { it.tab === tab }
    tried.remove(tab)
    accounts.remove(tab)
  }

  fun closed(tab: Tab) {
    arrived(tab)
    since.remove(tab)
    hasAsked -= tab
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
