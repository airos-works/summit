package works.airos.summit.browser

import android.graphics.Bitmap
import android.util.Rational
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import works.airos.summit.core.SummitCore

/**
 * Automatic Picture in Picture (#719, docs/picture-in-picture.md), off until chosen: leaving the tab of a playing
 * video with sound, or of a call, moves the video to a small picture over the other tabs; leaving Summit moves it to
 * Android's Picture in Picture window. Showing the tab again puts it back. The engine sends the video's pictures, also
 * of a hidden page; ui/PictureInPicture.kt draws them. Which videos count and when is core's (AutoPictureInPicture).
 */
class PictureInPicture(private val browser: Browser) {
  /** The tab whose video is in the picture. */
  var tab by mutableStateOf<Tab?>(null)
    private set
  /** Null until the first picture comes. Each is one of a few bitmaps that are used again: [frame] counts them. */
  var picture by mutableStateOf<Bitmap?>(null)
    private set
  var frame by mutableIntStateOf(0)
    private set
  var paused by mutableStateOf(false)
    private set
  /** Android's own window shows it: the activity is that window. */
  var inSystemWindow by mutableStateOf(false)
  /** Closes Android's window (MainActivity). */
  internal var closeWindow: (() -> Unit)? = null

  private var page: org.wpewebkit.wpeview.WebPage? = null
  private val script by lazy { PageScript(JSONArray(PagesNative.pictureScripts())) }
  var enabled by mutableStateOf(readEnabled())
    private set

  private fun readEnabled() = SummitCore.flag("autoPictureInPicture")

  /** Sites it is off for. */
  fun offSites(): List<String> = JSONArray(PagesNative.pictureOffSites())
    .let { list -> (0 until list.length()).map { list.getString(it) } }

  fun allowedOn(tab: Tab) = PagesNative.pictureAllowed(tab.url)

  fun allow(tab: Tab, allowed: Boolean) = allow(tab.url, allowed)
  fun allow(url: String, allowed: Boolean) {
    if (PagesNative.setPictureAllowed(url, allowed)) SummitCore.save()
  }

  /** The setting changed, here or by sync. */
  internal fun changed() {
    val now = readEnabled()
    if (now == enabled) return
    enabled = now
    for (tab in browser.tabs) {
      val page = tab.page ?: continue
      if (now) attach(tab, page) else {
        page.removeWorldScript(script.handler)
        page.evaluateJavascriptInWorld(script.world, script.stop, null)
        PagesNative.picturePageGone(tab.id)
      }
    }
    if (!now) close(byPerson = false)
  }

  /** The page was made, or the setting turned on: a page that is open already gets the script now. */
  internal fun attach(tab: Tab, page: org.wpewebkit.wpeview.WebPage) {
    if (!enabled) return
    page.addStartScript(script.world, script.handler, script.start) { body, reply ->
      reply.reply(null)
      if (tab.page === page && enabled) PagesNative.pictureMessage(tab.id, body)
    }
    if (tab.url.startsWith("http")) page.evaluateJavascriptInWorld(script.world, script.start, null)
  }

  /** The tab's page went away: another address, a crash, unloading or closing. */
  internal fun pageGone(gone: Tab) {
    if (!enabled) return
    PagesNative.picturePageGone(gone.id)
    if (tab === gone) close(byPerson = false)
  }

  /** Before another tab is shown, or Summit is left ([app]). True when its video is in the picture then. */
  internal fun left(left: Tab, app: Boolean = false): Boolean {
    if (!enabled) return false
    if (tab === left) return true
    val leftPage = left.page ?: return false
    // A video in full screen goes on in the window when Summit is left; between tabs there is no such way.
    if (browser.fullscreen && !app || left.private && browser.privateLocked) return false
    val token = PagesNative.pictureTabLeft(left.id, left.url, left.playingAudio, browser.siteSound.muted(left),
      EnergyNative.capturing(leftPage.engineHandle))
    if (token.isEmpty()) return false
    page?.exitPictureInPicture()
    picture = null
    paused = false
    tab = left
    page = leftPage
    val entered = leftPage.enterPictureInPicture(token, WIDTH, HEIGHT) { bitmap, isPaused, _, _, _ ->
      if (page !== leftPage) return@enterPictureInPicture
      if (bitmap == null) close(byPerson = false) else {
        picture = bitmap
        paused = isPaused
        frame++
      }
    }
    if (!entered) close(byPerson = false)
    return entered
  }

  /** Its tab is on the screen again: the video goes on in the page. */
  internal fun shown(shown: Tab) {
    if (tab === shown && PagesNative.pictureTabShown(shown.id)) end()
  }

  fun toggle() {
    page?.pictureInPictureCommand("toggle")
  }

  fun close(byPerson: Boolean) {
    if (tab == null) return
    // Its page is out of sight: nobody could stop the sound.
    if (byPerson) page?.pictureInPictureCommand("pause")
    PagesNative.pictureClosed(byPerson)
    end()
  }

  private fun end() {
    val was = page
    tab = null
    page = null
    picture = null
    was?.exitPictureInPicture()
    if (inSystemWindow) closeWindow?.invoke()
  }

  /** Android wants between 1:2.39 and 2.39:1. */
  val aspect: Rational
    get() {
      val shown = picture ?: return Rational(16, 9)
      val ratio = shown.width.toDouble() / shown.height
      return if (ratio > 2.39) Rational(239, 100) else if (ratio < 1 / 2.39) Rational(100, 239) else Rational(shown.width, shown.height)
    }

  private companion object {
    const val WIDTH = 960
    const val HEIGHT = 540
  }
}
