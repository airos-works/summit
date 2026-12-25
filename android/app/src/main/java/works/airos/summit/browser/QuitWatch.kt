package works.airos.summit.browser

import android.app.Service
import android.content.Context
import android.content.Intent
import android.os.IBinder
import android.util.Log

/**
 * Android has no "quit": Summit counts as quitting when the page menu's Quit is chosen (offered while Settings › When
 * Summit quits has something to clear, as Firefox for Android's Quit and Brave's Exit) and when its task is removed from
 * the recent apps (#529). Android tells a running service of the app about the latter (onTaskRemoved), so this one
 * runs, doing nothing else, while there is something to clear. History and downloads go at once and Summit's
 * process ends; Android ended the engine's processes with the task, so the cookies, data and cache go as Summit next
 * starts, before its tabs load. Android stops an app's services a few minutes after it went to the background: a task removed
 * after that is not seen, and all of it goes as Summit next starts (#819, [Privacy]).
 */
class QuitWatch : Service() {
  companion object {
    private const val TAG = "Summit"

    /** Started (on) or stopped; from the foreground only (Android refuses a background start). */
    fun update(context: Context, on: Boolean) {
      val intent = Intent(context, QuitWatch::class.java)
      runCatching { if (on) context.startService(intent) else context.stopService(intent) }
        .onFailure { Log.w(TAG, "quit watch: ${it.message}") }
    }
  }

  override fun onBind(intent: Intent?): IBinder? = null

  override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int = START_NOT_STICKY

  override fun onTaskRemoved(rootIntent: Intent?) {
    // The window of an app from the Home screen (#951), and Summit's own is still there.
    if (rootIntent?.component?.className == works.airos.summit.ui.WebAppActivity::class.java.name && Browser.instanceOrNull()?.ownWindowOpen() == true) return
    stopSelf()
    val privacy = Privacy.instanceOrNull() ?: return
    Log.i(TAG, "task removed: clearing what Settings says to clear on quit")
    privacy.quitWithTask()
  }
}
