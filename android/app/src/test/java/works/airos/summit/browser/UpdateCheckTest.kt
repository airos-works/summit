package works.airos.summit.browser

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class UpdateCheckTest {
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
