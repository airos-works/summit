package works.airos.summit.browser

import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.util.WeakHashMap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject
import org.wpewebkit.wpe.WebKitWebView
import org.wpewebkit.wpeview.WebPage
import works.airos.summit.core.SummitCore

/** An optional second source alongside Android Autofill. Only the native
 * chooser gets a list. A page can receive one answer to its own request. */
class SavedDetails(private val browser: Browser) {
  private val main = MainScope()
  private val installed = WeakHashMap<WebPage, Int>()
  private var enabled = 0
  private var sequence = 0L
  private var saving = false
  private val formsScript by lazy { SummitCore.detailScript(false).decodeToString() }
  private val loginScript by lazy { SummitCore.detailScript(true).decodeToString() }

  class Offer(val tab: Tab, val page: WebPage, val passwords: Boolean, val details: JSONObject,
              val reply: WebKitWebView.ScriptMessageReply?, val url: String, val secure: Boolean, val serial: Long) {
    val id = details.getLong("id")
    val origin = details.getString("origin")
    val saving = details.getBoolean("saving")
    val choices = details.getJSONArray("choices")
    var confirming by mutableStateOf(saving)
    var selected by mutableStateOf(0)
  }
  var pending by mutableStateOf<Offer?>(null)
    private set

  fun enabled(groups: Int) {
    if (groups == enabled) return
    enabled = groups
    dismiss()
    browser.tabs.forEach { tab -> tab.page?.let { attach(tab, it) } }
    browser.preview?.let { tab -> tab.page?.let { attach(tab, it) } }
  }

  fun attach(tab: Tab, page: WebPage) {
    if (tab.private || tab.tor || tab.extensionPage || enabled == 0) return
    val added = installed[page] ?: 0
    if (enabled and 8 != 0 && added and 8 == 0)
      page.addWorldScript("summit-saved-forms", "summitAutoFill", formsScript) { body, reply ->
        message(tab, page, false, body, reply)
      }
    if (enabled and 16 != 0 && added and 16 == 0)
      page.addWorldScript("summit-saved-logins", "summitPasswords", loginScript) { body, reply ->
        message(tab, page, true, body, reply)
      }
    installed[page] = added or enabled
  }

  private fun active(tab: Tab, page: WebPage, passwords: Boolean): Boolean =
    (enabled and (if (passwords) 16 else 8)) != 0 && !tab.private && !tab.tor && !tab.extensionPage &&
      browser.visibleTab === tab && tab.page === page && !page.isDestroyed

  private fun message(tab: Tab, page: WebPage, passwords: Boolean, body: String, reply: WebKitWebView.ScriptMessageReply) {
    if (!active(tab, page, passwords) || body.length > 131072) {
      reply.reply("")
      return
    }
    val type = runCatching { JSONObject(body).optString("type") }.getOrNull()
    val previous = pending
    if (type != "field" && type != "submit") {
      if (type == "leave" && previous?.passwords == passwords && !previous.confirming) dismiss()
      reply.reply("")
      return
    }
    if (saving || previous?.confirming == true) {
      reply.reply("")
      return
    }
    // The page that asks: page.url is already the next one's while a load is on its way.
    val url = tab.committedUrl
    val secure = tab.connection?.secure == true
    val serial = ++sequence
    saving = type == "submit"
    // A submitted form may navigate immediately. Finish its reply now.
    // Only a fill offer keeps a reply to the original document.
    val target = if (saving) { reply.reply(""); null } else reply
    if (previous != null) release(previous)
    val bytes = body.encodeToByteArray()
    main.launch {
      val data = withContext(Dispatchers.IO) {
        try { SummitCore.offerDetails(url.encodeToByteArray(), secure, passwords, bytes) }
        finally { bytes.fill(0) }
      }
      if (data == null) {
        if (sequence == serial) saving = false
        target?.reply("")
        return@launch
      }
      val item = Offer(tab, page, passwords, JSONObject(data), target, url, secure, serial)
      if (sequence != serial || !active(tab, page, passwords) || (!item.saving && url != tab.committedUrl)) {
        if (sequence == serial) saving = false
        release(item)
      }
      else pending = item
    }
  }

  private fun release(item: Offer) {
    if (pending === item) pending = null
    item.reply?.reply("")
    SummitCore.answerDetails(item.id, -1, byteArrayOf(), false)
  }

  fun pageStarted() {
    if (!saving) dismiss()
  }

  fun dismiss() {
    saving = false
    sequence++
    pending?.let { release(it) }
  }

  fun commit(item: Offer) {
    if (item !== pending) return
    val tab = item.tab
    val page = item.page
    if (!active(tab, page, item.passwords) || (!item.saving && tab.committedUrl != item.url)) {
      dismiss()
      return
    }
    pending = null
    saving = false
    val secure = if (item.saving) item.secure else tab.connection?.secure == true
    main.launch {
      val data = withContext(Dispatchers.IO) {
        SummitCore.answerDetails(item.id, item.selected, item.url.encodeToByteArray(), secure)
      }
      val current = sequence == item.serial && active(tab, page, item.passwords) && item.url == tab.committedUrl &&
        secure == (tab.connection?.secure == true)
      item.reply?.reply(if (current && !item.saving) data.orEmpty() else "")
      if ((current || item.saving) && data == null) browser.view?.let {
        Toast.makeText(it.context, "Couldn’t access saved details. Check your device lock.", Toast.LENGTH_LONG).show()
      }
    }
  }
}
