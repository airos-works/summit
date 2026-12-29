package works.airos.summit.browser

import android.content.Context
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.withTimeout
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WebContext
import org.wpewebkit.wpeview.WebPage
import org.wpewebkit.wpeview.WebPageClient

/** The same private Bergamot worker as desktop. Its origin is local to this view.
 * Only the service sees model buffers. Only plain text returns to the document. */
internal class TranslationWorker(context: Context, sessionStarted: (Long) -> Unit) : AutoCloseable {
  private val session = WebContext(context, false, true).also { sessionStarted(it.networkSessionHandle) }
  private val page = WebPage(session)
  private val replies = Channel<String>(1)
  private val world = "summit-translation-service"

  private suspend fun call(expression: String): JSONObject {
    page.evaluateJavascriptInWorld(world, """
      void Promise.resolve().then(() => $expression).then(
        value => window.webkit.messageHandlers.summitTranslation.postMessage(JSON.stringify(value)),
        () => window.webkit.messageHandlers.summitTranslation.postMessage('{"failed":true}'))
      """.trimIndent(), null)
    return JSONObject(withTimeout(125000) { replies.receive() }).also { check(!it.optBoolean("failed")) }
  }

  suspend fun start(files: TranslationFiles, models: List<TranslationFiles.Model>, specification: String) {
    val origin = checkNotNull(page.translationOrigin(files.directory.path, models.joinToString(" ") { it.hash }))
    page.setClient(object : WebPageClient() {
      override fun onWebProcessTerminated(page: WebPage, reason: Int) { replies.close() }
    })
    check(page.addWorldScript(world, "summitTranslation", files.service) { body, reply ->
      reply.reply("ok")
      if (body.length <= 1000000) replies.trySend(body) else replies.close()
    })
    page.loadUrl(origin + "index.html")
    check(JSONObject(withTimeout(20000) { replies.receive() }).optBoolean("ready"))
    check(call("summitTranslator.configure($specification)").optBoolean("ready"))
  }

  suspend fun translate(epoch: Long, groups: JSONArray): JSONArray {
    val result = call("summitTranslator.translate($epoch,$groups)")
    check(result.getLong("epoch") == epoch)
    return result.getJSONArray("values")
  }

  /** Plain text, line by line (#951). */
  suspend fun translateText(text: String): String = call("summitTranslator.translateText(${JSONObject.quote(text)})").getString("text")

  override fun close() {
    replies.close()
    page.destroy()
    session.destroy()
  }
}
