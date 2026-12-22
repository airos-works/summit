package works.airos.summit.browser

import android.content.ClipData
import android.content.ClipboardManager
import android.content.ContentProvider
import android.content.ContentValues
import android.content.Context
import android.content.Intent
import android.database.MatrixCursor
import android.graphics.Bitmap
import android.net.Uri
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import android.provider.MediaStore
import android.provider.OpenableColumns
import android.system.Os
import android.system.OsConstants
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import org.json.JSONObject
import org.wpewebkit.wpeview.WebPage
import java.io.ByteArrayOutputStream
import java.io.FileOutputStream
import java.util.UUID
import java.util.concurrent.Executors

/** CaptureJni.cpp: the scripts and rules of core/PageCapture.h. */
internal object CaptureNative {
  @JvmStatic external fun scripts(): String
  @JvmStatic external fun plan(metrics: String, scale: Double): String
  @JvmStatic external fun fileName(title: String, url: String): String
}

/**
 * Pictures of a page (#711): what is seen, or the whole page, painted by the engine without Summit's own interface;
 * then shared, copied or saved. One at a time.
 */
class PageCapture(private val browser: Browser, private val context: Context) {
  class Picture(val bitmap: Bitmap, val name: String, val private: Boolean)
  /** The page is too long: message says how much of it fits. */
  class Question(val message: String, val answer: (Boolean) -> Unit)

  var working by mutableStateOf(false)
    private set
  var question by mutableStateOf<Question?>(null)
    private set
  var picture by mutableStateOf<Picture?>(null)
    private set
  var error by mutableStateOf("")
    private set

  private val handler = Handler(Looper.getMainLooper())
  private val worker by lazy { Executors.newSingleThreadExecutor { Thread(it, "page-capture") } }
  private val scripts by lazy { JSONObject(CaptureNative.scripts()) }
  // Changes when a capture ends: answers for an earlier one are ignored.
  private var run = 0
  private var page: WebPage? = null

  fun possible(tab: Tab?) = tab != null && tab.live && !tab.crashed && !showsBlank(tab) && !working
  private fun showsBlank(tab: Tab) = tab.url.isEmpty() || tab.url == "about:blank"

  fun visible(tab: Tab) {
    val page = begin(tab) ?: return
    val mine = run
    page.captureSnapshot { bitmap -> if (mine == run) taken(tab, bitmap) }
  }

  fun full(tab: Tab) {
    val page = begin(tab) ?: return
    full = true
    val mine = run
    val until = SystemClock.uptimeMillis() + 12_000
    fun evaluate(name: String, then: (String) -> Unit) = evaluate(page, scripts.getString(name)) { value -> if (mine == run) then(value) }
    fun paint() = page.captureSnapshot(WebPage.SNAPSHOT_REGION_FULL_DOCUMENT) { bitmap -> if (mine == run) taken(tab, bitmap) }
    fun measure(first: Boolean) = evaluate("metrics") { metrics ->
      val scale = (browser.view?.scale ?: context.resources.displayMetrics.density).toDouble()
      val plan = JSONObject(CaptureNative.plan(metrics, scale))
      when {
        plan.length() == 0 -> failed()
        plan.getBoolean("scrollsInside") -> page.captureSnapshot { bitmap -> if (mine == run) taken(tab, bitmap) }
        !plan.getBoolean("tooTall") -> paint()
        // The page keeps its length whatever is cut off: no picture of it can be made.
        !first -> failed()
        else -> question = Question(plan.getString("message")) { yes ->
          question = null
          if (mine != run) return@Question
          if (!yes) end()
          // The engine paints a whole document or none: the document ends where the picture has to.
          else evaluate(page, CUT.format(plan.getInt("height") - 1)) {
            handler.postDelayed({ if (mine == run) measureAgain(mine, page, tab) }, 100)
          }
        }
      }
    }
    again = { measure(first = false) }
    fun prepare() {
      evaluate("prepare") { value ->
        if (value == "true" && SystemClock.uptimeMillis() < until) handler.postDelayed({ if (mine == run) prepare() }, 60)
        // Styles take effect with the next frame.
        else evaluate("hideFixed") { handler.postDelayed({ if (mine == run) measure(first = true) }, 100) }
      }
    }
    prepare()
  }

  // The scripts keep what they changed in their world, which lasts only while a handler is registered in it. A window a
  // page opened shares its opener's handlers and may have none: there they run in the page's own world.
  private val prepared = java.util.WeakHashMap<WebPage, Boolean>()

  private fun evaluate(page: WebPage, script: String, then: (String) -> Unit) {
    val world = scripts.getString("world")
    val own = prepared.getOrPut(page) { page.addWorldScript(world, "summitPageCapture", "void 0") { _, reply -> reply.reply(null) } }
    // The value as JSON: a string in quotes, which the core's readers do not expect.
    val answer = WebPage.JavascriptCallback { value ->
      val text = if (value?.startsWith('"') == true) JSONArray("[$value]").getString(0) else value ?: ""
      handler.post { then(text) }
    }
    if (own) page.evaluateJavascriptInWorld(world, script, answer) else page.evaluateJavascript(script, answer)
  }

  private var full = false
  private var again: () -> Unit = {}
  private fun measureAgain(mine: Int, page: WebPage, tab: Tab) {
    if (mine == run && tab.page === page) again()
  }

  /** Cancel, another tab, or the page went away. */
  fun cancel() = end()

  fun dismiss() {
    picture = null
    error = ""
  }

  private fun begin(tab: Tab): WebPage? {
    if (!possible(tab)) return null
    dismiss()
    working = true
    full = false
    page = tab.page
    return page
  }

  private fun end() {
    run++
    working = false
    question = null
    page?.takeIf { p -> browser.tabs.any { it.page === p } }?.let {
      if (full) evaluate(it, UNCUT + scripts.getString("restore")) {}
    }
    page = null
  }

  private fun failed() {
    end()
    error = "This page could not be captured."
  }

  private fun taken(tab: Tab, bitmap: Bitmap?) {
    if (bitmap == null) return failed()
    end()
    picture = Picture(bitmap, JSONArray(CaptureNative.fileName(tab.title, tab.url)).getString(0), tab.private || tab.tor)
  }

  // ---------------------------------------------------------------- what is done with it

  private fun encoded(picture: Picture, then: (ByteArray) -> Unit) = worker.execute {
    val out = ByteArrayOutputStream()
    picture.bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)
    val bytes = out.toByteArray()
    handler.post { then(bytes) }
  }

  fun share(picture: Picture, activity: Context) = encoded(picture) { bytes ->
    val uri = CaptureProvider.offer(context, picture.name, bytes)
    val send = Intent(Intent.ACTION_SEND).setType("image/png").putExtra(Intent.EXTRA_STREAM, uri)
      .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
    send.clipData = ClipData.newUri(context.contentResolver, picture.name, uri)
    runCatching { activity.startActivity(Intent.createChooser(send, null)) }
  }

  fun copy(picture: Picture) = encoded(picture) { bytes ->
    val uri = CaptureProvider.offer(context, picture.name, bytes)
    context.getSystemService(ClipboardManager::class.java)?.setPrimaryClip(ClipData.newUri(context.contentResolver, "Picture", uri))
  }

  /** To Pictures/Summit, where the gallery shows it. */
  fun save(picture: Picture, then: (Boolean) -> Unit) = worker.execute {
    val resolver = context.contentResolver
    val values = ContentValues().apply {
      put(MediaStore.Images.Media.DISPLAY_NAME, picture.name)
      put(MediaStore.Images.Media.MIME_TYPE, "image/png")
      put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/Summit")
      put(MediaStore.Images.Media.IS_PENDING, 1)
    }
    var uri: Uri? = null
    val saved = runCatching {
      uri = resolver.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values)
      resolver.openOutputStream(uri!!)!!.use { check(picture.bitmap.compress(Bitmap.CompressFormat.PNG, 100, it)) }
      check(resolver.update(uri!!, ContentValues().apply { put(MediaStore.Images.Media.IS_PENDING, 0) }, null, null) == 1)
    }.isSuccess
    if (!saved) uri?.let { runCatching { resolver.delete(it, null, null) } }
    handler.post { then(saved) }
  }

  private companion object {
    // The body ends after %d CSS pixels and clips the rest. The root needs an overflow of its own: without one it would
    // take the body's.
    const val CUT = """(() => { const s = document.createElement('style'); s.id = 'summit-capture-cut';
      s.textContent = 'html{height:auto!important;min-height:0!important;overflow:auto!important}' +
        'body{position:relative!important;box-sizing:border-box!important;height:%1${'$'}dpx!important;min-height:0!important;max-height:%1${'$'}dpx!important;margin-top:0!important;margin-bottom:0!important;overflow:clip!important}';
      document.documentElement.append(s); return true; })()"""
    const val UNCUT = "document.getElementById('summit-capture-cut')?.remove();\n"
  }
}

/**
 * The picture for the app it is shared with or pasted in, from memory: a private page's picture is not written to
 * storage. The last one is kept until the next, or until Summit ends.
 */
class CaptureProvider : ContentProvider() {
  private class Offer(val uri: Uri, val name: String, val bytes: ByteArray)

  override fun onCreate() = true
  override fun getType(uri: Uri) = "image/png"
  override fun insert(uri: Uri, values: ContentValues?): Uri? = null
  override fun update(uri: Uri, values: ContentValues?, selection: String?, args: Array<String>?) = 0
  override fun delete(uri: Uri, selection: String?, args: Array<String>?) = 0

  override fun query(uri: Uri, projection: Array<String>?, selection: String?, args: Array<String>?, order: String?): MatrixCursor {
    val columns = projection ?: arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE)
    val cursor = MatrixCursor(columns)
    offer?.takeIf { it.uri == uri }?.let { found ->
      cursor.addRow(columns.map {
        when (it) {
          OpenableColumns.DISPLAY_NAME -> found.name
          OpenableColumns.SIZE -> found.bytes.size.toLong()
          else -> null
        }
      })
    }
    return cursor
  }

  override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor {
    val found = offer?.takeIf { it.uri == uri && mode == "r" } ?: throw java.io.FileNotFoundException()
    // A file without a name, in memory: some apps want to know its size, or read it twice.
    val fd = Os.memfd_create("capture", 0)
    try {
      val out = FileOutputStream(fd)
      out.write(found.bytes)
      Os.lseek(fd, 0, OsConstants.SEEK_SET)
      return ParcelFileDescriptor.dup(fd)
    } finally {
      Os.close(fd)
    }
  }

  companion object {
    @Volatile private var offer: Offer? = null

    fun offer(context: Context, name: String, bytes: ByteArray): Uri {
      val uri = Uri.Builder().scheme("content").authority("${context.packageName}.captures").appendPath(UUID.randomUUID().toString())
        .appendPath(name).build()
      offer = Offer(uri, name, bytes)
      return uri
    }
  }
}
