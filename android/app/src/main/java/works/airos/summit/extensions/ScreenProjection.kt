package works.airos.summit.extensions

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.media.projection.MediaProjectionConfig
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import java.lang.ref.WeakReference
import java.nio.ByteBuffer
import works.airos.summit.browser.Browser
import works.airos.summit.ui.MainActivity

/** Routes an extension's single-use screen selection through the Android consent activity. */
object ScreenProjection {
  private const val firstRequest = 0x4000
  private const val lastRequest = 0x7fff
  private var nextRequest = firstRequest
  private var systemRequest = 0
  private val main = Handler(Looper.getMainLooper())
  private var activity = WeakReference<MainActivity>(null)
  private var pending: String? = null
  private var dialog: AlertDialog? = null
  @Volatile private var service: ScreenProjectionService? = null

  fun attach(host: MainActivity) { activity = WeakReference(host) }

  fun detach(host: MainActivity) {
    if (activity.get() !== host) return
    dismissSystem(host)
    if (pending != null) reject()
    activity.clear()
  }

  @JvmStatic fun command(id: String, action: String, requester: String) {
    main.post {
      when (action) {
        "choose" -> choose(id, requester)
        "start" -> service?.takeIf { it.selection == id }?.startFrames()
        "close" -> {
          if (pending == id) {
            pending = null
            dialog?.dismiss()
            dialog = null
            activity.get()?.let(::dismissSystem)
          }
          service?.takeIf { it.selection == id }?.stopSharing()
        }
      }
    }
  }

  private fun choose(id: String, requester: String) {
    val host = activity.get()
    if (pending != null || systemRequest != 0 || service != null || host == null ||
        host.isFinishing || host.isDestroyed || !host.hasWindowFocus()) {
      result(id, 0, 0)
      return
    }
    pending = id
    dialog = AlertDialog.Builder(host)
      .setTitle("Share your screen?")
      .setMessage("$requester is asking to share your screen.")
      .setNegativeButton(android.R.string.cancel) { _, _ -> reject() }
      .setOnCancelListener { reject() }
      .setPositiveButton("Choose screen") { _, _ ->
        dialog = null
        val manager = host.getSystemService(MediaProjectionManager::class.java)
        val intent = if (Build.VERSION.SDK_INT >= 34)
          manager.createScreenCaptureIntent(MediaProjectionConfig.createConfigForDefaultDisplay())
        else manager.createScreenCaptureIntent()
        try {
          systemRequest = nextRequest
          nextRequest = if (nextRequest == lastRequest) firstRequest else nextRequest + 1
          Browser.get(host).leftForResult = true
          host.startActivityForResult(intent, systemRequest)
        } catch (_: RuntimeException) {
          systemRequest = 0
          Browser.get(host).leftForResult = false
          reject()
        }
      }.show()
  }

  private fun reject() {
    val id = pending
    pending = null
    dialog?.dismiss()
    dialog = null
    if (id != null) result(id, 0, 0)
  }

  private fun dismissSystem(host: MainActivity) {
    if (systemRequest == 0) return
    val code = systemRequest
    systemRequest = 0
    Browser.get(host).leftForResult = false
    host.finishActivity(code)
  }

  fun onConsent(host: MainActivity, request: Int, code: Int, data: Intent?): Boolean {
    if (systemRequest == 0 || request != systemRequest || activity.get() !== host) return false
    systemRequest = 0
    Browser.get(host).leftForResult = false
    val id = pending ?: return true
    if (code != Activity.RESULT_OK || data == null) {
      reject()
      return true
    }
    val bounds = host.windowManager.maximumWindowMetrics.bounds
    try {
      host.startForegroundService(Intent(host, ScreenProjectionService::class.java)
        .putExtra("selection", id).putExtra("consent", data)
        .putExtra("width", bounds.width()).putExtra("height", bounds.height()))
    } catch (_: RuntimeException) { reject() }
    return true
  }

  fun expecting(id: String) = pending == id

  fun selected(source: ScreenProjectionService, width: Int, height: Int) {
    if (!expecting(source.selection)) { source.stopSharing(); return }
    pending = null
    service = source
    result(source.selection, width, height)
  }

  fun stopped(source: ScreenProjectionService) {
    if (service === source) {
      service = null
      result(source.selection, 0, 0)
    } else if (pending == source.selection) reject()
  }

  /** The engine supplies the destination only while the consuming document owns the grant. */
  @JvmStatic fun read(id: String, target: ByteBuffer, width: Int, height: Int, stride: Int, bgra: Boolean): Int =
    service?.takeIf { it.selection == id }?.read(target, width, height, stride, bgra) ?: -1

  @JvmStatic external fun result(id: String, width: Int, height: Int)
  @JvmStatic external fun copyPixels(source: ByteBuffer, width: Int, height: Int, stride: Int, pixelStride: Int,
    target: ByteBuffer, targetWidth: Int, targetHeight: Int, targetStride: Int, bgra: Boolean): Boolean
}
