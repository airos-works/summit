package works.airos.summit.browser

import android.content.Context
import android.content.Intent
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import android.speech.tts.Voice
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import works.airos.summit.core.SummitCore
import java.util.Locale

/** Reads selected text aloud (#951) with a voice for its language (#1125), or the one of Android's settings. */
class Speech(private val context: Context) {
  /** No voice speaks the text's language; offline: none that needs no internet. */
  class Missing(val language: String, val offline: Boolean, internal val text: String, internal val failed: (String) -> Unit)

  private val handler = Handler(Looper.getMainLooper())
  private var engine: TextToSpeech? = null
  /** The languages the person was told of; not kept after Summit ends. */
  private val told = mutableSetOf<String>()
  var speaking by mutableStateOf(false)
    private set
  var missing by mutableStateOf<Missing?>(null)
    private set

  /**
   * pageLanguage: what the page says, or "". offline: only with a voice on the device; the text of private and Tor tabs
   * is not sent anywhere.
   */
  fun read(text: String, pageLanguage: String, offline: Boolean, failed: (String) -> Unit) =
    speak(text, languageOf(text, pageLanguage), offline, failed)

  private fun speak(text: String, language: Locale?, offline: Boolean, failed: (String) -> Unit) {
    stop()
    speaking = true
    lateinit var made: TextToSpeech
    made = TextToSpeech(context) { status -> handler.post {
      if (engine !== made) return@post
      val usual = runCatching { made.voice }.getOrNull()
      val voice = if (status != TextToSpeech.SUCCESS || language == null || same(usual?.locale, language)) usual
        else voiceFor(made, language, offline)
      if (status == TextToSpeech.SUCCESS && voice == null && language != null) {
        stop()
        val name = language.getDisplayLanguage(Locale.ENGLISH)
        if (told.add("$name $offline")) missing = Missing(name, offline, text, failed)
        else speak(text, null, offline, failed)
      } else if (status != TextToSpeech.SUCCESS || voice == null) {
        stop()
        failed("This device has no voice to read aloud")
      } else if (offline && voice.isNetworkConnectionRequired) {
        stop()
        failed("The voice in Android\u2019s settings needs the internet, so private tabs do not use it")
      } else {
        if (voice != usual) made.voice = voice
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

  internal fun answer(question: Missing, read: Boolean) {
    if (missing !== question) return
    missing = null
    if (read) speak(question.text, null, question.offline, question.failed)
  }

  internal fun openSettings(question: Missing) {
    answer(question, false)
    for (action in listOf("com.android.settings.TTS_SETTINGS", Settings.ACTION_SETTINGS))
      if (runCatching { context.startActivity(Intent(action).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)) }.isSuccess) return
  }

  /** The page's word for it, else the detection of translation where it is sure. */
  private fun languageOf(text: String, pageLanguage: String): Locale? {
    val detected = {
      runCatching { JSONObject(SummitCore.detectLanguage(text.take(DETECTED))) }.getOrNull()?.takeIf { it.optBoolean("isReliable") }
        ?.optJSONArray("languages")?.optJSONObject(0)?.optString("language").orEmpty()
    }
    return locale(pageLanguage) ?: locale(detected())
  }

  private fun locale(tag: String) = Locale.forLanguageTag(tag.trim().replace('_', '-'))
    .takeIf { it.language.isNotEmpty() && it.language !in setOf("und", "mul", "zxx", "mis") }

  private fun same(one: Locale?, other: Locale) = one != null && code(one) == code(other)

  /** Speech engines give three letters for a language, pages two. */
  private fun code(locale: Locale) = runCatching { locale.isO3Language }.getOrDefault(locale.language)

  /** The engine's own choice for the language, else its best one that is on the device. */
  private fun voiceFor(engine: TextToSpeech, language: Locale, offline: Boolean): Voice? {
    fun fits(voice: Voice?) = voice != null && same(voice.locale, language) && !(offline && voice.isNetworkConnectionRequired) &&
      TextToSpeech.Engine.KEY_FEATURE_NOT_INSTALLED !in voice.features.orEmpty()
    return runCatching {
      // Asked for a language, an engine may fetch a voice for it: not for a private tab.
      val own = if (!offline && engine.setLanguage(language) >= TextToSpeech.LANG_AVAILABLE) engine.voice else null
      own.takeIf { fits(it) } ?: engine.voices.orEmpty().filter { fits(it) }.maxWithOrNull(compareBy({ it.locale.country == language.country },
          { !it.isNetworkConnectionRequired }, { it.quality }, { it.name }))
    }.getOrNull()
  }

  private companion object {
    /** Enough text to know a language by. */
    const val DETECTED = 20000
  }
}
