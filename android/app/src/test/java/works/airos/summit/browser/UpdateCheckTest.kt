package works.airos.summit.browser

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class UpdateCheckTest {
  @Test fun automaticChecksSurviveRestartsAndClockChanges() {
    val day = 86_400_000L
    val now = 10 * day
    val first = UpdateCheck.deadline(now, 0, 0) { 120 }
    assertEquals(now + 120_000, first)
    for (later in listOf(now + 1, first, first + day))
      assertEquals(first, UpdateCheck.deadline(later, 0, first) { error("deadline moved") })
    val next = UpdateCheck.deadline(first, first, 0) { 3599 }
    assertEquals(first + day + 3_599_000, next)
    assertEquals(next, UpdateCheck.deadline(first + day, first, next) { error("second check moved") })
    // A manual check invalidates an older deadline. A clock correction
    // or corrupt future deadline cannot suppress automatic checks.
    assertEquals(first + day + 120_000, UpdateCheck.deadline(first, first, first) { 120 })
    assertEquals(first, UpdateCheck.deadline(now, first, next) { 120 })
    assertEquals(first, UpdateCheck.deadline(now, 0, Long.MAX_VALUE) { 120 })
  }

  @Test fun onlyPublishedSideloadApksOutsidePlayCanUpdate() {
    assertTrue(UpdateCheck.supportsUpdates("sideload", 41, false))
    assertFalse(UpdateCheck.supportsUpdates("sideload", 41, true))
    assertFalse(UpdateCheck.supportsUpdates("sideload", 1, false))
    for (type in listOf("release", "debug", "unknown"))
      assertFalse(UpdateCheck.supportsUpdates(type, 41, false))
  }

  @Test fun versionCodesMatchTheSignedCommitMinute() {
    assertEquals(29953908L, UpdateCheck.versionCode("0.1.0.git20261214.0748"))
    assertEquals(29953909L, UpdateCheck.versionCode("0.1.0.git20261214.0749"))
    assertEquals(29953907L, UpdateCheck.versionCode("0.1.0.git20261214.0747"))
  }

  @Test fun rejectsInvalidDatesAndExtraText() {
    for (suffix in listOf("20260229.0000", "20260131.2400", "20261214.0760", "20261214.0748.apk", "../file", ""))
      assertNull(UpdateCheck.versionCode("0.1.0.git$suffix"))
    assertNull(UpdateCheck.versionCode("version 0.1.0.git20261214.0748"))
  }
}
