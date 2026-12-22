package works.airos.summit.browser

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import works.airos.summit.core.SummitCore

/**
 * Muted sites (#730): every tab on one is silent, now and after a restart (Profile::mutedSites, synced). A site muted
 * in a private tab is remembered until the last private tab closes, and nowhere else.
 */
class SiteSound(private val browser: Browser) {
  private var saved by mutableStateOf<Set<String>?>(null)
  private var private by mutableStateOf(emptySet<String>())

  /** Read when first needed: not at the start. */
  val sites: Set<String> get() = saved ?: load()

  private fun load(): Set<String> {
    val list = JSONArray(PermissionsNative.mutedSites())
    return (0 until list.length()).map { list.getString(it) }.toSet().also { saved = it }
  }

  /** "" for a page without one. */
  fun site(tab: Tab): String = PermissionsNative.muteSite(tab.url)

  fun muted(tab: Tab): Boolean {
    val site = site(tab)
    return site.isNotEmpty() && (site in sites || (tab.private && site in private))
  }

  /** The page's site changed, or the page was made. */
  internal fun apply(tab: Tab) {
    val page = tab.page ?: return
    val mute = muted(tab)
    if (page.isAudioMuted != mute) page.isAudioMuted = mute
  }

  fun set(tab: Tab, mute: Boolean) {
    val site = site(tab).ifEmpty { return }
    if (tab.private) {
      // A saved mute is not undone from a private tab: that would tell of the visit.
      private = if (mute) private + site else private - site
      applyAll()
    } else set(site, mute)
  }

  fun set(site: String, mute: Boolean) {
    PermissionsNative.setSiteMuted("https://$site/", mute)
    SummitCore.save()
    load()
    applyAll()
  }

  /** The profile changed under us (sync). */
  internal fun changed() {
    if (saved == null) return
    load()
    applyAll()
  }

  internal fun endPrivate() {
    private = emptySet()
  }

  private fun applyAll() = browser.tabs.forEach { apply(it) }
}
