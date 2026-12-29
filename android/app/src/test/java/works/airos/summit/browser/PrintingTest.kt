package works.airos.summit.browser

import org.junit.Assert.assertEquals
import org.junit.Test

class PrintingTest {
  @Test fun wholeLayoutPixels() {
    // Android ISO_A5 landscape. 595.44 × 419.76 pt left a blank second page.
    assertEquals(595.5, sheetPoints(8270), 0.0)
    assertEquals(420.0, sheetPoints(5830), 0.0)
    // US Letter already maps to whole CSS pixels.
    assertEquals(612.0, sheetPoints(8500), 0.0)
    assertEquals(792.0, sheetPoints(11000), 0.0)
  }
}
