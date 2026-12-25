package works.airos.summit.browser

import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import org.wpewebkit.wpeview.WebPage

/** The shared rule and words (PagesJni.cpp, core/FormResend.h). */
internal object FormResendNative {
  /** 0 refuse, 1 ask, 2 show the tab and ask. */
  @JvmStatic external fun decide(start: Int, onScreen: Boolean, questionOpen: Boolean, refused: Boolean): Int
  @JvmStatic external fun question(url: ByteArray): String
}

/**
 * A page that is the answer to a sent form is not loaded again, which sends the form a second time, without a question
 * (#912). The engine waits for the answer, so a yes sends what was sent before.
 */
class FormResends(private val browser: Browser) {
  class Question internal constructor(internal val tab: Tab, internal val url: String, internal val mainFrame: Boolean,
      internal var resend: WebPage.FormResend) {
    private val words = JSONObject(FormResendNative.question(url.encodeToByteArray()))
    val title: String = words.getString("title")
    val text: String = words.getString("text")
    val confirm: String = words.getString("confirm")
    val cancel: String = words.getString("cancel")
  }

  var question by mutableStateOf<Question?>(null)
    private set

  /** From inside the engine's decision: true keeps it. */
  internal fun holds(tab: Tab, page: WebPage, url: String, mainFrame: Boolean, resend: WebPage.FormResend): Boolean {
    // The same step once more takes the place of the one that the engine has given up.
    question?.takeIf { it.tab === tab && it.mainFrame == mainFrame && it.url == url }?.let {
      val old = it.resend
      it.resend = resend
      old.answer(false)
      return true
    }
    var answer = FormResendNative.decide(tab.loadStart, tab === browser.visibleTab, question != null, tab.formRefused)
    if (answer == SHOW_TAB_AND_ASK) {
      browser.select(tab)
      answer = if (tab === browser.visibleTab) ASK else REFUSE
    }
    if (answer == ASK) question = Question(tab, url, mainFrame, resend)
    else {
      Log.i("Summit", "a form is not sent again")
      if (mainFrame) tab.loadStart = PAGE
      resend.answer(false)
    }
    return true
  }

  fun answer(question: Question, send: Boolean) {
    if (this.question !== question) return
    this.question = null
    val tab = question.tab
    tab.formRefused = !send
    if (!send && question.mainFrame) {
      tab.loadStart = PAGE
      tab.loading = false
    }
    question.resend.answer(send)
  }

  /** The tab goes elsewhere, stops, closes or is not shown any more. */
  internal fun drop(tab: Tab) {
    question?.takeIf { it.tab === tab }?.let { answer(it, false) }
  }

  /** The tab goes to [url]: its question goes, unless this is the same step again. */
  internal fun goes(tab: Tab, url: String, method: String) {
    val asked = question ?: return
    if (asked.tab === tab && !(asked.mainFrame && method == "POST" && asked.url == url)) drop(tab)
  }

  internal fun shown(tab: Tab?) {
    question?.takeIf { it.tab !== tab }?.let { drop(it.tab) }
  }

  companion object {
    // core/FormResend.h's LoadStart.
    internal const val PAGE = 0
    internal const val PERSON = 1
    internal const val SUMMIT = 2
    private const val REFUSE = 0
    private const val ASK = 1
    private const val SHOW_TAB_AND_ASK = 2
  }
}
