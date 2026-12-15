package works.airos.summit.browser

import org.junit.Assert.assertEquals
import org.junit.Test

class PermissionsTest {
  @Test fun localConnectionsStartOnThisVisit() {
    for (name in listOf("local-network", "loopback-network")) {
      assertEquals(Permissions.Duration.VISIT, Permissions.defaultDuration(listOf(name), kept = true))
    }
    assertEquals(Permissions.Duration.ALWAYS, Permissions.defaultDuration(listOf("notifications"), kept = true))
  }
}
