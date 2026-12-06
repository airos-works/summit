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
 * tab's uploads must not outlive it), the rest when Summit starts, and any
 * older than a day.
 */
object Uploads {
  private const val KEEP_MS = 24 * 60 * 60 * 1000L

  private fun root(context: Context) = File(context.cacheDir, "uploads")

  /** Copies the documents for the tab with id owner (0: not for a tab, such as an extension package to install). */
  fun copy(context: Context, uris: List<Uri>, owner: Long = 0): List<String> {
    root(context).listFiles()?.forEach { it.listFiles()?.forEach { copy ->
      if (System.currentTimeMillis() - copy.lastModified() > KEEP_MS) copy.deleteRecursively()
    } }
    val dir = File(root(context), owner.toString()).apply { mkdirs() }
    return uris.mapNotNull { uri ->
      runCatching {
        val name = displayName(context, uri).replace(Regex("[/\\\\:*?\"<>|]"), "_").ifBlank { "upload" }
        val target = File(File(dir, System.nanoTime().toString()).apply { mkdirs() }, name)
        context.contentResolver.openInputStream(uri)!!.use { input -> target.outputStream().use { input.copyTo(it) } }
        target.absolutePath
      }.onFailure { Log.w("Summit", "upload $uri: $it") }.getOrNull()
    }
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
