package works.airos.summit.browser

import org.junit.Assert.assertEquals
import org.junit.Test

class CallMicrophoneTest {
  @Test fun onlyOneOrdinaryCallerCanNameTheSite() {
    val ordinary = Tab(1, false, "https://call.example/private-path")
    val hidden = Tab(2, true, "https://private.example/")
    val tor = Tab(3, false, "https://private.onion/", tor = true)
    ordinary.url = "https://pending.example/"
    assertEquals("call.example can hear you", microphoneNotice(listOf(ordinary)) {
      java.net.URI(it).host
    })
    for (tab in listOf(hidden, tor)) {
      assertEquals("A page can hear you", microphoneNotice(listOf(tab)) { error("read private URL") })
      assertEquals("Pages can hear you", microphoneNotice(listOf(ordinary, tab)) { error("read URL") })
    }
  }
}
