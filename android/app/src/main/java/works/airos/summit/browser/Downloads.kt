package works.airos.summit.browser

import android.content.ContentValues
import android.content.Context
import android.os.Environment
import android.provider.MediaStore
import android.util.Log
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.wpewebkit.wpeview.WPEDownload
import java.io.File

/**
 * Downloads go to the app's cache while they run, then into the shared
 * Downloads collection (MediaStore), where the Files app and other apps find
 * them. No storage permission is needed for that on Android 10 and later.
 */
class Downloads(private val context: Context) {
  class Item(val name: String, val url: String) {
    var received by mutableStateOf(0L)
    var total by mutableStateOf(0L)
    var state by mutableStateOf("active") // active, done, failed
    /** A page's download: its number for chrome.downloads (0 for extensions' own), and what it reports there. */
    var id = 0L
    internal var download: WPEDownload? = null
    internal var private = false
    var finalUrl = ""
    var mimeType = ""
    /** The file in the shared Downloads (where it will be, while it downloads into the cache). */
    var path = ""
    var error = ""
    var cancelled = false
  }

  val items = mutableStateListOf<Item>()
  private var nextId = 1L

  /**
   * chrome.downloads hears of pages' downloads (not private tabs'): "started", "progress" and "finished"
   * (Extensions.pageDownload). Set by the extensions.
   */
  var onPageDownload: ((event: String, item: Item) -> Unit)? = null
  /** Whether to tell the person of downloads with toasts: false while an extension asked (downloads.setUiOptions). */
  var showToasts: () -> Boolean = { true }

  private fun toast(text: String) {
    if (showToasts()) Toast.makeText(context, text, Toast.LENGTH_SHORT).show()
  }

  /** How a page's download goes, for the person (Browser's message bar, Open once done); a toast without one. */
  var onMessage: ((item: Item, text: String) -> Unit)? = null

  private fun tell(item: Item, text: String) {
    if (!showToasts()) return
    onMessage?.invoke(item, text) ?: toast(text)
  }

  private fun report(event: String, item: Item) {
    onPageDownload?.invoke(event, item)
  }

  /**
   * Asks the person before opening a risky file (#436), naming the site it came from: Browser.ask, set by Browser.
   */
  var confirmOpen: (name: String, site: String, open: () -> Unit) -> Unit = { _, _, open -> open() }

  /** Where a file came from (the address it was downloaded from), for the shared Downloads and the open question. */
  private val origins = HashMap<String, String>()

  fun start(download: WPEDownload, private: Boolean = false, tor: Boolean = false, referrer: String = "") {
    val name = safeName(download.suggestedFileName.ifBlank { download.url.lastPathSegment ?: "download" })
    val dir = File(Profiles.cache(context), "downloads").apply { mkdirs() }
    val partial = File(dir, "${System.nanoTime()}-$name")
    val item = Item(name, (download.requestedUrl ?: download.url).toString())
    item.id = nextId++
    item.download = download
    item.private = private
    item.finalUrl = download.url.toString()
    item.mimeType = download.mimeType
    item.total = download.contentLength.coerceAtLeast(0)
    // Where it will be: the shared Downloads (MediaStore may give it another name if this one is taken).
    val nominal = File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), name).path
    item.path = nominal
    items.add(0, item)
    // In the bar its end replaces: a toast stayed over that bar for a quick download.
    tell(item, "Downloading $name…")
    report("started", item)
    var lastReport = 0L
    download.start(partial, object : WPEDownload.Listener {
      override fun onProgress(download: WPEDownload, receivedBytes: Long, totalBytes: Long) {
        item.received = receivedBytes
        item.total = totalBytes
        // chrome.downloads.onChanged needs no more than a few a second.
        val now = android.os.SystemClock.uptimeMillis()
        if (now - lastReport >= 500) {
          lastReport = now
          report("progress", item)
        }
      }

      override fun onFinished(download: WPEDownload) {
        item.download = null
        // The engine ends a download whose connection broke early as finished, and the piece was saved as the file
        // (200 KB of a 5 MB one). A file well short of the length the server gave failed: a compressed response can
        // come out a little shorter than that length, hence the margin.
        val length = partial.length()
        if (item.total > 0 && length + item.total / 100 < item.total) {
          item.state = "failed"
          item.error = "NETWORK_FAILED"
          partial.delete()
          Log.w("Summit", "a download ended early: $length of ${item.total} bytes")
          tell(item, "Could not download $name: the connection ended early")
          report("finished", item)
          return
        }
        // Where it came from (#436), for apps that show it (the Downloads collection's DOWNLOAD_URI and REFERER_URI);
        // never for private tabs, and not when Settings › Downloads turns it off.
        val record = !private && works.airos.summit.core.SummitCore.flag("recordDownloadOrigin")
        val uri = publishUri(partial, name, download.mimeType,
          if (record) download.url.toString() else null, if (record) referrer else null)
        item.state = if (uri != null) "done" else "failed"
        if (uri != null) {
          item.path = sharedPath(uri) ?: nominal
          // downloads.open() and show() of this file use the shared copy.
          published[item.path] = uri
          if (!private) origins[item.path] = item.finalUrl
        } else item.error = "FILE_FAILED"
        partial.delete()
        item.received = maxOf(item.received, item.total)
        // A Tor tab's file (#357): the app that opens it connects outside Tor if it loads anything.
        tell(item, if (item.state != "done") "Could not save $name"
          else if (tor) "Downloaded $name. An app that opens it may connect outside Tor." else "Downloaded $name")
        report("finished", item)
      }

      override fun onFailed(download: WPEDownload, errorCode: Int, description: String) {
        item.download = null
        item.state = "failed"
        item.cancelled = item.cancelled || errorCode == WPEDownload.ERROR_CANCELLED
        item.error = description
        partial.delete()
        Log.w("Summit", "a download failed: $description")
        if (!item.cancelled) tell(item, "Could not download $name")
        report("finished", item)
      }
    })
  }

  /** downloads.cancel() of a page's download (the engine's 'wxdc'); false when it is not running. */
  fun cancel(id: Long): Boolean {
    val item = items.firstOrNull { it.id == id } ?: return false
    val download = item.download ?: return false
    item.cancelled = true
    download.cancel()
    return true
  }

  /** The file's path in the shared storage (MediaStore's DATA, which the app can read for its own files), or null. */
  private fun sharedPath(uri: android.net.Uri): String? = runCatching {
    @Suppress("DEPRECATION")
    context.contentResolver.query(uri, arrayOf(MediaStore.MediaColumns.DATA), null, null, null)?.use {
      if (it.moveToFirst()) it.getString(0) else null
    }
  }.getOrNull()?.takeIf { it.isNotEmpty() }

  /** Forgets the finished downloads (browsingData's "downloads"); those still running stay. */
  fun clearFinished() {
    items.removeAll { it.state != "active" }
  }

  /** Files extensions downloaded (chrome.downloads), by path, as published to the shared Downloads. */
  private val published = HashMap<String, android.net.Uri>()

  /**
   * A file an extension downloaded (into the engine's extension downloads directory): also put in the shared
   * Downloads, as pages' downloads are, and listed here. Its URI, or null if it could not be saved.
   */
  fun publishExtensionDownload(file: File): android.net.Uri? {
    published[file.path]?.let { return it }
    if (!file.isFile) return null
    val uri = publishUri(file, file.name, mimeTypeOf(file)) ?: return null
    published[file.path] = uri
    items.add(0, Item(file.name, "").apply { received = file.length(); total = received; state = "done"; path = file.path })
    toast("Downloaded ${file.name}")
    return uri
  }

  /** downloads.open(): the file in the app that handles its type; a risky one only once the person agrees (#436). */
  fun open(file: File) {
    if (works.airos.summit.core.SummitCore.riskyToOpen(file.name)) {
      val from = origins[file.path]?.let { android.net.Uri.parse(it).host }.orEmpty()
      confirmOpen(file.name, from) { openNow(file) }
      return
    }
    openNow(file)
  }

  private fun openNow(file: File) {
    val uri = publishExtensionDownload(file) ?: return
    val intent = android.content.Intent(android.content.Intent.ACTION_VIEW).setDataAndType(uri, mimeTypeOf(file))
      .addFlags(android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION or android.content.Intent.FLAG_ACTIVITY_NEW_TASK)
    runCatching { context.startActivity(intent) }.onFailure {
      Toast.makeText(context, "No app opens ${file.name}", Toast.LENGTH_SHORT).show()
    }
  }

  /** downloads.show() and showDefaultFolder(): Android has no folders to show; the system's Downloads instead. */
  fun showAll() {
    runCatching {
      context.startActivity(android.content.Intent(android.app.DownloadManager.ACTION_VIEW_DOWNLOADS)
        .addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK))
    }
  }

  fun mimeTypeOf(file: File) =
    java.net.URLConnection.guessContentTypeFromName(file.name) ?: "application/octet-stream"

  private fun publishUri(file: File, name: String, mimeType: String, from: String? = null, referrer: String? = null): android.net.Uri? = runCatching {
    val values = ContentValues().apply {
      if (from != null && from.startsWith("http")) put(MediaStore.Downloads.DOWNLOAD_URI, from)
      if (referrer != null && referrer.startsWith("http")) put(MediaStore.Downloads.REFERER_URI, referrer)
      put(MediaStore.Downloads.DISPLAY_NAME, name)
      put(MediaStore.Downloads.MIME_TYPE, mimeType.ifBlank { "application/octet-stream" })
      put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS)
      put(MediaStore.Downloads.IS_PENDING, 1)
    }
    val resolver = context.contentResolver
    val uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values) ?: return null
    try {
      val written = requireNotNull(resolver.openOutputStream(uri)).use { out -> file.inputStream().use { it.copyTo(out) } }
      check(written == file.length())
      values.clear()
      values.put(MediaStore.Downloads.IS_PENDING, 0)
      check(resolver.update(uri, values, null, null) == 1)
      uri
    } catch (error: Exception) {
      resolver.delete(uri, null, null)
      throw error
    }
  }.getOrElse {
    Log.w("Summit", "saving download $name: $it")
    null
  }

  /**
   * A downloaded file's name (#436), as on air/OS and Linux: no bidi controls (which can make "exe.fdp" read as
   * "pdf.exe"), no folder separators or characters Android's storage refuses, no leading dots (hidden files) and no
   * trailing dots or spaces.
   */
  private fun safeName(name: String) = name.replace(Regex("[\\u200e\\u200f\\u202a-\\u202e\\u2066-\\u2069\\u061c]"), "")
    .replace(Regex("[/\\\\:*?\"<>|\\u0000-\\u001f]"), "_").trim('.', ' ').take(200).trimEnd('.', ' ').ifEmpty { "download" }
}
