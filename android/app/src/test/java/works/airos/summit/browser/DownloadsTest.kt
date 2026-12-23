package works.airos.summit.browser

import java.io.File
import java.nio.file.Files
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

  @Test fun piecesOfEveryProfileAreFoundAndNothingElse() {
    val cache = Files.createTempDirectory("cache").toFile()
    try {
      assertEquals(emptyList<File>(), Downloads.pieces(cache))
      val pieces = listOf("downloads/1-map", "downloads/1-map.wkdownload", "Profiles/work/downloads/2-map")
      for (path in pieces + listOf("other/1-map", "Profiles/work/other", "map"))
        File(cache, path).apply { parentFile!!.mkdirs() }.writeText("x")
      assertEquals(pieces.map { File(cache, it) }.toSet(), Downloads.pieces(cache).toSet())
    } finally {
      cache.deleteRecursively()
    }
  }
}
