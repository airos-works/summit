package works.airos.summit.browser

import android.content.Context
import android.os.Bundle
import android.os.CancellationSignal
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import android.print.PageRange
import android.print.PrintAttributes
import android.print.PrintDocumentAdapter
import android.print.PrintDocumentInfo
import android.print.PrintManager
import kotlin.concurrent.thread

// WebKit paginates in whole CSS pixels. Fractional sizes can spill a
// sliver of the page background onto a blank final sheet. Keep margins exact.
internal fun sheetPoints(mils: Int) = kotlin.math.round(mils * 96.0 / 1000) * 0.75

/** PrintJni.cpp: a page as a PDF, and window.print() of the pages. */
internal object PrintNative {
  @JvmStatic external fun paperScript(): String
  @JvmStatic external fun paperMils(hint: String, width: Int, height: Int): IntArray?
  @JvmStatic external fun attach(): Boolean
  @JvmStatic external fun draw(view: Long, frame: Long, request: Long, width: Double, height: Double,
    top: Double, right: Double, bottom: Double, left: Double)
  @JvmStatic external fun write(document: Long, fd: Int): Boolean
  @JvmStatic external fun keep(document: Long): Long
  @JvmStatic external fun free(document: Long)

  var printHandler: ((view: Long, frame: Long) -> Unit)? = null
  private val waiting = mutableMapOf<Long, (document: Long, pages: Int) -> Unit>()
  private var requests = 0L

  /** [paper] and [margins] (left, top, right, bottom) in points; [done] gets the document, 0 when there is none. */
  fun draw(view: Long, frame: Long, paper: Pair<Double, Double>, margins: List<Double>, done: (document: Long, pages: Int) -> Unit) {
    val request = ++requests
    waiting[request] = done
    draw(view, frame, request, paper.first, paper.second, margins[1], margins[2], margins[3], margins[0])
  }

  /** Called by the engine, on the main thread. */
  @JvmStatic fun asked(view: Long, frame: Long) { printHandler?.invoke(view, frame) }

  /** Called by the engine, on the main thread. */
  @JvmStatic fun drawn(request: Long, document: Long, pages: Int) {
    waiting.remove(request)?.invoke(document, pages) ?: if (document != 0L) free(document) else Unit
  }
}

/**
 * Print, and Save as PDF (#940): Android's print dialog with the page, or one of its frames, laid out for the paper that
 * is chosen there. The document is only in memory; Android's print service keeps its copy until the job is done.
 */
class Printing(private val browser: Browser, private val context: Context) {
  private val handler = Handler(Looper.getMainLooper())
  private var open = false
  private var closedAt = 0L
  private val able by lazy {
    context.packageManager.hasSystemFeature(android.content.pm.PackageManager.FEATURE_PRINTING) && PrintNative.attach()
  }

  /** Before a page is loaded: from then on window.print() is asked for. */
  fun attach() {
    if (!able || PrintNative.printHandler != null) return
    PrintNative.printHandler = { view, frame ->
      // A page that goes on asking when the dialog is closed does not hold the person in it.
      val tab = browser.visibleTab?.takeIf { it.page?.engineHandle == view }
      if (SystemClock.uptimeMillis() - closedAt < AGAIN_MS) closedAt = SystemClock.uptimeMillis()
      else if (tab != null) handler.post { print(tab, frame) }
    }
  }

  fun offered(tab: Tab) = able && tab.live && !tab.crashed && tab.page != null

  /** Opens the dialog for the shown [tab]; [frame] 0 is the whole page. */
  fun print(tab: Tab, frame: Long = 0): Boolean {
    val activity = browser.host ?: return false
    if (open || tab !== browser.visibleTab || !offered(tab) || (tab.private && browser.privateLocked)) return false
    val manager = activity.getSystemService(PrintManager::class.java) ?: return false
    // Android shows the name in its list of jobs, also after a private tab is closed.
    val name = if (tab.private || tab.tor) "Private page" else tab.title.ifBlank { "Page" }.take(100)
    open = true
    val page = tab.page!!
    val document = tab.mediaDocument
    var pending = true
    fun present(hint: String): Boolean {
      if (!pending) return false
      pending = false
      if (tab !== browser.visibleTab || tab.page !== page || page.isDestroyed || document != tab.mediaDocument ||
        browser.host !== activity || (tab.private && browser.privateLocked)) {
        open = false
        return false
      }
      browser.leftForResult = true
      return runCatching { manager.print(name, Pages(tab, frame, name.replace(Regex("[/\\\\:\\p{Cntrl}]"), "-") + ".pdf"), attributes(hint)) }
        .onFailure {
          open = false
          browser.leftForResult = false
        }.isSuccess
    }
    // A subframe has its own rules. Never borrow the containing page's paper.
    if (frame != 0L) return present("")
    val fallback = Runnable { present("") }
    handler.postDelayed(fallback, 1500)
    page.evaluateJavascriptInWorld("summit-print", PrintNative.paperScript()) { result ->
      handler.removeCallbacks(fallback)
      present(result.orEmpty().trim('"'))
    }
    return true
  }

  /** Only suggest the initial sheet. Each onLayout uses the person's selection. */
  private fun attributes(hint: String): PrintAttributes? {
    if (hint.isEmpty()) return null
    val country = context.resources.configuration.locales[0].country
    val usual = if (country in setOf("US", "CA", "MX", "PH")) PrintAttributes.MediaSize.NA_LETTER else PrintAttributes.MediaSize.ISO_A4
    val (width, height) = PrintNative.paperMils(hint, usual.widthMils, usual.heightMils) ?: return null
    // Android rounds some ISO sheet sizes to hundredths of an inch. Use its
    // identifiers so the spooler can match the hint to the printer's sizes.
    val standard = listOf(
      PrintAttributes.MediaSize.ISO_A3, PrintAttributes.MediaSize.ISO_A4, PrintAttributes.MediaSize.ISO_A5,
      PrintAttributes.MediaSize.ISO_B4, PrintAttributes.MediaSize.ISO_B5, PrintAttributes.MediaSize.JIS_B4,
      PrintAttributes.MediaSize.JIS_B5, PrintAttributes.MediaSize.NA_LETTER, PrintAttributes.MediaSize.NA_LEGAL,
      PrintAttributes.MediaSize.NA_TABLOID
    ).find {
      kotlin.math.abs(it.widthMils - minOf(width, height)) <= 10 &&
        kotlin.math.abs(it.heightMils - maxOf(width, height)) <= 10
    }
    val size = standard ?: PrintAttributes.MediaSize("summit-page", "Page size", width, height)
    return PrintAttributes.Builder().setMediaSize(if (width > height) size.asLandscape() else size.asPortrait()).build()
  }

  private inner class Pages(private val tab: Tab, private val frame: Long, private val file: String) : PrintDocumentAdapter() {
    private var document = 0L
    private var paper: Pair<Double, Double>? = null
    private var margins = emptyList<Double>()
    private var count = 0
    private var finished = false

    override fun onLayout(old: PrintAttributes?, new: PrintAttributes, cancel: CancellationSignal, callback: LayoutResultCallback, extras: Bundle?) {
      val size = new.mediaSize ?: PrintAttributes.MediaSize.ISO_A4
      val wanted = sheetPoints(size.widthMils) to sheetPoints(size.heightMils)
      val least = new.minMargins ?: PrintAttributes.Margins.NO_MARGINS
      val around = listOf(least.leftMils, least.topMils, least.rightMils, least.bottomMils).map { maxOf(points(it), MARGIN) }
      if (document != 0L && wanted == paper && around == margins) return callback.onLayoutFinished(info(), false)
      val view = tab.page?.engineHandle ?: return callback.onLayoutFailed("This page is closed.")
      PrintNative.draw(view, frame, wanted, around) { drawn, pages ->
        if (finished || cancel.isCanceled) {
          if (drawn != 0L) PrintNative.free(drawn)
          if (!finished) callback.onLayoutCancelled()
        } else if (drawn == 0L) callback.onLayoutFailed("Summit could not prepare this page for printing.")
        else {
          drop()
          document = drawn
          paper = wanted
          margins = around
          count = pages
          callback.onLayoutFinished(info(), true)
        }
      }
    }

    private fun info() = PrintDocumentInfo.Builder(file).setContentType(PrintDocumentInfo.CONTENT_TYPE_DOCUMENT).setPageCount(count).build()

    /** All pages: Android takes those that were chosen. */
    override fun onWrite(pages: Array<out PageRange>, destination: ParcelFileDescriptor, cancel: CancellationSignal, callback: WriteResultCallback) {
      if (document == 0L) return callback.onWriteFailed("Summit could not prepare this page for printing.")
      val copy = PrintNative.keep(document)
      val fd = destination.dup().detachFd()
      thread(name = "print") {
        val written = PrintNative.write(copy, fd)
        PrintNative.free(copy)
        handler.post {
          when {
            finished -> Unit
            cancel.isCanceled -> callback.onWriteCancelled()
            written -> callback.onWriteFinished(arrayOf(PageRange.ALL_PAGES))
            else -> callback.onWriteFailed("Summit could not hand the page to Android’s print service.")
          }
        }
      }
    }

    override fun onFinish() {
      finished = true
      drop()
      open = false
      browser.leftForResult = false
      closedAt = SystemClock.uptimeMillis()
    }

    private fun drop() {
      if (document != 0L) PrintNative.free(document)
      document = 0L
    }
  }

  private fun points(mils: Int) = mils * 72.0 / 1000

  private companion object {
    /** Half an inch, as on the other platforms, unless the printer needs more. */
    const val MARGIN = 36.0
    const val AGAIN_MS = 2000L
  }
}
