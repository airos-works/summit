package works.airos.summit.browser

import android.os.Handler
import android.os.Looper
import org.json.JSONObject
import org.wpewebkit.wpeview.WPEDownload

/**
 * Files that the interface asks for go over https first, as pages do (core/HttpsOnly.h, SecureFile). When that gives
 * no answer, or the server sends the file on to an http address, a Tor tab and HTTPS-Only ask before anything goes
 * over http; other tabs load it by http. Main thread.
 */
class SecureFiles(private val browser: Browser) {
  private class Wanted(val id: Long, val tab: Tab) {
    var stopped = false
    var giveUp: Runnable? = null
  }

  private val handler = Handler(Looper.getMainLooper())
  private var nextId = 1L
  /** What waits for an answer, by its tab and the address asked for now. */
  private val waiting = HashMap<Pair<Long, String>, ArrayDeque<Wanted>>()

  fun download(tab: Tab, url: String) {
    val wanted = Wanted(nextId++, tab)
    ask(wanted, PrivacyNative.fileStart(wanted.id, url, tab.private, tab.kind))
  }

  private fun ask(wanted: Wanted, address: String) {
    // A closed tab's file is not asked for from another one: that one may be of another kind.
    val page = wanted.tab.page ?: return PrivacyNative.fileDone(wanted.id)
    val key = wanted.tab.id to address
    wanted.stopped = false
    waiting.getOrPut(key) { ArrayDeque() }.addLast(wanted)
    if (PrivacyNative.fileMayFallBack(wanted.id))
      wanted.giveUp = Runnable { if (waiting[key]?.contains(wanted) == true) wanted.tab.page?.cancelDownload(address) }
        .also { handler.postDelayed(it, HTTPS_ANSWER_MS) }
    page.downloadUrl(address)
  }

  /** Whether the file asked for with [requested] may go on to [url], where its server sends it. */
  fun mayFollow(tab: Tab, requested: String, url: String): Boolean {
    val wanted = waiting[tab.id to requested]?.firstOrNull() ?: return true
    if (PrivacyNative.fileRedirect(wanted.id, url)) return true
    wanted.stopped = true
    return false
  }

  /** The engine tells of a download; true when it is not to be listed or started: it is tried by http, or asked about. */
  fun arrived(tab: Tab, download: WPEDownload): Boolean {
    val key = tab.id to (download.requestedUrl ?: return false).toString()
    val queue = waiting[key] ?: return false
    val wanted = queue.removeFirst()
    if (queue.isEmpty()) waiting.remove(key)
    wanted.giveUp?.let(handler::removeCallbacks)
    wanted.giveUp = null
    val answer = if (download.hasFailed()) JSONObject(PrivacyNative.fileFailed(wanted.id, wanted.stopped)) else null
    when (answer?.optString("next")) {
      "http" -> ask(wanted, PrivacyNative.fileAgain(wanted.id))
      "ask" -> {
        val row = browser.downloads.refused(download, tab.private, tab.tor, "${Downloads.NOT_SECURE} to ${answer.optString("host")}", tab.recorded)
        browser.ask(Browser.Question(answer.optString("title"), answer.optString("text"), "Download", "Cancel",
          closed = { gone -> (gone === tab).also { if (it) PrivacyNative.fileDone(wanted.id) } }) { yes ->
          if (!yes || tab.page == null) return@Question PrivacyNative.fileDone(wanted.id)
          PrivacyNative.fileAllow(wanted.id)
          browser.downloads.items.remove(row)
          ask(wanted, PrivacyNative.fileAgain(wanted.id))
        })
      }
      else -> {
        PrivacyNative.fileDone(wanted.id)
        return false
      }
    }
    download.cancel()
    return true
  }

  /** The tab closed, and its engine page with what it had asked for. */
  fun closed(tab: Tab) {
    for (key in waiting.keys.filter { it.first == tab.id }) waiting.remove(key)?.forEach {
      it.giveUp?.let(handler::removeCallbacks)
      PrivacyNative.fileDone(it.id)
    }
  }

  private companion object {
    /** As long as pages' https gets where http may follow. */
    const val HTTPS_ANSWER_MS = 3000L
  }
}
