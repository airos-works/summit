package works.airos.summit.browser

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.graphics.drawable.Icon
import android.net.Uri
import android.os.IBinder
import android.os.SystemClock
import android.util.Log
import org.wpewebkit.wpeview.WebContext
import works.airos.summit.R

/** Only an ordinary tab can identify its site on the lock screen. */
internal fun microphoneNotice(tabs: List<Tab>, host: (String) -> String?): String {
  val tab = tabs.singleOrNull() ?: return "Pages can hear you"
  val site = if (tab.recorded) host(tab.committedUrl)?.take(200) else null
  return if (site.isNullOrEmpty()) "A page can hear you" else "$site can hear you"
}

/** Start while visible. Background audio needs both a running service and a visible stop action. */
class CallMicrophone(private val context: Context, private val browser: Browser) {
  private companion object {
    const val MICROPHONE = 2
    const val ASKED = "askedForCallNotifications"
  }

  private var away = true
  private var asking = false

  /** When the notification stopped a tab's microphone. */
  private val stopped = HashMap<Tab, Long>()

  private fun users() = browser.tabs.filter { it.capture and MICROPHONE != 0 }

  internal fun changed() {
    val tabs = users()
    if (tabs.isEmpty()) return CallService.stop(context)
    if (away && !CallService.runs) return
    if (!shown()) {
      CallService.stop(context)
      if (!away && !asking && !AndroidSettings.flag(context, ASKED)) {
        asking = true
        AndroidSettings.setFlag(context, ASKED, true)
        browser.requestSystemPermission("notifications") {
          asking = false
          changed()
        }
      }
      return
    }
    CallService.show(context, microphoneNotice(tabs) { Uri.parse(it).host })
  }

  private fun shown(): Boolean {
    val manager = context.getSystemService(NotificationManager::class.java)
    return manager.areNotificationsEnabled() &&
      manager.getNotificationChannel(CallService.CHANNEL)?.importance != NotificationManager.IMPORTANCE_NONE
  }

  internal fun left() {
    away = true
    if (!shown()) CallService.stop(context)
  }

  /** A page whose microphone the person stopped asks in vain until they touch Summit again. */
  internal fun refuses(tab: Tab): Boolean {
    val at = stopped[tab] ?: return false
    if (at >= browser.lastInput) return true
    stopped.remove(tab)
    return false
  }

  internal fun closed(tab: Tab) { stopped.remove(tab) }

  internal fun returned() {
    away = false
    changed()
  }

  /** From the notification, or Summit was swiped away. */
  internal fun stop() {
    for (tab in users()) {
      stopped[tab] = SystemClock.uptimeMillis()
      tab.page?.stopCapture(MICROPHONE)
    }
    CallService.stop(context)
  }

  /** The tab of the notification that was tapped. */
  internal fun showTab() {
    users().firstOrNull()?.let { browser.select(it) }
  }
}

class CallService : Service() {
  companion object {
    internal const val CHANNEL = "calls"
    private const val ID = 4716
    private const val STOP = "stop"
    /** Opens Summit at the tab that has the microphone. */
    const val SHOW_TAB = "summit.showCallTab"
    private var running: CallService? = null
    private var starting = false
    private var notice: Notification? = null

    internal val runs get() = running != null || starting

    internal fun show(context: Context, text: String) {
      val manager = context.getSystemService(NotificationManager::class.java)
      manager.createNotificationChannel(NotificationChannel(CHANNEL, "Calls", NotificationManager.IMPORTANCE_LOW))
      val open = context.packageManager.getLaunchIntentForPackage(context.packageName)?.putExtra(SHOW_TAB, true)?.let {
        PendingIntent.getActivity(context, ID, it, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
      }
      val stop = PendingIntent.getService(context, ID, Intent(context, CallService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE)
      notice = Notification.Builder(context, CHANNEL).setContentTitle("Microphone in use").setContentText(text)
        .setSmallIcon(R.drawable.ic_glyph_microphone).setContentIntent(open).setOngoing(true).setOnlyAlertOnce(true)
        .setCategory(Notification.CATEGORY_CALL).setVisibility(Notification.VISIBILITY_PRIVATE)
        .setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE)
        .addAction(Notification.Action.Builder(Icon.createWithResource(context, R.drawable.ic_glyph_microphone), "Stop Microphone", stop).build())
        .build()
      if (running != null) return manager.notify(ID, notice)
      if (starting) return
      runCatching { context.startForegroundService(Intent(context, CallService::class.java)) }
        .onSuccess { starting = true }
        .onFailure { Log.w("Summit", "the microphone stops in the background: ${it.message}") }
    }

    internal fun stop(context: Context) {
      if (notice == null) return
      notice = null
      WebContext.setMicrophoneInBackground(false)
      running = null
      // A service that was asked for must first say that it is in the foreground, or Android ends the app.
      if (!starting) context.stopService(Intent(context, CallService::class.java))
    }
  }

  override fun onBind(intent: Intent?): IBinder? = null

  override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
    if (intent?.action == STOP) {
      Browser.instanceOrNull()?.callMicrophone?.stop() ?: stopSelf()
      return START_NOT_STICKY
    }
    starting = false
    val shown = notice ?: Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.ic_glyph_microphone).build()
    val began = runCatching { startForeground(ID, shown, ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE) }
      .onFailure { Log.w("Summit", "the microphone stops in the background: ${it.message}") }.isSuccess
    if (!began || notice == null) {
      notice = null
      stopSelf()
      return START_NOT_STICKY
    }
    running = this
    WebContext.setMicrophoneInBackground(true)
    return START_NOT_STICKY
  }

  override fun onTaskRemoved(rootIntent: Intent?) {
    // The call of an app's window ended with it (#951).
    if (rootIntent?.component?.className == works.airos.summit.ui.WebAppActivity::class.java.name) return
    Browser.instanceOrNull()?.callMicrophone?.stop() ?: stopSelf()
  }

  override fun onDestroy() {
    if (running === this) {
      running = null
      WebContext.setMicrophoneInBackground(false)
    }
    super.onDestroy()
  }
}
