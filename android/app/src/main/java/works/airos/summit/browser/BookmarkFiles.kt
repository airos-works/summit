package works.airos.summit.browser

import android.content.Context
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import works.airos.summit.core.SummitCore
import java.io.File
import java.io.IOException
import java.util.concurrent.Executors

/** BookmarkFilesJni.cpp: core/BookmarkIO.h's formats. */
internal object BookmarkFilesNative {
  @JvmStatic external fun write(): ByteArray?
  @JvmStatic external fun count(): Int
  @JvmStatic external fun read(path: ByteArray): String
  // Links of spaces, folders of pins and groups (#1363, core/PlaceLinks.h).
  @JvmStatic external fun links(request: ByteArray): ByteArray?
  @JvmStatic external fun writeSpaces(tabs: ByteArray): ByteArray?
  @JvmStatic external fun pinsIn(folder: String): String
}

/** Bookmarks to and from a file the person chooses (#823), beside the main thread. */
class BookmarkFiles(private val browser: Browser, private val context: Context) {
  var working by mutableStateOf(false)
    private set
  /** What an import did, or what went wrong. */
  var message by mutableStateOf("")
    private set
  /** Counts up when bookmarks came in. */
  var version by mutableStateOf(0)
    private set

  private val handler = Handler(Looper.getMainLooper())
  private val worker by lazy { Executors.newSingleThreadExecutor { Thread(it, "bookmark-files") } }

  fun dismiss() {
    message = ""
  }

  private fun write(to: Uri, html: () -> ByteArray): Boolean {
    val written = runCatching {
      val bytes = html()
      // "wt": a longer file that was there is cut to the new length.
      (context.contentResolver.openOutputStream(to, "wt") ?: throw IOException()).use { it.write(bytes) }
    }.isSuccess
    // The empty or half file that the system made for it.
    if (!written) runCatching { DocumentsContract.deleteDocument(context.contentResolver, to) }
    return written
  }

  /** Copy Links (#1363): what the links() of [BookmarkFilesNative] takes. */
  fun copyLinks(request: JSONObject) {
    val text = BookmarkFilesNative.links(request.toString().encodeToByteArray())?.decodeToString().orEmpty()
    if (text.isEmpty()) return browser.showBarMessage(Browser.BarMessage("There are no links to copy"))
    Clips.put(context, "Links", text)
    val count = text.lineSequence().count { it.contains("](") }
    browser.showBarMessage(Browser.BarMessage(if (count == 1) "1 link copied" else "$count links copied"))
  }

  /** Export Spaces (#1363): [tabs] are the open ones of each space. */
  fun exportSpaces(to: Uri, tabs: JSONObject) = work {
    var locked = false
    val written = write(to) {
      val file = BookmarkFilesNative.writeSpaces(tabs.toString().encodeToByteArray())!!
      locked = file[0] != 0.toByte()
      file.copyOfRange(1, file.size)
    }
    val name = nameOf(to).ifEmpty { "the file" }
    handler.post {
      working = false
      browser.toast(if (!written) "The spaces could not be saved there" else "Exported the spaces to $name" +
        if (locked) ". Locked spaces were left out." else "", Toast.LENGTH_LONG)
    }
  }

  fun export(to: Uri) = work {
    val count = BookmarkFilesNative.count()
    val written = write(to) { BookmarkFilesNative.write()!! }
    val name = nameOf(to).ifEmpty { "the file" }
    handler.post {
      working = false
      if (!written) message = "The bookmarks could not be saved there."
      else browser.toast(if (count == 1) "Exported 1 bookmark to $name" else "Exported $count bookmarks to $name", Toast.LENGTH_LONG)
    }
  }

  fun import(from: Uri) = work {
    val folder = File(context.cacheDir, "bookmark-import")
    val result = runCatching {
      folder.deleteRecursively()
      folder.mkdirs()
      // The name names the folder they go to when the file does not say which browser wrote it.
      val name = nameOf(from).replace(Regex("[/\\\\\\p{Cntrl}]"), "-").trimStart('.').take(100).ifEmpty { "file" }
      val copy = File(folder, name)
      (context.contentResolver.openInputStream(from) ?: throw IOException()).use { input ->
        copy.outputStream().use { output ->
          val buffer = ByteArray(65536)
          var size = 0L
          while (true) {
            val n = input.read(buffer)
            if (n < 0) break
            size += n
            if (size > LIMIT) throw IOException()
            output.write(buffer, 0, n)
          }
        }
      }
      JSONObject(BookmarkFilesNative.read(copy.path.encodeToByteArray()))
    }.getOrNull()
    folder.deleteRecursively()
    handler.post {
      working = false
      message = result?.optString("text")?.ifEmpty { null } ?: "The file could not be read."
      if (result?.optBoolean("changed") == true) {
        SummitCore.save()
        version++
        browser.extensions.bookmarksChanged()
      }
    }
  }

  private fun work(job: () -> Unit) {
    if (working) return
    working = true
    worker.execute(job)
  }

  private fun nameOf(uri: Uri) = runCatching {
    context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
      if (it.moveToFirst()) it.getString(0) else null
    }
  }.getOrNull() ?: ""

  private companion object {
    const val LIMIT = 256L shl 20
  }
}
