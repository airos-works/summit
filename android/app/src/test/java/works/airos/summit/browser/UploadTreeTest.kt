package works.airos.summit.browser

import org.junit.Assert.*
import org.junit.Test

class UploadTreeTest {
  @Test fun pathsAreRelativeAndDirectoryCyclesEnd() {
    val tree = UploadTree("Photos", "root")
    assertEquals("" to "root", tree.nextDirectory())
    tree.add("", "Album 1", "album", true)
    tree.add("", ".hidden", "hidden", true)
    val parent = tree.nextDirectory()!!.first
    tree.add(parent, "back", "root", true)
    repeat(300) { tree.add(parent, "$it%.jpg", "id:$it", false) }
    tree.add(parent, ".secret", "secret", false)
    assertNull(tree.nextDirectory())
    assertEquals(300, tree.files.size)
    assertEquals("Album 1/299%.jpg" to "id:299", tree.files.last())
  }

  @Test fun ambiguousAndUnsafeNamesAreRejected() {
    val tree = UploadTree("Photos", "root")
    for (part in listOf("", ".", "..", "../other", "/file", "x\\y", "a\u0000b")) {
      assertTrue(runCatching { UploadTree(part, "root") }.isFailure)
      assertTrue(runCatching { tree.add("", part, "file", false) }.isFailure)
    }
    tree.add("", "photo", "first", false)
    assertTrue(runCatching { tree.add("", "photo", "second", false) }.isFailure)
  }
}
