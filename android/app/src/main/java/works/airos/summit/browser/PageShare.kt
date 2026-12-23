package works.airos.summit.browser

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.ClipData
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.net.Uri
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.service.chooser.ChooserResult
import android.webkit.MimeTypeMap
import org.json.JSONObject

/** ShareJni.cpp: navigator.share() of the pages. */
internal object ShareNative {
  @JvmStatic external fun attach(view: Long)
  @JvmStatic external fun answer(request: Long, shared: Boolean)

  var handler: ((view: Long, request: Long, what: JSONObject, files: List<ParcelFileDescriptor>) -> Unit)? = null

  /** Called by the engine, on the main thread. */
  @JvmStatic fun request(view: Long, request: Long, what: String, files: IntArray) {
    val opened = files.map { ParcelFileDescriptor.adoptFd(it) }
    handler?.invoke(view, request, JSONObject(what), opened) ?: run {
      opened.forEach { it.close() }
      answer(request, false)
    }
  }
}

/**
 * Share buttons of websites (#816): what the page shares goes to Android's share sheet, and the page hears whether an
 * app was chosen. The engine lets a page ask only after a tap.
 */
class PageShare(private val browser: Browser, private val context: Context) {
  fun interface Sheet { fun show(chooser: Intent) }
  /** Shows the sheet over Summit, and calls [closed] when it is gone. Null without a window. */
  var sheet: Sheet? = null

  private val handler = Handler(Looper.getMainLooper())
  private var waiting = 0L
  private val action = "${context.packageName}.SHARED"

  init {
    ShareNative.handler = ::show
    context.registerReceiver(object : BroadcastReceiver() {
      override fun onReceive(context: Context, intent: Intent) {
        // Android 15 also says when Copy or another button of the sheet itself was used, and when nothing was.
        val used = Build.VERSION.SDK_INT < 35 ||
          intent.getParcelableExtra(Intent.EXTRA_CHOOSER_RESULT, ChooserResult::class.java)?.type != ChooserResult.CHOOSER_RESULT_UNKNOWN
        answer(intent.getLongExtra(REQUEST, 0), used)
      }
    }, IntentFilter(action), Context.RECEIVER_NOT_EXPORTED)
  }

  fun attach(tab: Tab) {
    tab.page?.let { ShareNative.attach(it.engineHandle) }
  }

  private fun show(view: Long, request: Long, what: JSONObject, files: List<ParcelFileDescriptor>) {
    val tab = browser.visibleTab
    val sheet = sheet
    // One at a time, and only for the page the person looks at.
    if (sheet == null || waiting != 0L || tab?.page?.engineHandle != view || (tab.private && browser.privateLocked)) {
      files.forEach { it.close() }
      return ShareNative.answer(request, false)
    }
    val names = what.getJSONArray("names")
    // Without files, those of an earlier share stay for the app that has them.
    val offered = if (files.isEmpty()) emptyList() else SharedFiles.offer(context, files.mapIndexed { i, file ->
      val name = fileName(names.getString(i))
      SharedFiles.File(name, typeOf(name), file)
    })
    val title = what.getString("title")
    val text = listOf(what.getString("text"), what.getString("url")).filter { it.isNotEmpty() }.joinToString(" ")
    val send = Intent(if (offered.size > 1) Intent.ACTION_SEND_MULTIPLE else Intent.ACTION_SEND)
      .setType(if (offered.isEmpty()) "text/plain" else commonType(offered.map { SharedFiles.typeOf(it) }))
    if (text.isNotEmpty() || offered.isEmpty()) send.putExtra(Intent.EXTRA_TEXT, text.ifEmpty { title })
    if (title.isNotEmpty()) send.putExtra(Intent.EXTRA_SUBJECT, title).putExtra(Intent.EXTRA_TITLE, title)
    if (offered.isNotEmpty()) {
      if (offered.size > 1) send.putParcelableArrayListExtra(Intent.EXTRA_STREAM, ArrayList(offered))
      else send.putExtra(Intent.EXTRA_STREAM, offered[0])
      send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
      send.clipData = ClipData.newUri(context.contentResolver, title.ifEmpty { "Files" }, offered[0]).apply {
        for (uri in offered.drop(1)) addItem(ClipData.Item(uri))
      }
    }
    // Mutable: the sheet adds what was chosen.
    val chosen = PendingIntent.getBroadcast(context, 0, Intent(action).setPackage(context.packageName).putExtra(REQUEST, request),
      PendingIntent.FLAG_MUTABLE or PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_ONE_SHOT).intentSender
    val chooser = if (Build.VERSION.SDK_INT >= 35) Intent.createChooser(send, null).putExtra(Intent.EXTRA_CHOOSER_RESULT_INTENT_SENDER, chosen)
    else Intent.createChooser(send, null, chosen)
    waiting = request
    if (runCatching { sheet.show(chooser) }.isFailure) answer(request, false)
  }

  /** The sheet is gone. That an app was chosen may be heard a moment later. */
  fun closed() {
    val request = waiting
    if (request != 0L) handler.postDelayed({ answer(request, false) }, 500)
  }

  private fun answer(request: Long, shared: Boolean) {
    if (request == 0L || request != waiting) return
    waiting = 0L
    ShareNative.answer(request, shared)
  }

  private companion object {
    const val REQUEST = "request"

    /** A name the page gave, as a plain file name. */
    fun fileName(name: String) = name.map { if (it == '/' || it == '\\' || it.isISOControl()) '-' else it }.joinToString("")
      .trimStart('.').ifBlank { "shared file" }.let { if (it.length <= 120) it else it.take(100) + it.takeLast(20) }

    fun typeOf(name: String) =
      MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substringAfterLast('.', "").lowercase()) ?: "application/octet-stream"

    fun commonType(types: List<String>) = when {
      types.distinct().size == 1 -> types[0]
      types.map { it.substringBefore('/') }.distinct().size == 1 -> types[0].substringBefore('/') + "/*"
      else -> "*/*"
    }
  }
}
