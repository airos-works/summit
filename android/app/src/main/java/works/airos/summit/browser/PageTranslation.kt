package works.airos.summit.browser

import android.content.Context
import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlin.coroutines.resume
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeout
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WebPage
import works.airos.summit.core.SummitCore

/** One selected page can run a translator. Translation state belongs to its
 * current document, and is never included in a saved tab or sent to a site. */
internal class PageTranslation(private val context: Context, private val browser: Browser) {
  companion object {
    /** As much selected text as the translator takes at once. */
    const val MAX_SELECTED = 20000
  }

  enum class Phase { Checking, Offer, Working, Translated, Error, Original }
  class State {
    var phase by mutableStateOf(Phase.Checking)
    var message by mutableStateOf("")
    var plan: JSONObject? = null
    var bytes by mutableStateOf(0L)
    var dismissed by mutableStateOf(false)
    var confirm by mutableStateOf(false)
    var never by mutableStateOf(false)
    val site get() = plan?.optString("site").orEmpty()
    val target get() = plan?.optString("toName").orEmpty()
    val source get() = plan?.optString("fromName").orEmpty()
    fun show(next: Phase, text: String) {
      phase = next
      message = text
    }
  }

  /** Selected text and its translation (#951), in a dialog over the page (SelectionTranslationDialog). */
  class Selected(val tab: Tab, val text: String) {
    var phase by mutableStateOf(Phase.Working)
    var message by mutableStateOf("")
    var languages by mutableStateOf("")
    var bytes by mutableStateOf(0L)
  }
  var selected by mutableStateOf<Selected?>(null)
    private set
  private var selectedJob: Job? = null

  fun closeSelected() {
    selectedJob?.cancel()
    selected = null
  }

  /** On the device, as pages are. approved: the size of the language files the person agreed to download. */
  fun translateSelected(tab: Tab, text: String, approved: Long = 0L) {
    closeSelected()
    val state = Selected(tab, text.trim().take(MAX_SELECTED))
    selected = state
    selectedJob = scope.launch {
      try {
        val plan = withContext(Dispatchers.Default) {
          JSONObject(SummitCore.pageTranslation(state.text.toByteArray(), tab.url, target(tab, true), files.registry))
        }
        if (!plan.has("files")) {
          state.message = "No translation available for this text."
          state.phase = Phase.Error
          return@launch
        }
        state.languages = plan.optString("fromName") + " \u2192 " + plan.optString("toName")
        if (approved > 0) SummitCore.ownConnectionOff("translation-models").takeIf { it.isNotEmpty() }?.let {
          state.message = it
          state.phase = Phase.Error
          return@launch
        }
        val models = files.files(plan)
        files.prepare(models, privately(tab), approved)
        TranslationWorker(context) { browser.extensions.quietSessionStarted(it, privately(tab)) }.use { worker ->
          worker.start(files, models, plan.getString("specification"))
          state.message = worker.translateText(state.text)
        }
        state.phase = Phase.Translated
      } catch (missing: TranslationFiles.NeedsDownload) {
        state.bytes = missing.bytes
        state.phase = Phase.Offer
      } catch (error: Exception) {
        if (error is CancellationException && error !is TimeoutCancellationException) throw error
        state.message = "Could not translate this text."
        state.phase = Phase.Error
      }
    }
  }

  private val files = TranslationFiles(context)
  private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
  private val world = "summit-translation"
  private var owner: Tab? = null
  private var job: Job? = null
  private var background = false

  fun eligible(tab: Tab) = !tab.tor && !tab.extensionPage && !tab.loading && !tab.crashed && tab.live &&
    tab.progress == 100 && !(tab.private && browser.privateLocked) && !tab.awaitingResponse && !browser.askingOffTheRecord(tab) &&
    (tab.url.startsWith("http://") || tab.url.startsWith("https://"))

  private fun privately(tab: Tab) = tab.private || tab.visit != null

  private fun target(tab: Tab, manual: Boolean) = SummitCore.translationTarget(
    context.resources.configuration.locales[0].toLanguageTag(), tab.private, manual)

  fun invalidate(tab: Tab) {
    if (owner === tab) cancel()
    tab.translation = null
  }

  private fun cancel() {
    job?.cancel()
    job = null
    owner = null
  }

  fun pause() {
    val tab = owner ?: return
    cancel()
    val state = tab.translation ?: return
    if (state.phase == Phase.Working || state.phase == Phase.Checking) {
      restore(tab)
      tab.translation = null
    }
  }

  fun background(hidden: Boolean) {
    background = hidden
    if (hidden) pause()
  }

  fun selected(tab: Tab) {
    if (owner !== tab) pause()
    if (background || browser.selected !== tab || !eligible(tab) || job?.isActive == true) return
    val state = tab.translation
    if (state == null) probe(tab, false)
    else if (state.phase == Phase.Translated) run(tab, state) { page -> translate(tab, page, state, resume = true) }
  }

  private fun run(tab: Tab, state: State, action: suspend (WebPage) -> Unit) {
    val page = tab.page ?: return
    cancel()
    owner = tab
    tab.translation = state
    job = scope.launch {
      try {
        action(page)
      } catch (missing: TranslationFiles.NeedsDownload) {
        if (tab.translation !== state || tab.page !== page) return@launch
        inOwnTask(page, "globalThis.__summitTranslation?.restore()")
        state.bytes = missing.bytes
        state.show(Phase.Offer, "Download language files again?")
      } catch (error: Exception) {
        if (error is CancellationException && error !is TimeoutCancellationException) throw error
        if (tab.translation === state && tab.page === page) {
          if (state.phase != Phase.Checking) inOwnTask(page, "globalThis.__summitTranslation?.restore()")
          if (state.phase == Phase.Checking && state.message.isEmpty()) state.phase = Phase.Original
          else state.show(Phase.Error, "Could not translate this page.")
        }
      }
    }
  }

  /** Runs the statements and gives the expression's value, apart from the call that starts them. */
  private fun inOwnTask(page: WebPage, expression: String, statements: String = "", callback: WebPage.JavascriptCallback? = null) =
    page.callAsyncJavascriptInWorld(world, SummitCore.scriptInOwnTask(statements, expression), callback)

  private suspend fun evaluate(page: WebPage, expression: String, statements: String = ""): JSONObject {
    currentCoroutineContext().ensureActive()
    return withTimeout(15000) {
      val text = suspendCancellableCoroutine<String> { continuation ->
        inOwnTask(page, expression, statements) { if (continuation.isActive) continuation.resume(it) }
      }
      check(text.length <= 1000000)
      JSONObject(text)
    }
  }

  fun probe(tab: Tab, manual: Boolean) {
    if (!eligible(tab) || browser.selected !== tab) return
    val to = target(tab, manual)
    if (to.isEmpty()) return
    val state = State()
    if (manual) state.message = "Checking page language…"
    run(tab, state) { page ->
      // Retain a named world in the content manager. A popup can already
      // have its opener's registration. The controller posts no messages.
      page.addWorldScript(world, "summitTranslationWorld", "void 0") { _, reply -> reply.reply(null) }
      val script = withContext(Dispatchers.IO) { files.controller }
      val address = tab.url
      var sample = evaluate(page, "__summitTranslation.sample(16384," + JSONObject.quote(to) + ")", script)
      if (sample.optBoolean("active")) {
        evaluate(page, "__summitTranslation.restore()")
        sample = evaluate(page, "__summitTranslation.sample(16384," + JSONObject.quote(to) + ")")
      }
      if (sample.optString("url") != address || tab.url != address) {
        state.phase = Phase.Original
        return@run
      }
      val plan = withContext(Dispatchers.Default) {
        if (sample.optBoolean("declaredTarget")) JSONObject()
        else JSONObject(SummitCore.pageTranslation(sample.optString("text").toByteArray(), address, to, files.registry))
      }
      if (!plan.has("files") || (!manual && (!plan.optBoolean("allowed") || target(tab, false) != to))) {
        state.show(if (manual) Phase.Error else Phase.Original,
          if (sample.optBoolean("declaredTarget")) "Already in your language." else "No translation available for this page.")
        return@run
      }
      state.plan = plan
      state.never = plan.optBoolean("never")
      try {
        files.prepare(files.files(plan), privately(tab))
      } catch (missing: TranslationFiles.NeedsDownload) {
        state.bytes = missing.bytes
        if (manual || plan.optBoolean("offer")) {
          state.show(Phase.Offer, "Translate to ${state.target}?")
          state.confirm = manual
        } else state.phase = Phase.Original
        return@run
      }
      if (!manual && target(tab, false) != to) {
        state.phase = Phase.Original
        return@run
      }
      translate(tab, page, state)
    }
  }

  fun download(tab: Tab) {
    val state = tab.translation ?: return
    state.confirm = false
    if (state.phase != Phase.Offer || !eligible(tab) || browser.selected !== tab) return
    run(tab, state) { page -> translate(tab, page, state, download = true) }
  }

  private suspend fun translate(tab: Tab, page: WebPage, state: State, download: Boolean = false, resume: Boolean = false) {
    val plan = checkNotNull(state.plan)
    val models = files.files(plan)
    if (download) SummitCore.ownConnectionOff("translation-models").takeIf { it.isNotEmpty() }?.let { off ->
      state.show(Phase.Error, off)
      return
    }
    if (!resume) {
      state.show(Phase.Working, if (download) "Downloading language files…" else "Preparing translation…")
      if (download) files.prepare(models, privately(tab), state.bytes)
    }
    var worker: TranslationWorker? = null
    var lastWork = 0L
    var epoch = 0L
    // Batches read and not yet applied: given back to the page if this stops.
    val outstanding = ArrayList<JSONArray>()
    suspend fun read(): JSONObject = evaluate(page, "__summitTranslation.collect()").also { batch ->
      batch.optJSONArray("groups")?.takeIf { it.length() > 0 }?.let { outstanding.add(it) }
    }
    try {
      val begin = if (resume) "__summitTranslation.state()" else
        "__summitTranslation.begin(" + JSONObject.quote(plan.getString("from")) + "," + JSONObject.quote(plan.getString("to")) + ")"
      epoch = evaluate(page, begin).getLong("epoch")
      var batch = read()
      while (true) {
        check(batch.getLong("epoch") == epoch && batch.getBoolean("active"))
        val groups = batch.getJSONArray("groups")
        if (groups.length() == 0) {
          check(batch.optInt("translated") > 0)
          state.show(Phase.Translated, if (batch.optBoolean("truncated")) "Partly translated to ${state.target}" else "Translated to ${state.target}")
          if (worker != null && SystemClock.elapsedRealtime() - lastWork > 15000) {
            worker.close()
            worker = null
          }
          delay(1500)
          batch = read()
          continue
        }
        state.show(Phase.Working, "Translating…")
        if (worker == null) {
          if (resume || lastWork != 0L) files.prepare(models, privately(tab))
          worker = TranslationWorker(context) { browser.extensions.quietSessionStarted(it, privately(tab)) }
          worker.start(files, models, plan.getString("specification"))
        }
        val translator = checkNotNull(worker)
        // What is on screen comes first and each batch (at most 8 groups)
        // shows as soon as it is back; the next one is read while the
        // translator works on this one (#618).
        val (ahead, values) = coroutineScope {
          val translating = async { translator.translate(epoch, groups) }
          read() to translating.await()
        }
        evaluate(page, "__summitTranslation.apply($epoch,$values)")
        outstanding.remove(groups)
        lastWork = SystemClock.elapsedRealtime()
        batch = if ((ahead.optJSONArray("groups")?.length() ?: 0) > 0) ahead else read()
      }
    } finally {
      worker?.close()
      val ids = JSONArray()
      for (groups in outstanding) for (i in 0 until groups.length()) {
        val list = groups.getJSONObject(i).getJSONArray("ids")
        for (j in 0 until list.length()) ids.put(list.get(j))
      }
      if (ids.length() > 0) inOwnTask(page, "globalThis.__summitTranslation?.fail($epoch,$ids)")
    }
  }

  fun restore(tab: Tab) {
    if (owner === tab) cancel()
    tab.page?.let { inOwnTask(it, "globalThis.__summitTranslation?.restore()") }
    tab.translation?.apply { phase = Phase.Original; confirm = false }
  }

  fun never(tab: Tab) {
    SummitCore.neverTranslate(tab.url, true)
    SummitCore.save()
    restore(tab)
    tab.translation?.never = true
  }
}
