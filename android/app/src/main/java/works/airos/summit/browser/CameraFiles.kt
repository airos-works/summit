package works.airos.summit.browser

import android.content.ContentProvider
import android.content.ContentValues
import android.content.Context
import android.content.pm.PackageManager
import android.database.Cursor
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.MediaStore
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.io.File
import java.io.FileNotFoundException

/**
 * A page's file field that takes pictures or videos offers the camera (#1005). The camera app writes into a copy that
 * belongs to the tab ([Uploads]), so the picture goes only to the page and is gone when the tab closes.
 */
class PageCamera(private val browser: Browser, private val context: Context) {
  /** Asked over the page of [tab]; [done] gets what was taken or chosen, null for nothing. */
  class Question(val tab: Tab, val photo: Boolean, val video: Boolean, val front: Boolean, val files: () -> Unit, val done: (List<String>?) -> Unit)
  var question by mutableStateOf<Question?>(null)
    private set

  /** Opens a camera app for an action of MediaStore that writes to a place; false when there is none. */
  fun interface Camera { fun open(action: String, output: Uri, front: Boolean): Boolean }
  var camera: Camera? = null

  private class Taking(val question: Question, val file: File)
  private var taking: Taking? = null

  /**
   * Whether the person is asked; otherwise the field is for files only. With [capture] and one kind the camera opens at
   * once, and the question comes only when it may not be used. [front]: the camera at the person, if the app does that.
   */
  fun offer(tab: Tab, accept: List<String>, capture: Boolean, front: Boolean, files: () -> Unit, done: (List<String>?) -> Unit): Boolean {
    // What a camera app makes: JPEG and MP4.
    val types = accept.map { it.trim().lowercase() }
    val photo = types.any { it == "image/*" || it == "image/jpeg" || it == "image/jpg" }
    val video = types.any { it == "video/*" || it == "video/mp4" }
    if ((!photo && !video) || camera == null || tab !== browser.visibleTab ||
        !context.packageManager.hasSystemFeature(PackageManager.FEATURE_CAMERA_ANY)) return false
    question?.done?.invoke(null)
    question = Question(tab, photo, video, front, files, done)
    if (capture && photo != video) take(video)
    return true
  }

  fun cancel() {
    question?.done?.invoke(null)
    question = null
  }

  fun chooseFile() {
    val asked = question ?: return
    question = null
    asked.files()
  }

  /** The question stays until Android's own about the camera is answered: a refusal leaves the files. */
  fun take(video: Boolean) {
    val asked = question ?: return
    val ask = browser.systemPermissions ?: return
    ask.request(listOf(android.Manifest.permission.CAMERA)) { granted ->
      if (question !== asked) return@request
      if (!granted) return@request browser.showBarMessage(Browser.BarMessage("Summit may not use the camera. Android’s settings can allow it."))
      question = null
      val file = Uploads.place(context, asked.tab.id, if (video) "video.mp4" else "photo.jpg")
      taking = Taking(asked, file)
      val action = if (video) MediaStore.ACTION_VIDEO_CAPTURE else MediaStore.ACTION_IMAGE_CAPTURE
      if (camera?.open(action, CameraFiles.offer(context, file), asked.front) != true) {
        taken(false)
        browser.showBarMessage(Browser.BarMessage("There is no camera app"))
      }
    }
  }

  /** The camera app is closed. */
  fun taken(kept: Boolean) {
    val now = taking ?: return
    taking = null
    CameraFiles.withdraw()
    val open = now.question.tab in browser.tabs
    if (kept && open && now.file.length() > 0) return now.question.done(listOf(now.file.absolutePath))
    now.file.parentFile?.parentFile?.deleteRecursively()
    now.question.done(null)
  }
}

/** Where the camera app writes: one file at a time, and only while Summit waits for it. */
class CameraFiles : ContentProvider() {
  override fun onCreate() = true
  override fun getType(uri: Uri) = current(uri)?.let { if (it.name.endsWith(".mp4")) "video/mp4" else "image/jpeg" }
  override fun query(uri: Uri, projection: Array<String>?, selection: String?, args: Array<String>?, order: String?): Cursor? = null
  override fun insert(uri: Uri, values: ContentValues?): Uri? = null
  override fun update(uri: Uri, values: ContentValues?, selection: String?, args: Array<String>?) = 0
  override fun delete(uri: Uri, selection: String?, args: Array<String>?) = 0
  override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor =
    ParcelFileDescriptor.open(current(uri) ?: throw FileNotFoundException(), ParcelFileDescriptor.parseMode(mode))

  private fun current(uri: Uri) = offered?.takeIf { it.first == uri.lastPathSegment }?.second

  companion object {
    @Volatile private var offered: Pair<String, File>? = null

    fun offer(context: Context, file: File): Uri {
      val name = java.util.UUID.randomUUID().toString()
      offered = name to file
      return Uri.Builder().scheme("content").authority("${context.packageName}.camera").appendPath(name).build()
    }

    fun withdraw() { offered = null }
  }
}
