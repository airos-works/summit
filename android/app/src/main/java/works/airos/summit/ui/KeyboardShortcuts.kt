package works.airos.summit.ui

import android.view.KeyEvent
import android.view.KeyboardShortcutGroup
import android.view.KeyboardShortcutInfo
import org.wpewebkit.wpeview.WebView
import works.airos.summit.browser.PageHistory
import works.airos.summit.browser.Browser

/**
 * A hardware keyboard's browser shortcuts, as in Chrome and Firefox on Android: new, private and closed tabs, the
 * address, find, reload, history and the tab by its number. Ctrl+Tab is MainActivity.cycleTabs. A page in focus gets
 * find, reload and zoom first (#1224, browser/PageKeys.kt), and none of the others; Android lists all with Meta+/ (group).
 */
object KeyboardShortcuts {
  private const val CTRL = KeyEvent.META_CTRL_ON
  private const val SHIFT = KeyEvent.META_SHIFT_ON
  private const val ALT = KeyEvent.META_ALT_ON

  /** [pageFirst]: a page that uses the key keeps it. */
  private class Shortcut(val label: String, val keyCode: Int, val modifiers: Int, val pageFirst: Boolean = false, val run: (Browser) -> Unit)

  /** Key codes whose press went to the page: so do their repeats and the release. */
  private val atPage = mutableSetOf<Int>()

  private val shortcuts: List<Shortcut> = buildList {
    add(Shortcut("New tab", KeyEvent.KEYCODE_T, CTRL) { b ->
      b.newTab(private = b.selected?.private == true && b.selected?.tor != true)
      b.showPageRequests++
      addressComes(b)
    })
    add(Shortcut("New private tab", KeyEvent.KEYCODE_N, CTRL or SHIFT) { b ->
      b.newTab(private = true)
      b.showPageRequests++
      addressComes(b)
    })
    add(Shortcut("Close tab", KeyEvent.KEYCODE_W, CTRL) { b -> b.selected?.let { b.close(it) } })
    add(Shortcut("Close tab", KeyEvent.KEYCODE_F4, CTRL) { b -> b.selected?.let { b.close(it) } })
    add(Shortcut("Reopen closed tab", KeyEvent.KEYCODE_T, CTRL or SHIFT) { b -> if (b.reopenClosedTab()) b.showPageRequests++ })
    add(Shortcut("Go to the address", KeyEvent.KEYCODE_L, CTRL) { b -> focusAddress(b) })
    add(Shortcut("Go to the address", KeyEvent.KEYCODE_D, ALT) { b -> focusAddress(b) })
    add(Shortcut("Go to the address", KeyEvent.KEYCODE_F6, 0) { b -> focusAddress(b) })
    add(Shortcut("Find on page", KeyEvent.KEYCODE_F, CTRL, pageFirst = true) { b ->
      b.showPageRequests++
      if (b.findMatches == null) b.startFind()
    })
    add(Shortcut("Find next", KeyEvent.KEYCODE_G, CTRL, pageFirst = true) { b -> if (b.findMatches != null) b.findNext(true) })
    add(Shortcut("Find previous", KeyEvent.KEYCODE_G, CTRL or SHIFT, pageFirst = true) { b -> if (b.findMatches != null) b.findNext(false) })
    add(Shortcut("Print", KeyEvent.KEYCODE_P, CTRL, pageFirst = true) { b -> command(b, "print") })
    add(Shortcut("Reload", KeyEvent.KEYCODE_R, CTRL, pageFirst = true) { b -> b.selected?.let(b::reload) })
    add(Shortcut("Reload", KeyEvent.KEYCODE_F5, 0) { b -> b.selected?.let(b::reload) })
    add(Shortcut("Reload without the cache", KeyEvent.KEYCODE_R, CTRL or SHIFT) { b -> b.selected?.let { b.reload(it, bypassCache = true) } })
    add(Shortcut("Back", KeyEvent.KEYCODE_DPAD_LEFT, ALT) { b -> b.selected?.let(b::goBack) })
    add(Shortcut("Forward", KeyEvent.KEYCODE_DPAD_RIGHT, ALT) { b -> b.selected?.takeIf { it.canGoForward }?.let { PageHistory.step(it, forward = true) } })
    // Tab stays within a page, so a key opens the buttons' lists (#829).
    add(Shortcut("List of earlier pages", KeyEvent.KEYCODE_DPAD_LEFT, ALT or SHIFT) { b -> b.showPageRequests++; b.pagesAsked = false })
    add(Shortcut("List of later pages", KeyEvent.KEYCODE_DPAD_RIGHT, ALT or SHIFT) { b -> b.showPageRequests++; b.pagesAsked = true })
    add(Shortcut("Add bookmark", KeyEvent.KEYCODE_D, CTRL) { b -> command(b, "bookmark") })
    add(Shortcut("History", KeyEvent.KEYCODE_H, CTRL) { b -> command(b, "show-history") })
    add(Shortcut("Downloads", KeyEvent.KEYCODE_J, CTRL) { b -> command(b, "downloads") })
    // "+" is a key of its own, needs Shift, or is on the number pad.
    for ((key, modifiers) in listOf(KeyEvent.KEYCODE_EQUALS to CTRL, KeyEvent.KEYCODE_EQUALS to (CTRL or SHIFT),
        KeyEvent.KEYCODE_PLUS to CTRL, KeyEvent.KEYCODE_NUMPAD_ADD to CTRL))
      add(Shortcut("Zoom in", key, modifiers, pageFirst = true) { b -> b.selected?.let { b.stepZoom(it, 1) } })
    for (key in listOf(KeyEvent.KEYCODE_MINUS, KeyEvent.KEYCODE_NUMPAD_SUBTRACT))
      add(Shortcut("Zoom out", key, CTRL, pageFirst = true) { b -> b.selected?.let { b.stepZoom(it, -1) } })
    for (key in listOf(KeyEvent.KEYCODE_0, KeyEvent.KEYCODE_NUMPAD_0))
      add(Shortcut("Actual size", key, CTRL, pageFirst = true) { b -> b.selected?.let { b.stepZoom(it, 0) } })
    for (n in 1..8)
      add(Shortcut("Tab $n", KeyEvent.KEYCODE_1 + n - 1, CTRL) { b -> selectTab(b, n - 1) })
    add(Shortcut("Last tab", KeyEvent.KEYCODE_9, CTRL) { b -> selectTab(b, -1) })
  }

  private fun command(browser: Browser, id: String) {
    browser.selected?.let { browser.commands.run(it, id) }
  }

  private fun focusAddress(browser: Browser) {
    val tab = browser.selected ?: return
    browser.showPageRequests++
    tab.focusAddress = true
    addressComes(browser)
  }

  /** What is typed next is for the address field of the selected tab. */
  private fun addressComes(browser: Browser) {
    if (browser.selected?.focusAddress == true) browser.addressFocus.coming()
  }

  private fun selectTab(browser: Browser, index: Int) {
    val current = browser.selected ?: return
    val tabs = browser.peers(current)
    val tab = (if (index < 0) tabs.lastOrNull() else tabs.getOrNull(index)) ?: return
    browser.showPageRequests++
    if (tab !== current) browser.select(tab)
    browser.focusPage()
  }

  /**
   * The key code of a press. A digit key has the digit's, whatever it types, so Ctrl+1 is right on a keyboard whose
   * digits need Shift (#1012); one that types a minus or a plus there, as the 6 of a French one, is for the page's zoom.
   */
  private fun placed(event: KeyEvent) = if (event.keyCode !in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9) event.keyCode
    else when (event.getUnicodeChar(0).toChar()) {
      '-' -> KeyEvent.KEYCODE_MINUS
      '+' -> KeyEvent.KEYCODE_PLUS
      else -> event.keyCode
    }

  /** Runs the shortcut of a key press, if it is one and the page does not get it first; its release is taken too. */
  fun handle(browser: Browser, event: KeyEvent): Boolean {
    if (event.keyCode in atPage) {
      if (event.action == KeyEvent.ACTION_UP) atPage -= event.keyCode
      if (event.action == KeyEvent.ACTION_UP || event.repeatCount > 0) return false
      atPage -= event.keyCode
    }
    val modifiers = (if (event.isCtrlPressed) CTRL else 0) or (if (event.isShiftPressed) SHIFT else 0) or
      (if (event.isAltPressed) ALT else 0)
    if (event.isMetaPressed || event.isFunctionPressed) return false
    val key = placed(event)
    val shortcut = shortcuts.firstOrNull { it.keyCode == key && it.modifiers == modifiers } ?: return false
    val current = browser.selected
    if (current != null && current.private && browser.privateLocked) return false
    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
      if (shortcut.pageFirst && current != null && browser.pageHasFocus() &&
          browser.pageKeys.offer(current, WebView.characterOf(event)) { shortcut.run(browser) }) {
        atPage += event.keyCode
        return false
      }
      shortcut.run(browser)
    }
    return true
  }

  /** The shortcuts, for Android's list of the app's shortcuts. */
  fun group(): KeyboardShortcutGroup = KeyboardShortcutGroup("Summit",
    shortcuts.distinctBy { it.label + it.modifiers }.filter { it.keyCode !in KeyEvent.KEYCODE_2..KeyEvent.KEYCODE_8 }
      .map { KeyboardShortcutInfo(if (it.label == "Tab 1") "Tab 1 to 8" else it.label, it.keyCode, it.modifiers) } +
      // The address field's own (#824).
      listOf(KeyboardShortcutInfo("Address field: www. and .com around one word", KeyEvent.KEYCODE_ENTER, CTRL),
        KeyboardShortcutInfo("Address field: open in a new tab", KeyEvent.KEYCODE_ENTER, ALT)))
}
