package works.airos.summit.browser

import android.app.PendingIntent
import android.appwidget.AppWidgetManager
import android.appwidget.AppWidgetProvider
import android.content.Context
import android.content.Intent
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.drawable.Icon
import android.net.Uri
import android.os.Build
import android.service.quicksettings.TileService
import android.widget.RemoteViews
import works.airos.summit.R
import works.airos.summit.ui.MainActivity
import java.security.MessageDigest

/** Summit on the Home screen (#951): the shortcuts at its icon, pages kept there, the search field and the tile. */
object HomeScreen {
  const val NEW_TAB = "works.airos.summit.action.NEW_TAB"
  const val NEW_PRIVATE_TAB = "works.airos.summit.action.NEW_PRIVATE_TAB"
  const val SEARCH = "works.airos.summit.action.SEARCH"
  /** What MainActivity opens a tab for. Another app may send them too: it gets an empty tab, no more. */
  val actions = setOf(NEW_TAB, NEW_PRIVATE_TAB, SEARCH)

  fun intent(context: Context, action: String): Intent =
    Intent(action).setClass(context, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)

  internal fun pending(context: Context, action: String): PendingIntent =
    PendingIntent.getActivity(context, 0, intent(context, action), PendingIntent.FLAG_IMMUTABLE)

  /** The three at a long press on Summit's icon. */
  fun setShortcuts(context: Context) {
    val manager = context.getSystemService(ShortcutManager::class.java) ?: return
    fun shortcut(id: String, label: String, icon: Int, action: String, rank: Int) = ShortcutInfo.Builder(context, id)
      .setShortLabel(label).setIcon(Icon.createWithResource(context, icon)).setIntent(intent(context, action)).setRank(rank).build()
    runCatching {
      manager.dynamicShortcuts = listOf(
        shortcut("new-tab", "New Tab", R.drawable.ic_shortcut_new_tab, NEW_TAB, 0),
        shortcut("new-private-tab", "New Private Tab", R.drawable.ic_shortcut_private_tab, NEW_PRIVATE_TAB, 1),
        shortcut("search", "Search", R.drawable.ic_shortcut_search, SEARCH, 2))
    }.onFailure { android.util.Log.w("Summit", "no shortcuts at the icon: ${it.message}") }
  }

  /** Not for private and Tor tabs or a visit off the record, whose address would stay on the Home screen. */
  fun offered(context: Context, tab: Tab) = tab.recorded && (tab.url.startsWith("https://") || tab.url.startsWith("http://")) &&
    context.getSystemService(ShortcutManager::class.java)?.isRequestPinShortcutSupported == true

  /** The launcher asks the person before it adds the page. */
  fun add(context: Context, url: String, name: String, icon: Bitmap?, app: WebApps.App? = null): Boolean {
    val manager = context.getSystemService(ShortcutManager::class.java) ?: return false
    val label = name.trim().ifEmpty { Uri.parse(url).host.orEmpty().ifEmpty { "Summit" } }
    // The same page as an app is another shortcut.
    val id = (if (app == null) "page-" else "app-") + MessageDigest.getInstance("SHA-256").digest(url.toByteArray()).take(12).joinToString("") { "%02x".format(it) }
    val open = if (app != null) WebApps.intent(context, app.copy(name = label))
      else Intent(Intent.ACTION_VIEW, Uri.parse(url)).setClass(context, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
    val shortcut = ShortcutInfo.Builder(context, id).setShortLabel(label).setLongLabel(label)
      .setIcon(Icon.createWithAdaptiveBitmap(picture(label, icon))).setIntent(open).build()
    return runCatching { manager.requestPinShortcut(shortcut, null) }.getOrDefault(false)
  }

  /** The site's icon, or its first letter, in the middle of the square the launcher cuts to its shape. */
  private fun picture(label: String, icon: Bitmap?): Bitmap {
    val size = 432 // 108 dp at the highest density
    val bitmap = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
    val canvas = Canvas(bitmap)
    val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    if (icon != null) {
      canvas.drawColor(Color.WHITE)
      // A small icon stays small enough to be sharp.
      val side = (icon.width * 6).coerceIn(144, 216).toFloat()
      val edge = (size - side) / 2
      canvas.drawBitmap(if (icon.config == Bitmap.Config.HARDWARE) icon.copy(Bitmap.Config.ARGB_8888, false) else icon,
        null, RectF(edge, edge, edge + side, edge + side), paint)
    } else {
      canvas.drawColor(Color.rgb(58, 91, 168))
      paint.color = Color.WHITE
      paint.textAlign = Paint.Align.CENTER
      paint.textSize = 170f
      val letter = label.substring(0, label.offsetByCodePoints(0, 1)).uppercase()
      canvas.drawText(letter, size / 2f, size / 2f - (paint.ascent() + paint.descent()) / 2, paint)
    }
    return bitmap
  }
}

/** A search field for the Home screen: a new tab with the keyboard, or a private one. */
class SearchWidget : AppWidgetProvider() {
  override fun onUpdate(context: Context, manager: AppWidgetManager, ids: IntArray) {
    val views = RemoteViews(context.packageName, R.layout.widget_search)
    views.setOnClickPendingIntent(R.id.widget_search, HomeScreen.pending(context, HomeScreen.SEARCH))
    views.setOnClickPendingIntent(R.id.widget_private, HomeScreen.pending(context, HomeScreen.NEW_PRIVATE_TAB))
    manager.updateAppWidget(ids, views)
  }
}

/** The Quick Settings tile: a new tab with the keyboard. */
class SearchTile : TileService() {
  override fun onStartListening() {
    qsTile?.apply {
      state = android.service.quicksettings.Tile.STATE_INACTIVE
      updateTile()
    }
  }

  override fun onClick() {
    val open = {
      if (Build.VERSION.SDK_INT >= 34) startActivityAndCollapse(HomeScreen.pending(this, HomeScreen.SEARCH))
      else @Suppress("DEPRECATION", "StartActivityAndCollapseDeprecated") startActivityAndCollapse(HomeScreen.intent(this, HomeScreen.SEARCH))
    }
    if (isLocked) unlockAndRun(open) else open()
  }
}
