package works.airos.summit.browser

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.media.MediaMetadata
import android.media.session.MediaSession
import android.media.session.PlaybackState
import android.net.Uri
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.SystemClock
import android.util.Base64
import android.util.Log
import org.json.JSONObject
import works.airos.summit.core.SummitCore

/**
 * What a page plays in the system's media controls (#828): the notification, the lock screen and a headset's keys, for
 * the tab that began to play last. The sound goes on after Summit was left, while [PlaybackService] says so. Of private
 * and Tor tabs Android hears only that Summit plays. The scripts are the shared ones (core/MediaControls.h).
 */
class SystemMedia(private val context: Context, private val browser: Browser) {
  companion object {
    private const val WORLD = "summit-media"
    private const val POLL_MS = 2000L
    private const val PRESSED_MS = 700L
    /** The sound of a message is no player. */
    private const val SHORT = 5.0
  }

  private data class Shown(val tab: Long, val title: String, val artist: String, val paused: Boolean, val play: Boolean,
    val pause: Boolean, val next: Boolean, val previous: Boolean, val seekable: Boolean, val duration: Double, val picture: Bitmap?)

  private val handler = Handler(Looper.getMainLooper())
  private val script by lazy { SummitCore.systemMediaControls() }
  private var session: MediaSession? = null
  private var shown: Shown? = null
  private var current: Tab? = null
  private var picture: Bitmap? = null
  private var pictureOf: Tab? = null
  private val poll = Runnable { changed() }

  /** A page began or stopped to sound, went or was closed. */
  internal fun changed() {
    handler.removeCallbacks(poll)
    // The one that began to sound last; one that is paused only while none plays.
    val tab = browser.tabs.filter { it.live && !it.crashed && it.heardAt != 0L && (it.playingAudio || it === current) }
      .maxWithOrNull(compareBy({ it.playingAudio }, { it.heardAt })) ?: return hide()
    if (tab !== current) {
      current = tab
      picture = null
      pictureOf = null
    }
    ask(tab)
    // The page tells of a new track or a jump by nothing.
    if (tab.playingAudio) handler.postDelayed(poll, POLL_MS)
  }

  /** Its page stays loaded. */
  internal fun holds(tab: Tab) = shown != null && tab === current

  // Only fixed names and whole numbers enter the script.
  private fun ask(tab: Tab, command: String = "", value: Int = 0) {
    val page = tab.page ?: return hide()
    val document = tab.mediaDocument
    page.evaluateJavascriptInWorld(WORLD, "$script('$command',$value,${pictureOf !== tab && !secret(tab)})") { result ->
      if (tab !== current || tab.page !== page || page.isDestroyed || tab.mediaDocument != document) return@evaluateJavascriptInWorld
      runCatching { JSONObject(result) }.getOrNull()?.let { show(tab, it) }
    }
  }

  private fun secret(tab: Tab) = tab.private || tab.tor || tab.visit != null || browser.hides(tab)

  private fun show(tab: Tab, state: JSONObject) {
    val duration = state.optDouble("duration", -1.0)
    val play = state.optBoolean("play")
    val pause = state.optBoolean("pause")
    // Sound without a player that could be steered (a frame of another site, Web Audio), and one that ended.
    if (!(play || pause) || (duration > 0 && duration < SHORT && !state.optBoolean("session"))) return hide()
    val secret = secret(tab)
    if (secret) picture = null
    else if (state.has("picture")) {
      picture = picture(state.optString("picture"))
      pictureOf = tab
    }
    val now = Shown(tab.id, if (secret) "Summit is playing" else text(state, "title").ifEmpty { tab.displayTitle.take(200) },
      if (secret) "" else text(state, "artist").ifEmpty { Uri.parse(tab.committedUrl).host.orEmpty().take(200) },
      if (state.optBoolean("player")) state.optBoolean("paused") else !tab.playingAudio, play, pause,
      !secret && state.optBoolean("next"), !secret && state.optBoolean("previous"),
      !secret && state.optBoolean("seekable") && duration > 0, duration, picture)
    val session = session ?: MediaSession(context, "Summit").also {
      it.setCallback(Pressed(), handler)
      session = it
    }
    session.setPlaybackState(PlaybackState.Builder()
      .setState(if (now.paused) PlaybackState.STATE_PAUSED else PlaybackState.STATE_PLAYING,
        if (now.seekable) (state.optDouble("time", 0.0) * 1000).toLong() else PlaybackState.PLAYBACK_POSITION_UNKNOWN,
        if (now.paused) 0f else 1f, SystemClock.elapsedRealtime())
      .setActions((if (play) PlaybackState.ACTION_PLAY else 0) or (if (pause) PlaybackState.ACTION_PAUSE else 0) or
        PlaybackState.ACTION_PLAY_PAUSE or PlaybackState.ACTION_STOP or
        (if (now.next) PlaybackState.ACTION_SKIP_TO_NEXT else 0) or (if (now.previous) PlaybackState.ACTION_SKIP_TO_PREVIOUS else 0) or
        (if (now.seekable) PlaybackState.ACTION_SEEK_TO else 0)).build())
    if (now == shown) return
    session.setMetadata(MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE, now.title)
      .putString(MediaMetadata.METADATA_KEY_ARTIST, now.artist)
      .putLong(MediaMetadata.METADATA_KEY_DURATION, if (now.seekable) (duration * 1000).toLong() else -1)
      .apply { now.picture?.let { putBitmap(MediaMetadata.METADATA_KEY_ART, it) } }.build())
    session.isActive = true
    shown = now
    PlaybackService.show(context, session, now.title, now.artist, now.picture, now.paused)
  }

  private fun text(state: JSONObject, name: String) =
    state.optString(name).filterNot { it.isISOControl() }.trim().take(200)

  /** The engine's PNG, which it loaded for the page. Android fetches nothing. */
  private fun picture(data: String): Bitmap? {
    val start = "data:image/png;base64,"
    if (!data.startsWith(start)) return null
    val bytes = runCatching { Base64.decode(data.substring(start.length), Base64.DEFAULT) }.getOrNull() ?: return null
    return BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
  }

  private fun hide() {
    handler.removeCallbacks(poll)
    current = null
    picture = null
    pictureOf = null
    if (shown == null) return
    shown = null
    session?.release()
    session = null
    PlaybackService.stop(context)
  }

  /** The person swiped the paused player away. */
  internal fun dismissed() {
    if (shown?.paused == true) hide()
  }

  /** Summit was swiped away from the recent apps, as a person closes an app: it falls silent. */
  internal fun quit() {
    for (tab in browser.tabs) if (tab.playingAudio) ask(tab, "pause")
    hide()
  }

  /** The tab of the notification that was tapped. */
  internal fun showTab() {
    current?.let { browser.select(it) }
  }

  private fun press(command: String, value: Int = 0) {
    val tab = current ?: return
    ask(tab, command, value)
    // What came of it.
    handler.removeCallbacks(poll)
    handler.postDelayed(poll, PRESSED_MS)
  }

  private inner class Pressed : MediaSession.Callback() {
    override fun onPlay() = press("play")
    override fun onPause() = press("pause")
    override fun onStop() = press("pause")
    override fun onSkipToNext() = press("next")
    override fun onSkipToPrevious() = press("previous")
    override fun onSeekTo(position: Long) {
      val now = shown ?: return
      if (now.seekable) press("seek", (position / 10 / now.duration).toInt().coerceIn(0, 10000))
    }
  }
}

/** Android lets an app's sound go on after the person left it while a foreground service with these controls runs. */
class PlaybackService : Service() {
  companion object {
    private const val CHANNEL = "playback"
    private const val ID = 4715
    private const val DISMISSED = "dismissed"
    /** Opens Summit at the tab that plays. */
    const val SHOW_TAB = "summit.showPlayingTab"
    private var running: PlaybackService? = null
    private var starting = false
    private var notice: Notification? = null
    private var paused = false

    fun show(context: Context, session: MediaSession, title: String, text: String, picture: Bitmap?, paused: Boolean) {
      val manager = context.getSystemService(NotificationManager::class.java)
      manager.createNotificationChannel(NotificationChannel(CHANNEL, "Media controls", NotificationManager.IMPORTANCE_LOW))
      val open = context.packageManager.getLaunchIntentForPackage(context.packageName)?.putExtra(SHOW_TAB, true)?.let {
        PendingIntent.getActivity(context, ID, it, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
      }
      session.setSessionActivity(open)
      notice = Notification.Builder(context, CHANNEL).setContentTitle(title).setContentText(text).setLargeIcon(picture)
        .setSmallIcon(if (paused) android.R.drawable.ic_media_pause else android.R.drawable.ic_media_play)
        .setStyle(Notification.MediaStyle().setMediaSession(session.sessionToken)).setContentIntent(open)
        .setDeleteIntent(PendingIntent.getService(context, ID, Intent(context, PlaybackService::class.java).setAction(DISMISSED),
          PendingIntent.FLAG_IMMUTABLE))
        .setOngoing(!paused).setOnlyAlertOnce(true).setVisibility(Notification.VISIBILITY_PUBLIC).build()
      this.paused = paused
      running?.let {
        it.update()
        return
      }
      if (paused) return manager.notify(ID, notice)
      if (starting) return
      runCatching { context.startForegroundService(Intent(context, PlaybackService::class.java)) }
        .onSuccess { starting = true }
        .onFailure {
          Log.w("Summit", "sound may stop in the background: ${it.message}")
          manager.notify(ID, notice)
        }
    }

    fun stop(context: Context) {
      notice = null
      // A service that was asked for must first say that it is in the foreground, or Android ends the app.
      if (!starting) context.stopService(Intent(context, PlaybackService::class.java))
      context.getSystemService(NotificationManager::class.java).cancel(ID)
    }
  }

  override fun onBind(intent: Intent?): IBinder? = null

  private fun update(): Boolean {
    val shown = notice ?: return false
    if (paused) {
      // It can be swiped away, and Android may end Summit as any app that was left.
      stopForeground(STOP_FOREGROUND_DETACH)
      getSystemService(NotificationManager::class.java).notify(ID, shown)
      return false
    }
    return runCatching { startForeground(ID, shown, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK) }
      .onFailure { Log.w("Summit", "sound may stop in the background: ${it.message}") }.isSuccess
  }

  override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
    if (intent?.action == DISMISSED) {
      Browser.instanceOrNull()?.systemMedia?.dismissed()
      if (running == null) stopSelf()
      return START_NOT_STICKY
    }
    starting = false
    running = this
    if (notice == null || paused) {
      // Android wants to hear it once, also when the sound has stopped already.
      runCatching {
        startForeground(ID, notice ?: Notification.Builder(this, CHANNEL).setSmallIcon(android.R.drawable.ic_media_play).build(),
          ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK)
      }
      if (notice == null) {
        stopForeground(STOP_FOREGROUND_REMOVE)
        stopSelf()
        return START_NOT_STICKY
      }
    }
    update()
    return START_NOT_STICKY
  }

  override fun onTaskRemoved(rootIntent: Intent?) {
    // What an app's window played ended with it (#951).
    if (rootIntent?.component?.className == works.airos.summit.ui.WebAppActivity::class.java.name) return
    Browser.instanceOrNull()?.systemMedia?.quit() ?: stopSelf()
  }

  override fun onDestroy() {
    if (running === this) running = null
    super.onDestroy()
  }
}
