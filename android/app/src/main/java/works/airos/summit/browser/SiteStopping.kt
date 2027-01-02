package works.airos.summit.browser

import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import org.json.JSONObject
import org.wpewebkit.wpeview.WebPage

/**
 * Nobody visits a site by the load that follows Forget This Site: that load, its redirects and where the page goes on by
 * itself leave no visit, typed address or icon, until the person goes somewhere in the tab (core/SiteForgetting.h). Saved
 * with the open tab; a closed one that is opened again is the person's step.
 */
internal class LoadedByForgetting {
  var quiet = false
    private set
  private var used = false

  fun begin() { quiet = true; used = false }
  /** The person tapped or typed in the page: where it goes next is theirs. */
  fun used() { used = quiet }
  fun starts(person: Boolean, redirect: Boolean = false) {
    if (!redirect && (person || used)) { quiet = false; used = false }
  }
}

/**
 * Forget This Site ends the site's pages before its data goes, and loads them again after it (as Linux's
 * SiteStopping.cpp; docs/android.md). The tabs' processes end. One that also shows another site's page (a pop-up and
 * its opener) stays: there the tab gets an empty page instead. The site's frames in other sites' pages are emptied by a
 * script; the page around them stays as it is.
 */
internal class SiteStopping(private val browser: Browser) {
  private val handler = Handler(Looper.getMainLooper())
  /** Tabs whose process was ended here: they did not crash. */
  private val ended = HashSet<Tab>()
  /** Tabs an empty page is on its way to, with what happens when it is there. */
  private val emptying = HashMap<Tab, () -> Unit>()

  /** The process of the tab's page ended: whether that was done here. */
  fun ended(tab: Tab) = tab in ended

  /** Whether the tab's page goes without a question before leaving it. */
  fun empties(tab: Tab) = tab in emptying

  /** A page is there: the empty one, or still one before it. */
  fun committed(tab: Tab) {
    if (!tab.errorPageComing) emptying.remove(tab)?.invoke()
  }

  /** Runs clear once the site's pages have ended. When it says that it is done, they load again. */
  fun whileStopped(site: String, clear: (cleared: () -> Unit) -> Unit, done: () -> Unit) {
    val live = browser.tabs.filter { it.page != null && !browser.holdsBack(it) }
    val ofSite = live.filter { shows(it, site) }
    val others = live - ofSite.toSet()
    val later = (browser.tabs - live.toSet()).filter { shows(it, site) }
    // Another session has nothing of the site that is cleared here.
    val framed = others.filter { keeps(it) && !it.crashed && it.url.startsWith("http") }.mapNotNull { it.page }
    val shared = others.mapNotNull { it.page?.webProcessId }.filter { it > 0 }.toSet()
    val (empty, end) = ofSite.filter { !it.crashed }.partition { it.page?.webProcessId in shared }

    val waitsFor = HashSet<Any>()
    var over = false
    fun finish() {
      if (over) return
      over = true
      // An empty page that did not come in time: its process ends after all.
      for (tab in empty) if (emptying.remove(tab) != null) endPageOf(tab)
      clear {
        for (tab in ofSite) {
          ended -= tab
          if (tab !in browser.tabs) continue
          // One that is not on the screen may have gone to sleep: it loads when it is shown.
          if (tab.page != null) {
            tab.crashed = false
            browser.reload(tab)
          }
          // After it: reload() is the person's otherwise.
          tab.byForgetting.begin()
          browser.sessionChanged(tab)
        }
        // Without a page (asleep, or restored and not shown yet) it loads when it is shown.
        for (tab in later) if (tab in browser.tabs) {
          tab.byForgetting.begin()
          browser.sessionChanged(tab)
        }
        for (page in framed) if (!page.isDestroyed) page.evaluateJavascriptInWorld(WORLD, LOAD_FRAMES, null)
        done()
      }
    }
    fun gone(what: Any) {
      if (waitsFor.remove(what) && waitsFor.isEmpty()) finish()
    }
    waitsFor.addAll(empty)
    waitsFor.addAll(framed)
    // All are marked before the first goes: tabs of one process end together.
    ended += end
    for (tab in end) endPageOf(tab)
    for (tab in empty) {
      emptying[tab] = { gone(tab) }
      // As for an error page: it is no visit.
      tab.failedLoad = tab.url
      tab.errorPageComing = true
      tab.page?.loadAlternateHtml("<!DOCTYPE html>", tab.url, tab.url)
    }
    val until = SystemClock.uptimeMillis() + STOP_MS
    for (page in framed) emptyFrames(page, site, until) { gone(page) }
    if (waitsFor.isEmpty()) finish() else handler.postDelayed(::finish, STOP_MS)
  }

  /** Tabs whose visits and data the profile keeps. */
  private fun keeps(tab: Tab) = !tab.private && !tab.tor && tab.visit == null

  /** Its page is of the site, or the one it goes to. */
  private fun shows(tab: Tab, site: String) =
    keeps(tab) && listOf(tab.url, tab.committedUrl, tab.arriving).any { it.startsWith("http") && PrivacyNative.domainOf(it) == site }

  private fun endPageOf(tab: Tab) {
    ended += tab
    tab.page?.terminateWebProcess()
  }

  /** A script cannot be waited for, so the page is asked until its frames of the site are empty. */
  private fun emptyFrames(page: WebPage, site: String, until: Long, done: () -> Unit) {
    fun ask(script: String) {
      if (page.isDestroyed) return done()
      page.evaluateJavascriptInWorld(WORLD, script) { left ->
        if (left == null || left == "0" || left == "null") done()
        else if (SystemClock.uptimeMillis() < until) handler.postDelayed({ ask("globalThis.summitStopping") }, 20)
      }
    }
    ask(STOP_FRAMES.replace("SITE", JSONObject.quote(site)))
  }

  private companion object {
    /** Longer than this nothing is waited for: a page that has not gone by then loses its process. */
    const val STOP_MS = 1000L
    const val WORLD = "summit-site-stop"

    /** Its own frames and those in frames it can read. What lies deeper, in another site's frame, is out of reach. */
    const val STOP_FRAMES = """(() => {
  const site = SITE, found = [];
  const ofSite = address => {
    try { const host = new URL(address).hostname; return host === site || host.endsWith('.' + site); } catch { return false; }
  };
  const look = page => {
    for (const frame of page.querySelectorAll('iframe, frame')) {
      if (ofSite(frame.src)) found.push([frame, frame.src]);
      else {
        let inner = null;
        try { inner = frame.contentDocument; } catch { }
        if (inner) look(inner);
      }
    }
  };
  look(document);
  globalThis.summitStopped = found;
  globalThis.summitStopping = 0;
  for (const [frame] of found) {
    if (!frame.contentWindow) continue;
    globalThis.summitStopping++;
    frame.addEventListener('load', () => globalThis.summitStopping--, { once: true });
    frame.contentWindow.location.replace('about:blank');
  }
  return globalThis.summitStopping;
})()"""

    /** Set again the address loads, without a step in the page's history. */
    const val LOAD_FRAMES = """for (const [frame, address] of globalThis.summitStopped ?? [])
  if (frame.src === address) frame.src = address;
delete globalThis.summitStopped;"""
  }
}
