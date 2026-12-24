package works.airos.summit.browser

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

/** Reads selected text aloud (#951) with the voice of Android's settings. */
class Speech(private val context: Context) {
  private val handler = Handler(Looper.getMainLooper())
  private var engine: TextToSpeech? = null
  var speaking by mutableStateOf(false)
    private set

  /** offline: only with a voice on the device; the text of private and Tor tabs is not sent anywhere. */
  fun read(text: String, offline: Boolean, failed: (String) -> Unit) {
    stop()
    speaking = true
    lateinit var made: TextToSpeech
    made = TextToSpeech(context) { status -> handler.post {
      if (engine !== made) return@post
      val voice = runCatching { made.voice }.getOrNull()
      if (status != TextToSpeech.SUCCESS || voice == null) {
        stop()
        failed("This device has no voice to read aloud")
      } else if (offline && voice.isNetworkConnectionRequired) {
        stop()
        failed("The voice in Android\u2019s settings needs the internet, so private tabs do not use it")
      } else {
        val parts = text.chunked(TextToSpeech.getMaxSpeechInputLength() - 1)
        made.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
          override fun onStart(id: String) = Unit
          override fun onDone(id: String) { if (id == "${parts.size - 1}") ended() }
          @Deprecated("Android's") override fun onError(id: String) = ended()
          private fun ended() { handler.post { if (engine === made) stop() } }
        })
        parts.forEachIndexed { index, part -> made.speak(part, TextToSpeech.QUEUE_ADD, null, "$index") }
      }
    } }
    engine = made
  }

  fun stop() {
    engine?.shutdown()
    engine = null
    speaking = false
  }
}
