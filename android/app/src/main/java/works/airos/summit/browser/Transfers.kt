package works.airos.summit.browser

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.PowerManager
import android.util.Log

/**
 * Downloads, and files a page sends, go on after the person left Summit. Android takes the network from an app that is
 * left, within seconds, and may stop its processes. An app may go on with what the person began while a foreground
 * service with a notification says so: it runs from leaving Summit until the last one is done, or until the person is
 * back. A page that sends a file in pieces has short pauses between them, hence [QUIET_MS].
 */
class Transfers(private val context: Context, private val browser: Browser) {
  companion object {
    private const val LOOK_MS = 1000L
    // How long after Summit was left a transfer may begin. Android lets an app start the service only this soon.
    private const val BEGIN_MS = 5000L
    private const val QUIET_MS = 10_000L
    private const val ASK_AFTER_MS = 2000L
    private const val ASKED = "askedForTransferNotifications"
  }

  private val handler = Handler(Looper.getMainLooper())
  private var away = false
  private var leftAt = 0L
  private var lastSeen = 0L
  private val look = Runnable { look() }

  private fun now() = android.os.SystemClock.elapsedRealtime()
  private fun downloads() = browser.downloads.running()

  fun left() {
    away = true
    leftAt = now()
    lastSeen = 0
    look()
  }

  fun returned() {
    handler.removeCallbacks(look)
    away = false
    TransferService.stop(context)
  }

  /** A download began. The first one that takes a while asks for the notification it would have; it goes on without. */
  fun began() {
    if (away) return look()
    if (allowed() || AndroidSettings.flag(context, ASKED)) return
    handler.postDelayed({
      if (away || downloads().isEmpty() || AndroidSettings.flag(context, ASKED)) return@postDelayed
      AndroidSettings.setFlag(context, ASKED, true)
      browser.requestSystemPermission("notifications")
    }, ASK_AFTER_MS)
  }

  private fun allowed() =
    context.checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS) == android.content.pm.PackageManager.PERMISSION_GRANTED

  /** From the notification. A page's upload is the page's to cancel. */
  fun cancelDownloads() = downloads().toList().forEach { browser.downloads.cancel(it.id) }

  private fun look() {
    handler.removeCallbacks(look)
    if (!away) return
    val downloads = downloads()
    val sending = browser.tabs.filter(browser::sending)
    if (downloads.isNotEmpty() || sending.isNotEmpty()) {
      lastSeen = now()
      TransferService.show(context, text(downloads, sending), downloads.singleOrNull()?.takeIf { sending.isEmpty() }?.progress,
        hidden = downloads.any { it.private } || sending.any { it.private }, mayCancel = downloads.isNotEmpty() && sending.isEmpty())
    } else if (lastSeen == 0L && now() - leftAt > BEGIN_MS) {
      return
    } else if (lastSeen != 0L && now() - lastSeen > QUIET_MS) {
      TransferService.stop(context)
      lastSeen = 0
      browser.transfersEnded()
      return
    }
    handler.postDelayed(look, LOOK_MS)
  }

  private fun text(downloads: List<Downloads.Item>, sending: List<Tab>) = when {
    downloads.isEmpty() -> if (sending.size == 1) "A page is sending a file" else "Pages are sending files"
    sending.isNotEmpty() -> "Downloading and sending files"
    downloads.size > 1 -> "Downloading ${downloads.size} files"
    downloads[0].private -> "Downloading a file"
    else -> "Downloading ${downloads[0].name}"
  }
}

class TransferService : Service() {
  companion object {
    private const val CHANNEL = "transfers"
    private const val ID = 4714
    private const val CANCEL = "cancel"
    private var running: TransferService? = null
    private var starting = false
    private var notice: Notification? = null

    fun show(context: Context, text: String, progress: Float?, hidden: Boolean, mayCancel: Boolean) {
      val manager = context.getSystemService(NotificationManager::class.java)
      manager.createNotificationChannel(NotificationChannel(CHANNEL, "Downloads and uploads", NotificationManager.IMPORTANCE_LOW))
      val built = Notification.Builder(context, CHANNEL).setContentTitle(text).setOngoing(true).setOnlyAlertOnce(true)
        .setSmallIcon(if (mayCancel) android.R.drawable.stat_sys_download else android.R.drawable.stat_sys_upload)
        .setProgress(1000, ((progress ?: 0f) * 1000).toInt(), progress == null)
        .setVisibility(if (hidden) Notification.VISIBILITY_SECRET else Notification.VISIBILITY_PRIVATE)
      context.packageManager.getLaunchIntentForPackage(context.packageName)?.let {
        built.setContentIntent(PendingIntent.getActivity(context, ID, it, PendingIntent.FLAG_IMMUTABLE))
      }
      if (mayCancel) built.addAction(Notification.Action.Builder(null, "Cancel", PendingIntent.getService(context, ID,
        Intent(context, TransferService::class.java).setAction(CANCEL), PendingIntent.FLAG_IMMUTABLE)).build())
      notice = built.build()
      running?.let {
        it.awake?.acquire(60_000)
        manager.notify(ID, notice)
        return
      }
      if (starting) return
      runCatching { context.startForegroundService(Intent(context, TransferService::class.java)) }
        .onSuccess { starting = true }
        .onFailure { Log.w("Summit", "transfers may stop in the background: ${it.message}") }
    }

    fun stop(context: Context) {
      // A service that was asked for must first say that it is in the foreground, or Android ends the app.
      if (!starting) context.stopService(Intent(context, TransferService::class.java))
      notice = null
    }
  }

  private var awake: PowerManager.WakeLock? = null

  override fun onBind(intent: Intent?): IBinder? = null

  override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
    if (intent?.action == CANCEL && running != null) {
      Browser.instanceOrNull()?.transfers?.cancelDownloads()
      return START_NOT_STICKY
    }
    starting = false
    val shown = notice ?: Notification.Builder(this, CHANNEL).setSmallIcon(android.R.drawable.stat_sys_download).build()
    val began = runCatching { startForeground(ID, shown, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC) }
      .onFailure { Log.w("Summit", "transfers may stop in the background: ${it.message}") }.isSuccess
    if (!began || notice == null) {
      stopSelf()
      return START_NOT_STICKY
    }
    running = this
    awake = getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "summit:transfers")
      .apply { setReferenceCounted(false); acquire(60_000) }
    return START_NOT_STICKY
  }

  /** Android allows six hours in a day. */
  override fun onTimeout(startId: Int, type: Int) = stopSelf()

  override fun onDestroy() {
    if (running === this) running = null
    awake?.release()
    super.onDestroy()
  }
}
