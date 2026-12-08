package works.airos.summit.extensions

import android.app.Activity
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.graphics.PixelFormat
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.ImageReader
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import java.nio.ByteBuffer

class ScreenProjectionService : Service() {
  var selection = ""
    private set
  private var projection: MediaProjection? = null
  private var display: VirtualDisplay? = null
  private var reader: ImageReader? = null
  private var width = 0
  private var height = 0
  private var stopped = false
  private val handler = Handler(Looper.getMainLooper())
  private val callback = object : MediaProjection.Callback() {
    override fun onStop() { stopSharing() }
    override fun onCapturedContentResize(w: Int, h: Int) {
      if (w > 0 && h > 0 && (w != width || h != height)) resize(w, h)
    }
  }

  override fun onBind(intent: Intent?): IBinder? = null

  override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
    if (intent?.action == "stop") {
      if (intent.getStringExtra("selection") == selection) stopSharing()
      return START_NOT_STICKY
    }
    if (selection.isNotEmpty()) return START_NOT_STICKY
    selection = intent?.getStringExtra("selection").orEmpty()
    val data = intent?.getParcelableExtra("consent", Intent::class.java)
    if (selection.isEmpty() || !ScreenProjection.expecting(selection) || data == null) {
      stopSelf()
      return START_NOT_STICKY
    }
    try {
      val manager = getSystemService(NotificationManager::class.java)
      manager.createNotificationChannel(NotificationChannel("screen-sharing", "Screen sharing", NotificationManager.IMPORTANCE_LOW))
      val stop = PendingIntent.getService(this, 0, Intent(this, ScreenProjectionService::class.java)
        .setAction("stop").putExtra("selection", selection), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
      val notice = Notification.Builder(this, "screen-sharing").setSmallIcon(android.R.drawable.ic_menu_view)
        .setContentTitle("Summit is sharing your screen").setOngoing(true)
        .addAction(Notification.Action.Builder(null, "Stop sharing", stop).build()).build()
      startForeground(4713, notice, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION)
      projection = getSystemService(MediaProjectionManager::class.java).getMediaProjection(Activity.RESULT_OK, data)
      val session = projection ?: error("Screen selection is unavailable")
      session.registerCallback(callback, handler)
      width = intent.getIntExtra("width", 0)
      height = intent.getIntExtra("height", 0)
      check(width > 0 && height > 0)
      ScreenProjection.selected(this, width, height)
    } catch (_: RuntimeException) { stopSharing() }
    return START_NOT_STICKY
  }

  @Synchronized fun startFrames() {
    val session = projection ?: return
    if (stopped || display != null) return
    try {
      val frames = ImageReader.newInstance(width, height, PixelFormat.RGBA_8888, 2)
      reader = frames
      display = session.createVirtualDisplay("Summit screen", width, height, resources.configuration.densityDpi,
        DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, frames.surface, null, handler)
      if (display == null) stopSharing()
    } catch (_: RuntimeException) { stopSharing() }
  }

  @Synchronized private fun resize(w: Int, h: Int) {
    width = w
    height = h
    val active = display ?: return
    try {
      val old = reader
      val frames = ImageReader.newInstance(w, h, PixelFormat.RGBA_8888, 2)
      reader = frames
      try {
        active.resize(w, h, resources.configuration.densityDpi)
        active.surface = frames.surface
      } finally { old?.close() }
    } catch (_: RuntimeException) { stopSharing() }
  }

  @Synchronized fun read(target: ByteBuffer, w: Int, h: Int, stride: Int, bgra: Boolean): Int {
    if (stopped) return -1
    try {
      val image = reader?.acquireLatestImage() ?: return 0
      image.use {
        val plane = it.planes.first()
        val crop = it.cropRect
        val source = plane.buffer.duplicate()
        val offset = crop.top.toLong() * plane.rowStride + crop.left.toLong() * plane.pixelStride
        if (offset !in 0..source.remaining().toLong()) return -1
        source.position(source.position() + offset.toInt())
        return if (ScreenProjection.copyPixels(source.slice(), crop.width(), crop.height(), plane.rowStride, plane.pixelStride,
            target, w, h, stride, bgra)) 1 else -1
      }
    } catch (_: IllegalStateException) { return -1 }
  }

  @Synchronized fun stopSharing() {
    if (stopped) return
    stopped = true
    display?.release()
    display = null
    reader?.close()
    reader = null
    projection?.unregisterCallback(callback)
    projection?.stop()
    projection = null
    ScreenProjection.stopped(this)
    stopForeground(STOP_FOREGROUND_REMOVE)
    stopSelf()
  }

  override fun onDestroy() { stopSharing(); super.onDestroy() }
}
