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
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.wpewebkit.wpeview.WPEDownload
import java.io.File

/** DownloadsJni.cpp: the list kept with the profile (core/DownloadHistory.h, as on the desktops). */
object DownloadsNative {
  init { System.loadLibrary("summit") }

  @JvmStatic external fun load(file: String): ByteArray?
  @JvmStatic external fun save(file: String, list: ByteArray): Boolean
}

/**
 * Downloads go to the app's cache while they run, then into the shared
 * Downloads collection (MediaStore), where the Files app and other apps find
 * them. No storage permission is needed for that on Android 10 and later.
 */
class Downloads(private val context: Context) {
  companion object {
    /** The files in the cache of downloads that run, in every profile. */
    internal fun pieces(cache: File): List<File> =
      (File(cache, "Profiles").listFiles().orEmpty().toList() + cache)
        .flatMap { File(it, "downloads").listFiles().orEmpty().toList() }

    /** As many as the desktops' lists keep. */
    private const val KEPT = 100
    internal const val NOT_SECURE = "No secure connection"
  }

  class Item(val name: String, val url: String, val private: Boolean = false, val tor: Boolean = false) {
    fun visibleIn(privateTab: Boolean, privateLocked: Boolean) = private == privateTab && !(private && privateLocked)

    val progress: Float?
      get() = if (total > 0) (received.toFloat() / total).coerceIn(0f, 1f) else null
    var saving by mutableStateOf(false)
    var received by mutableStateOf(0L)
    var total by mutableStateOf(0L)
    var state by mutableStateOf("active") // active, done, failed
    /** A page's download: its number for chrome.downloads (0 for extensions' own), and what it reports there. */
    var id = 0L
    internal var download: WPEDownload? = null
    var finalUrl = ""
    var mimeType = ""
    /** The file in the shared Downloads (where it will be, while it downloads into the cache). */
    var path = ""
    internal var savedAs = ""
    // MediaStore may rename a file on collision, even adding a suffix after its extension.
    val displayName get() = if (state == "done" && id != 0L) File(path).name else name
    var error = ""
    /** Why it failed, for the person, where Summit knows. */
    var why = ""
    var cancelled = false
    /** Broken off or cancelled, and its address can be asked for again. */
    val mayRetry get() = state == "failed" && (url.startsWith("https://") || url.startsWith("http://"))
    /** The last tab of its kind closed while it ran: it leaves the list, without a word, when it ends. */
    internal var leaves = false
    /** Kept with the profile until the list is cleared: nothing of private or Tor tabs or a visit off the record. */
    internal var recorded = false
    /** Of an earlier run of Summit. */
    var earlier = false
    /** The file is no longer where it was saved. */
    var missing by mutableStateOf(false)
    internal var started = 0L
    internal var finished = 0L
  }

  val items = mutableStateListOf<Item>()

  private val listFile get() = File(Profiles.directory(context), "downloads.json")

  /** The downloads of earlier runs (#950). One that ran when Summit ended cannot be continued by the engine. */
  private fun load() {
    val list = runCatching { org.json.JSONArray(String(DownloadsNative.load(listFile.path) ?: return)) }.getOrNull() ?: return
    for (i in 0 until minOf(list.length(), KEPT)) {
      val record = list.getJSONObject(i)
      val item = Item(record.optString("name").ifEmpty { File(record.optString("path")).name }, record.optString("url"))
      item.recorded = true
      item.earlier = true
      item.path = record.optString("path")
      item.finalUrl = item.url
      item.received = record.optLong("received")
      item.started = record.optLong("started")
      item.finished = record.optLong("finished")
      val state = record.optString("state")
      item.state = if (state == "done") "done" else "failed"
      item.cancelled = state == "cancelled"
      item.error = record.optString("error")
      if (state == "stopped") item.why = "Summit closed while it downloaded"
      else if (item.error.startsWith(NOT_SECURE)) item.why = item.error
      // Its number is not chrome.downloads' (0): extensions hear of this run's.
      items.add(item)
      if (item.state == "done" && item.url.isNotEmpty()) origins[item.path] = item.url
    }
    findFiles()
  }

  /** Which of the earlier files are still there. */
  fun findFiles() {
    val done = items.filter { it.earlier && it.state == "done" }
    if (done.isNotEmpty()) kotlin.concurrent.thread(name = "downloaded files") {
      val gone = done.filter { sharedUri(it.path) == null }.toSet()
      scope.launch { for (item in done) item.missing = item in gone }
    }
  }

  private val writer = java.util.concurrent.Executors.newSingleThreadExecutor()

  /** wait: the process may end next. */
  private fun save(wait: Boolean = false) {
    val list = org.json.JSONArray()
    for (item in items.filter { it.recorded }.take(KEPT)) list.put(org.json.JSONObject()
      .put("url", item.finalUrl.ifEmpty { item.url }).put("path", item.savedAs.ifEmpty { item.path }).put("name", item.displayName)
      .put("state", if (item.cancelled) "cancelled" else item.state).put("received", item.received).put("error", item.error)
      .put("started", item.started).put("finished", item.finished))
    val written = writer.submit { DownloadsNative.save(listFile.path, list.toString().toByteArray()) }
    if (wait) runCatching { written.get() }
  }

  // WPE transfers outlive their tab and the activity. Keep publication in the same process-wide owner.
  private val scope = CoroutineScope(Dispatchers.Main.immediate)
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
    if (!showToasts() || item.leaves || (item.private && item !in items)) return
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

  fun start(download: WPEDownload, private: Boolean = false, tor: Boolean = false, referrer: String = "",
            recorded: Boolean = !private) {
    val name = safeName(download.suggestedFileName.ifBlank { download.url.lastPathSegment ?: "download" })
    val dir = File(Profiles.cache(context), "downloads").apply { mkdirs() }
    val partial = File(dir, "${System.nanoTime()}-$name")
    val item = Item(name, (download.requestedUrl ?: download.url).toString(), private, tor)
    item.id = nextId++
    item.download = download
    item.finalUrl = download.url.toString()
    item.mimeType = download.mimeType
    item.total = download.contentLength.coerceAtLeast(0)
    // Where it will be: the shared Downloads (MediaStore may give it another name if this one is taken).
    val nominal = File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), name).path
    item.path = nominal
    item.recorded = recorded
    item.started = System.currentTimeMillis() / 1000
    items.add(0, item)
    active.add(item)
    onBegan?.invoke()
    if (recorded) save()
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
        // Where it came from (#436), for apps that show it (the Downloads collection's DOWNLOAD_URI and REFERER_URI);
        // never for private tabs or a visit off the record, and not when Settings › Downloads turns it off.
        val record = recorded && works.airos.summit.core.SummitCore.flag("recordDownloadOrigin")
        val mime = download.mimeType
        item.received = partial.length()
        item.saving = true
        scope.launch {
          val (uri, path) = withContext(Dispatchers.IO) {
            val saved = publishUri(partial, name, mime,
              if (record) item.finalUrl else null, if (record) referrer else null)
            partial.delete()
            saved to saved?.let { sharedPath(it) }
          }
          item.saving = false
          active.remove(item)
          item.state = if (uri != null) "done" else "failed"
          if (uri != null) {
            item.path = path ?: nominal
            // downloads.open() and show() of this file use the shared copy.
            if (!private || item in items) published[item.path] = uri
            if (!private) origins[item.path] = item.finalUrl
          } else item.error = "FILE_FAILED"
          // A Tor tab's file (#357): the app that opens it connects outside Tor if it loads anything.
          tell(item, if (item.state != "done") "Could not save $name"
            else if (tor) "Downloaded ${item.displayName}. An app that opens it may connect outside Tor."
            else "Downloaded ${item.displayName}")
          item.finished = System.currentTimeMillis() / 1000
          if (recorded) save()
          report("finished", item)
          ended(item)
        }
      }

      override fun onFailed(download: WPEDownload, errorCode: Int, description: String) {
        item.download = null
        active.remove(item)
        item.state = "failed"
        item.cancelled = item.cancelled || errorCode == WPEDownload.ERROR_CANCELLED
        item.error = description
        partial.delete()
        Log.w("Summit", "a download failed: $description")
        if (!item.cancelled) tell(item, "Could not download $name")
        item.finished = System.currentTimeMillis() / 1000
        if (recorded) save()
        report("finished", item)
        ended(item)
      }
    })
  }

  var onBegan: (() -> Unit)? = null

  /** The downloads that are not in the shared Downloads yet, also those a private window's end took from the list. */
  fun running(): List<Item> = active

  private val active = ArrayList<Item>()

  /** A file that did not come, as nothing may be asked for over http: a row that says why. */
  fun refused(download: WPEDownload, private: Boolean, tor: Boolean, why: String, recorded: Boolean = !private): Item {
    val name = safeName(download.suggestedFileName.ifBlank { "download" })
    val item = Item(name, download.url.toString(), private, tor)
    item.id = nextId++
    item.state = "failed"
    item.why = why
    item.error = why
    item.recorded = recorded
    item.started = System.currentTimeMillis() / 1000
    items.add(0, item)
    if (recorded) save()
    return item
  }

  /** Cancel from the pane or downloads.cancel(). A transfer already being published cannot be stopped. */
  fun cancel(id: Long): Boolean {
    val item = items.firstOrNull { it.id == id } ?: return false
    val download = item.download ?: return false
    item.cancelled = true
    // WPEDownload.cancel detaches its listener. No onFailed callback follows.
    download.cancel()
    item.download = null
    active.remove(item)
    item.state = "failed"
    item.finished = System.currentTimeMillis() / 1000
    if (item.recorded) save()
    report("finished", item)
    ended(item)
    return true
  }

  /** The entry of a file Summit saved in the shared Downloads, or null once it is gone. */
  private fun sharedUri(path: String): android.net.Uri? = runCatching {
    @Suppress("DEPRECATION")
    context.contentResolver.query(MediaStore.Downloads.EXTERNAL_CONTENT_URI, arrayOf(MediaStore.MediaColumns._ID),
      "${MediaStore.MediaColumns.DATA} = ?", arrayOf(path), null)?.use {
      if (it.moveToFirst()) android.content.ContentUris.withAppendedId(MediaStore.Downloads.EXTERNAL_CONTENT_URI, it.getLong(0)) else null
    }
  }.getOrNull()

  /** The file's path in the shared storage (MediaStore's DATA, which the app can read for its own files), or null. */
  private fun sharedPath(uri: android.net.Uri): String? = runCatching {
    @Suppress("DEPRECATION")
    context.contentResolver.query(uri, arrayOf(MediaStore.MediaColumns.DATA), null, null, null)?.use {
      if (it.moveToFirst()) it.getString(0) else null
    }
  }.getOrNull()?.takeIf { it.isNotEmpty() }

  /**
   * Forgets the finished downloads (browsingData's "downloads"); those still running stay. The files stay too.
   * private: only the list a private tab shows, or only the other one.
   */
  fun clearFinished(private: Boolean? = null) {
    remove { private == null || it.private == private }
  }

  /** Takes finished downloads off the list. */
  fun remove(which: (Item) -> Boolean) {
    if (items.removeAll { it.state != "active" && which(it) }) save(wait = true)
  }

  /**
   * The last private tab closed, or the last Tor tab ([tor]): the downloads of that kind leave the list, and the files
   * stay. One that still runs goes on in the session it began in, and leaves when it ends.
   */
  fun kindClosed(tor: Boolean) {
    for (item in items.filter { it.private && it.tor == tor }) if (item.state == "active") item.leaves = true else forget(item)
  }

  /** Whether downloads of closed private tabs, or Tor tabs, still run. */
  fun leftRunning(tor: Boolean) = items.any { it.leaves && it.tor == tor }

  /** The last of them ended (its kind: Tor). */
  var onLeftEnded: ((tor: Boolean) -> Unit)? = null

  private fun ended(item: Item) {
    if (!item.leaves) return
    forget(item)
    // Not within the engine's report: the session may end with it.
    if (!leftRunning(item.tor)) scope.launch(Dispatchers.Main) { if (!leftRunning(item.tor)) onLeftEnded?.invoke(item.tor) }
  }

  private fun forget(item: Item) {
    items.remove(item)
    if (item.state == "done") published.remove(item.path)
  }

  /** Files extensions downloaded (chrome.downloads), by path, as published to the shared Downloads. */
  private val published = HashMap<String, android.net.Uri>()

  // Behind all properties: the kept list needs them.
  init {
    // No download runs yet: these were left when Summit was killed (#788). No list names them, private downloads
    // least of all, and none can be continued.
    val left = pieces(context.cacheDir)
    if (left.isNotEmpty()) kotlin.concurrent.thread(name = "download pieces") { left.forEach { it.delete() } }
    load()
  }

  /**
   * A file an extension downloaded (into the engine's extension downloads directory): also put in the shared
   * Downloads, as pages' downloads are, and listed here. Its URI, or null if it could not be saved.
   */
  fun publishExtensionDownload(file: File): android.net.Uri? {
    published[file.path]?.let { return it }
    if (!file.isFile) return null
    val uri = publishUri(file, file.name, mimeTypeOf(file)) ?: return null
    published[file.path] = uri
    items.add(0, Item(file.name, "").apply {
      received = file.length()
      total = received
      state = "done"
      // The engine's copy, which the extension names; the next start finds the shared one.
      path = file.path
      savedAs = sharedPath(uri).orEmpty()
      recorded = true
      started = System.currentTimeMillis() / 1000
      finished = started
    })
    save()
    toast("Downloaded ${file.name}")
    return uri
  }

  /** downloads.open(): the file in the app that handles its type; a risky one only once the person agrees (#436). */
  fun open(file: File, originalName: String = file.name) {
    if (works.airos.summit.core.SummitCore.riskyToOpen(file.name) ||
        (originalName != file.name && works.airos.summit.core.SummitCore.riskyToOpen(originalName))) {
      val from = origins[file.path]?.let { android.net.Uri.parse(it).host }.orEmpty()
      confirmOpen(file.name, from) { openNow(file, originalName) }
      return
    }
    openNow(file, originalName)
  }

  private fun openNow(file: File, originalName: String) {
    // A file of an earlier run (#950) is found by its place; it is not put there a second time.
    val uri = published[file.path] ?: sharedUri(file.path) ?: publishExtensionDownload(file)
    if (uri == null) {
      Toast.makeText(context, "${file.name} was moved or deleted", Toast.LENGTH_SHORT).show()
      findFiles()
      return
    }
    val intent = android.content.Intent(android.content.Intent.ACTION_VIEW).setDataAndType(uri, mimeTypeOf(File(originalName)))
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
    }.onFailure {
      Toast.makeText(context, "No app can show Android Downloads", Toast.LENGTH_SHORT).show()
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
