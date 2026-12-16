package works.airos.summit.browser

import android.content.Context
import java.io.File
import java.net.URL
import java.security.MessageDigest
import javax.net.ssl.HttpsURLConnection
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import org.json.JSONObject
import works.airos.summit.core.SummitCore

/** Only the pinned registry compiled into Summit supplies a digest, size and URL.
 * Automatic requests can read verified files but have no path to a download. */
internal class TranslationFiles(private val context: Context) {
  val directory = Profiles.noBackup(context).resolve("translation")
  private val cache = directory.resolve("models")
  private val writing = Mutex()
  private var installed = false
  private fun asset(name: String) = context.assets.open("translation/$name").bufferedReader().use { it.readText() }
  val registry by lazy { asset("models.json") }
  val controller by lazy { asset("document.js") }
  val service by lazy { asset("service.js") }

  class Model(val hash: String, val size: Long, val url: String)
  fun files(plan: JSONObject): List<Model> {
    val files = plan.getJSONObject("files")
    return files.keys().asSequence().map { hash ->
      val file = files.getJSONObject(hash)
      Model(hash, file.getLong("size"), file.getString("url"))
    }.toList()
  }

  private suspend fun verified(model: Model, file: File): Boolean {
    if (file.length() != model.size) return false
    val digest = MessageDigest.getInstance("SHA-256")
    file.inputStream().use { input ->
      val buffer = ByteArray(65536)
      while (true) {
        currentCoroutineContext().ensureActive()
        val count = input.read(buffer)
        if (count < 0) break
        digest.update(buffer, 0, count)
      }
    }
    return digest.digest().joinToString("") { "%02x".format(it) } == model.hash
  }

  private suspend fun download(model: Model, target: File) {
    val temporary = File.createTempFile("download-", ".part", cache)
    val connection = URL(model.url).openConnection(java.net.Proxy.NO_PROXY) as HttpsURLConnection
    try {
      connection.instanceFollowRedirects = false
      connection.connectTimeout = 15000
      connection.readTimeout = 30000
      connection.useCaches = false
      connection.setRequestProperty("User-Agent", SummitCore.backgroundUserAgent())
      check(connection.responseCode == 200)
      connection.inputStream.use { input ->
        temporary.outputStream().use { output ->
          var written = 0L
          val buffer = ByteArray(65536)
          while (true) {
            currentCoroutineContext().ensureActive()
            val count = input.read(buffer)
            if (count < 0) break
            written += count
            check(written <= model.size)
            output.write(buffer, 0, count)
          }
        }
      }
      check(verified(model, temporary) && temporary.renameTo(target))
    } finally {
      connection.disconnect()
      temporary.delete()
    }
  }

  suspend fun prepare(models: List<Model>, approvedBytes: Long = 0L) = withContext(Dispatchers.IO) {
    writing.withLock {
      val missing = models.filterNot { verified(it, cache.resolve(it.hash)) }
      val required = missing.sumOf { it.size }
      // Ask again if a file disappeared or failed verification after the offer.
      if (required > approvedBytes) throw NeedsDownload(required)
      if (!installed) {
        cache.mkdirs()
        cache.listFiles { file -> file.name.endsWith(".part") }?.forEach { it.delete() }
        val worker = directory.resolve("bergamot")
        worker.mkdirs()
        for (name in listOf("translator-worker.js", "bergamot-translator-worker.js", "bergamot-translator-worker.wasm")) {
          context.assets.open("translation/bergamot/$name").use { input ->
            worker.resolve(name).outputStream().use { input.copyTo(it) }
          }
        }
        installed = true
      }
      for (model in missing) {
        currentCoroutineContext().ensureActive()
        download(model, cache.resolve(model.hash))
      }
      service
    }
  }

  class NeedsDownload(val bytes: Long) : Exception()
}
