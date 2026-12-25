package works.airos.summit.browser

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import android.util.Log
import java.io.File

/**
 * Files picked for a page's file field. The engine reads files by path, and
 * documents from the picker are content: URIs, so they are copied into the
 * app's cache (which the web processes, running as the app, can read). The
 * copies are kept per tab and removed when the tab closes (#479: a private
 * tab's uploads must not outlive it), the rest when Summit starts. A page can
 * read its files for as long as it is open, so they do not go by their age.
 */
object Uploads {
  // One at a time: a folder of a cloud provider may take minutes, and must not hold up Summit's window.
  private val worker = java.util.concurrent.Executors.newSingleThreadExecutor()
  private val main = android.os.Handler(android.os.Looper.getMainLooper())

  private fun root(context: Context) = File(context.cacheDir, "uploads")

  /**
   * Copies the documents for the tab with id owner (0: not for a tab, such as an extension package to install), beside
   * the main thread. done, on it: the copies' paths, or null when any document could not be read whole.
   */
  fun copy(context: Context, uris: List<Uri>, owner: Long = 0, done: (List<String>?) -> Unit) {
    worker.execute {
      val dir = File(File(root(context), owner.toString()), System.nanoTime().toString())
      val paths = runCatching {
        uris.mapIndexed { index, uri ->
          val name = displayName(context, uri).replace(Regex("[/\\\\:*?\"<>|]"), "_").ifBlank { "upload" }
          val target = File(File(dir, "$index").apply { mkdirs() }, name)
          context.contentResolver.openInputStream(uri)!!.use { input -> target.outputStream().use { input.copyTo(it) } }
          target.absolutePath
        }
      }.onFailure {
        Log.w("Summit", "a file for an upload: ${it.javaClass.simpleName}")
        dir.deleteRecursively()
      }.getOrNull()
      main.post { done(paths) }
    }
  }

  /** A new empty file for the tab with id [owner], in a folder of its own. */
  fun place(context: Context, owner: Long, name: String): File {
    val dir = File(File(File(root(context), owner.toString()), System.nanoTime().toString()), "0").apply { mkdirs() }
    return File(dir, name)
  }

  /** The tab closed: its copies go. */
  fun release(context: Context, owner: Long) {
    File(root(context), owner.toString()).deleteRecursively()
  }

  /** At start: no page of an earlier run needs its copies. */
  fun clear(context: Context) {
    root(context).deleteRecursively()
  }

  private fun displayName(context: Context, uri: Uri): String =
    context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
      if (it.moveToFirst()) it.getString(0) else null
    } ?: uri.lastPathSegment ?: "upload"
}
