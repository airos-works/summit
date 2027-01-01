package works.airos.summit.browser

import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.core.SummitCore

/** SyncJni.cpp's part for open tabs (#725). [tabs] is called by it within SummitCore.syncTick, with the profile locked. */
internal object DeviceTabsNative {
  var source: () -> String = { "[]" }
  @JvmStatic fun tabs(): String = source()
  /** Null while open tabs are not synced. */
  @JvmStatic external fun devices(): String?
  @JvmStatic external fun send(device: String, url: String, title: String): String
  @JvmStatic external fun taken(): String?
  @JvmStatic external fun forget(device: String)
  @JvmStatic external fun canSend(url: String): Boolean
}

/** Tabs from Other Devices and Send to Device (#725, core/SyncTabs.h), once Open tabs is on in What to sync. */
class DeviceTabs(private val browser: Browser) {
  class Device(val id: String, val name: String, val platform: String, val updated: Long, val tabs: List<SummitCore.Page>)

  init {
    // No SummitCore call here: the profile is locked while sync asks.
    DeviceTabsNative.source = {
      val list = JSONArray()
      for (tab in browser.tabs) {
        // Private and Tor tabs, off-the-record visits; a page that has not said yet whether it becomes one.
        if (!tab.recorded || tab.container in browser.ownHistories || browser.offTheRecord.asking(tab) || !browser.hasAnswered(tab)) continue
        val url = tab.lastCommittedUrl.ifEmpty { tab.url }
        list.put(JSONArray().put(url).put(tab.title).put(tab.lastUsed))
      }
      list.toString()
    }
  }

  /** Null while open tabs are not synced; the latest first. */
  fun devices(): List<Device>? = DeviceTabsNative.devices()?.let { text ->
    val list = JSONArray(text)
    (0 until list.length()).map { list.getJSONObject(it) }.map { device ->
      val tabs = device.getJSONArray("tabs")
      Device(device.getString("id"), device.getString("name"), device.getString("platform"), device.getLong("updated"),
        (0 until tabs.length()).map { tabs.getJSONArray(it) }.map { SummitCore.Page(it.getString(0), it.getString(1)) })
    }
  }

  /** Whether Send to Device is offered for a page or a link in this tab. */
  fun offered(tab: Tab, url: String) = tab.recorded && tab.container !in browser.ownHistories && DeviceTabsNative.canSend(url)

  fun send(device: Device, url: String, title: String) {
    val wrong = DeviceTabsNative.send(device.id, url, title)
    browser.showBarMessage(Browser.BarMessage(wrong.ifEmpty { "Sending to ${device.name}" }))
    browser.pumpSync()
  }

  fun forget(device: Device) {
    DeviceTabsNative.forget(device.id)
    browser.pumpSync()
  }

  /**
   * In front, after each step of sync, and so soon after a start too, sync locked or not: tabs sent here open behind
   * the shown one, and it says so. Not before the saved tabs are back: the session that is saved here has them.
   */
  internal fun takeSent() {
    if (browser.tabs.isEmpty() || browser.awaitingStartupPage) return
    val sent = JSONArray(DeviceTabsNative.taken() ?: return)
    val opened = mutableListOf<Pair<Tab, JSONObject>>()
    for (i in 0 until sent.length()) {
      val item = sent.getJSONObject(i)
      val tab = browser.newTab(item.getString("url"), select = false, container = null)
      tab.title = item.getString("title")
      opened += tab to item
    }
    browser.saveSession()
    val (first, item) = opened.firstOrNull() ?: return
    val from = item.getString("from").ifEmpty { "another device" }
    val same = opened.all { it.second.getString("from") == item.getString("from") }
    val text = if (opened.size > 1) "${opened.size} tabs from ${if (same) from else "other devices"}"
      else "Tab from $from: ${first.displayTitle}"
    browser.showBarMessage(Browser.BarMessage(text, "Show") { if (first in browser.tabs) browser.select(first) })
  }
}
