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
  }

  val items = mutableStateListOf<Item>()

  fun start(download: WPEDownload) {
    val name = safeName(download.suggestedFileName.ifBlank { download.url.lastPathSegment ?: "download" })
    val dir = File(context.cacheDir, "downloads").apply { mkdirs() }
    val partial = File(dir, "${System.nanoTime()}-$name")
    val item = Item(name, download.url.toString())
    items.add(0, item)
    Toast.makeText(context, "Downloading $name", Toast.LENGTH_SHORT).show()
    download.start(partial, object : WPEDownload.Listener {
      override fun onProgress(download: WPEDownload, receivedBytes: Long, totalBytes: Long) {
        item.received = receivedBytes
        item.total = totalBytes
      }

      override fun onFinished(download: WPEDownload) {
        item.state = if (publish(partial, name, download.mimeType)) "done" else "failed"
        partial.delete()
        Toast.makeText(context, if (item.state == "done") "Downloaded $name" else "Could not save $name",
          Toast.LENGTH_SHORT).show()
      }

      override fun onFailed(download: WPEDownload, errorCode: Int, description: String) {
        item.state = "failed"
        partial.delete()
        Log.w("Summit", "download of ${item.url} failed: $description")
      }
    })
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
    items.add(0, Item(file.name, "").apply { received = file.length(); total = received; state = "done" })
    Toast.makeText(context, "Downloaded ${file.name}", Toast.LENGTH_SHORT).show()
    return uri
  }

  /** downloads.open(): the file in the app that handles its type. */
  fun open(file: File) {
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

  private fun mimeTypeOf(file: File) =
    java.net.URLConnection.guessContentTypeFromName(file.name) ?: "application/octet-stream"

  private fun publish(file: File, name: String, mimeType: String): Boolean = publishUri(file, name, mimeType) != null

  private fun publishUri(file: File, name: String, mimeType: String): android.net.Uri? = runCatching {
    val values = ContentValues().apply {
      put(MediaStore.Downloads.DISPLAY_NAME, name)
      put(MediaStore.Downloads.MIME_TYPE, mimeType.ifBlank { "application/octet-stream" })
      put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS)
      put(MediaStore.Downloads.IS_PENDING, 1)
    }
    val resolver = context.contentResolver
    val uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values) ?: return null
    resolver.openOutputStream(uri)?.use { out -> file.inputStream().use { it.copyTo(out) } } ?: return null
    values.clear()
    values.put(MediaStore.Downloads.IS_PENDING, 0)
    resolver.update(uri, values, null, null)
    uri
  }.getOrElse {
    Log.w("Summit", "saving download $name: $it")
    null
  }

  private fun safeName(name: String) = name.replace(Regex("[/\\\\:*?\"<>|\\u0000-\\u001f]"), "_").take(200)
}
