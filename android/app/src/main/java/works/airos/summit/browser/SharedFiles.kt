package works.airos.summit.browser

import android.content.ContentProvider
import android.content.ContentValues
import android.content.Context
import android.database.MatrixCursor
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import android.system.Os
import android.system.OsConstants
import java.io.FileInputStream
import java.io.FileNotFoundException
import java.io.FileOutputStream
import java.util.UUID

/**
 * Files for the app they are shared with or pasted in, from memory: a private page's are not written to storage. The
 * last ones shared and the last one copied are kept until the next, or until Summit ends.
 */
class SharedFiles : ContentProvider() {
  /** [content] is a file in memory, and belongs to the provider once offered. */
  class File(val name: String, val type: String, val content: ParcelFileDescriptor) {
    val size: Long get() = content.statSize
  }

  override fun onCreate() = true
  override fun getType(uri: Uri) = find(uri)?.type
  override fun insert(uri: Uri, values: ContentValues?): Uri? = null
  override fun update(uri: Uri, values: ContentValues?, selection: String?, args: Array<String>?) = 0
  override fun delete(uri: Uri, selection: String?, args: Array<String>?) = 0

  override fun query(uri: Uri, projection: Array<String>?, selection: String?, args: Array<String>?, order: String?): MatrixCursor {
    val columns = projection ?: arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE)
    val cursor = MatrixCursor(columns)
    synchronized(lock) {
      find(uri)?.let { found ->
        cursor.addRow(columns.map {
          when (it) {
            OpenableColumns.DISPLAY_NAME -> found.name
            OpenableColumns.SIZE -> found.size
            else -> null
          }
        })
      }
    }
    return cursor
  }

  override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor {
    if (mode != "r") throw FileNotFoundException()
    // A copy for each reader: with the same open file they would share the place they read at.
    val copy = Os.memfd_create("shared", 0)
    try {
      synchronized(lock) {
        val found = find(uri) ?: throw FileNotFoundException()
        val from = FileInputStream(found.content.fileDescriptor).channel
        val to = FileOutputStream(copy).channel
        var done = 0L
        while (done < found.size) {
          val n = from.transferTo(done, found.size - done, to)
          if (n <= 0) throw FileNotFoundException()
          done += n
        }
      }
      Os.lseek(copy, 0, OsConstants.SEEK_SET)
      return ParcelFileDescriptor.dup(copy)
    } finally {
      Os.close(copy)
    }
  }

  companion object {
    private val lock = Any()
    private var offered = mapOf<Uri, File>()
    private var copied = mapOf<Uri, File>()

    private fun find(uri: Uri): File? = synchronized(lock) { offered[uri] ?: copied[uri] }

    fun typeOf(uri: Uri) = find(uri)?.type ?: "*/*"

    private fun addressed(context: Context, files: List<File>) = files.associateBy { file ->
      Uri.Builder().scheme("content").authority("${context.packageName}.captures").appendPath(UUID.randomUUID().toString())
        .appendPath(file.name).build()
    }

    fun offer(context: Context, files: List<File>): List<Uri> {
      val next = addressed(context, files)
      synchronized(lock) {
        offered.values.forEach { it.content.close() }
        offered = next
      }
      return next.keys.toList()
    }

    fun offer(context: Context, name: String, type: String, bytes: ByteArray) = offer(context, listOf(inMemory(name, type, bytes))).single()

    /** For the clipboard: what is shared later doesn't take its place. */
    fun offerClip(context: Context, name: String, type: String, bytes: ByteArray): Uri {
      val next = addressed(context, listOf(inMemory(name, type, bytes)))
      synchronized(lock) {
        copied.values.forEach { it.content.close() }
        copied = next
      }
      return next.keys.single()
    }

    private fun inMemory(name: String, type: String, bytes: ByteArray): File {
      val memory = Os.memfd_create("shared", 0)
      try {
        FileOutputStream(memory).write(bytes)
        return File(name, type, ParcelFileDescriptor.dup(memory))
      } finally {
        Os.close(memory)
      }
    }
  }
}
