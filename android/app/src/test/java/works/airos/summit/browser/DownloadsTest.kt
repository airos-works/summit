package works.airos.summit.browser

import org.junit.Assert.*
import org.junit.Test

class DownloadsTest {
  @Test fun progressWorksWithUnknownLengthsAndLargeFiles() {
    val item = Downloads.Item("map", "")
    item.received = 3_000_000_000L
    assertNull(item.progress)
    item.total = -1
    assertNull(item.progress)
    item.total = 6_000_000_000L
    assertEquals(0.5f, item.progress)
    item.total = 2_000_000_000L
    assertEquals(1f, item.progress)
  }

  @Test fun displayThePublishedNameAfterSaving() {
    val item = Downloads.Item("notes.txt", "")
    item.id = 2
    item.path = "/Download/notes.txt (1)"
    assertEquals("notes.txt", item.displayName)
    item.state = "done"
    assertEquals("notes.txt (1)", item.displayName)
    assertEquals("notes.txt", item.name)
  }

  @Test fun onlyShowTransfersInTheirOwnUnlockedContext() {
    val regular = Downloads.Item("map", "")
    val private = Downloads.Item("map", "", private = true)
    assertTrue(regular.visibleIn(privateTab = false, privateLocked = true))
    assertFalse(regular.visibleIn(privateTab = true, privateLocked = false))
    assertFalse(private.visibleIn(privateTab = false, privateLocked = false))
    assertFalse(private.visibleIn(privateTab = true, privateLocked = true))
    assertTrue(private.visibleIn(privateTab = true, privateLocked = false))
  }
}
