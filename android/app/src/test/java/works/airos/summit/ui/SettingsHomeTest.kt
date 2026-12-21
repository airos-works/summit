package works.airos.summit.ui

import org.junit.Assert.*
import org.junit.Test

class SettingsHomeTest {
  @Test fun findNestedSettingsByTitleAndKeywords() {
    assertTrue(SettingsPage.entries.all { it.matches("  ") })
    assertTrue(SettingsPage.Tabs.matches("motion   REDUCE"))
    assertTrue(SettingsPage.Network.matches("dns"))
    assertTrue(SettingsPage.Blocking.matches("ads filter lists"))
    assertFalse(SettingsPage.Network.matches("dns bookmarks"))
  }
}
