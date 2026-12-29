package works.airos.summit.browser

import android.os.Handler
import android.os.Looper
import java.security.cert.X509Certificate
import java.util.Base64
import java.util.WeakHashMap
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WebContext
import org.wpewebkit.wpeview.WebPage
import works.airos.summit.core.SummitCore

object CertificatesNative {
  init { System.loadLibrary("summit") }

  @JvmStatic external fun warning(host: String, errors: Int, sha256: String, kind: Int, own: String, again: Boolean): String
  @JvmStatic external fun accept(host: String, sha256: String, subject: String)
  @JvmStatic external fun accepted(): String
}

/**
 * A page whose certificate could not be verified (#938), such as a router's at home: core/CertificateWarning.h decides
 * whether there is a way on, and says it. Accepted in a normal tab it counts for a week and is in the settings; in a
 * private tab, a Tor tab or an off-the-record visit it is in memory only, and ends with their context.
 */
class Certificates(private val browser: Browser) {
  private class Refused(val address: String, val host: String, val sha256: String, val certificate: X509Certificate, val ask: String, val button: String)

  /** What each context's engine was given: "host sha256". */
  private val given = WeakHashMap<WebContext, MutableSet<String>>()
  private val refused = WeakHashMap<Tab, Refused>()
  private val handler = Handler(Looper.getMainLooper())

  /**
   * The load of address failed over a certificate. Null: one that was accepted before, and the page loads again with
   * it. Otherwise the page to show; empty when nothing is known about the certificate.
   */
  fun failed(tab: Tab, page: WebPage, address: String): JSONObject? {
    refused.remove(tab)
    val failure = Connection.parse(page.getTLSFailure(address)) ?: return JSONObject()
    val certificate = failure.certificates.firstOrNull() ?: return JSONObject()
    val host = hostOf(address)
    val sha256 = Connection.sha256(certificate).replace(":", "").lowercase()
    val context = browser.contextOf(tab)
    val had = given[context].orEmpty()
    val own = if (tab.kind == 0) emptyList() else had.filter { it.startsWith("$host ") }.map { it.substringAfter(' ') }
    val warning = JSONObject(CertificatesNative.warning(host, failure.errors, sha256, tab.kind, JSONArray(own).toString(), "$host $sha256" in had))
    if (warning.optBoolean("passes")) {
      give(context, host, sha256, certificate)
      load(tab, page, address)
      return null
    }
    val texts = warning.optJSONArray("paragraphs") ?: JSONArray()
    val paragraphs = (0 until texts.length()).mapTo(ArrayList()) { texts.getString(it) }
    if (warning.optBoolean("offered")) {
      // When to go on is said with the question.
      val ask = paragraphs.removeAt(paragraphs.lastIndex).replace("private windows close", if (tab.visit != null) "visit ends" else "private tabs close")
        .replace("Tor windows close", "Tor tabs close")
      refused[tab] = Refused(address, host, sha256, certificate, ask, warning.getString("button"))
    }
    return warning.put("explanation", paragraphs.joinToString("\n\n"))
  }

  /** The page's button. The page stays until the question is answered. */
  fun ask(tab: Tab, page: WebPage) {
    val asked = refused[tab] ?: return
    val shown = { it: Tab -> it === tab && tab.page === page && refused[tab] === asked && OwnPages.shown(tab) }
    browser.ask(Browser.Question(asked.button + "?", asked.ask, "Continue", "Cancel", closed = { it === tab }, over = shown) { yes ->
      if (!yes || !shown(tab)) return@Question
      refused.remove(tab)
      OwnPages.used(tab)
      if (tab.kind == 0) {
        CertificatesNative.accept(asked.host, asked.sha256, asked.certificate.subjectX500Principal.name)
        SummitCore.save()
      }
      give(browser.contextOf(tab), asked.host, asked.sha256, asked.certificate)
      load(tab, page, asked.address)
    })
  }

  private fun give(context: WebContext, host: String, sha256: String, certificate: X509Certificate) {
    given.getOrPut(context) { HashSet() } += "$host $sha256"
    val body = Base64.getMimeEncoder(64, "\n".toByteArray()).encodeToString(certificate.encoded)
    context.allowTLSCertificate("-----BEGIN CERTIFICATE-----\n$body\n-----END CERTIFICATE-----\n", host)
  }

  /** Once the failed load, or the navigation of the button, is over. */
  private fun load(tab: Tab, page: WebPage, address: String) {
    handler.post { if (tab.page === page) page.loadUrl(address) }
  }

  /** As the engine compares it: an IPv6 address without its brackets. */
  private fun hostOf(address: String) = android.net.Uri.parse(address).host.orEmpty().lowercase().removeSurrounding("[", "]")
}
