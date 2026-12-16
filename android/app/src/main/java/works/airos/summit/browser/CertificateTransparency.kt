package works.airos.summit.browser

import android.content.Context
import android.util.Log
import java.io.File

/** Give the network process the paths of the log list and the effective trust store (#408). */
object CertificateTransparency {
  private val paths = mutableMapOf<String, String>()

  // Check the files against the actual assets once per process, even if a backup
  // restored older files under an unchanged package version.
  @Synchronized
  private fun copy(context: Context, source: String, name: String): String {
    paths[source]?.let { return it }
    val app = context.applicationContext
    val file = File(app.filesDir, name)
    val temporary = File(app.filesDir, "$name.new")
    return try {
      val contents = app.assets.open("ct/$source").use { it.readBytes() }
      check(contents.isNotEmpty())
      if (!file.isFile || file.length() != contents.size.toLong() || !contents.contentEquals(file.readBytes())) {
        temporary.writeBytes(contents)
        check(temporary.renameTo(file)) { "rename failed" }
      }
      file.absolutePath.also { paths[source] = it }
    } catch (failure: Exception) {
      temporary.delete()
      Log.w("Summit", "Could not install certificate policy $source", failure)
      ""
    }
  }

  fun logListFile(context: Context) = copy(context, "logs.cnf", "ct-logs.cnf")
  // NetworkProcessService writes this before the engine starts.
  fun rootFile(context: Context) = File(context.cacheDir, "tls-anchors.pem").absolutePath
}
