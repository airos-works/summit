package works.airos.summit.browser

import org.junit.Assert.*
import org.junit.Test
import org.wpewebkit.wpeview.WPEResourceError.*

class ProxyCheckTest {
  @Test fun connectionRefused() {
    val message = "Could not connect to proxy server 127.0.0.1: Connection refused"
    assertNull(proxyFailure(ERROR_CONNECT, message) { "" })
    for (scheme in listOf("http", "https", "socks5", "socks5h"))
      assertEquals("proxy", proxyFailure(ERROR_CONNECT, message) { "$scheme://127.0.0.1:8000" })
    assertEquals("byproxy", proxyFailure(ERROR_CONNECT, "Connection refused through SOCKSv5 proxy.") { "socks5h://proxy:1080" })
    assertEquals("byproxy", proxyFailure(ERROR_PROXY_TUNNEL, "") { error("already known") })
  }

  @Test fun lookupAndTimeout() {
    assertNull(proxyFailure(ERROR_HOST_LOOKUP, "Secure DNS is unavailable") { error("own error page") })
    assertNull(proxyFailure(ERROR_HOST_LOOKUP, "") { "socks5://proxy:1080" })
    assertEquals("proxy", proxyFailure(ERROR_HOST_LOOKUP, "") { "socks5h://proxy:1080" })
    assertEquals("proxy", proxyFailure(ERROR_TIMEOUT, "Could not connect to proxy server proxy") { "http://proxy:8000" })
    assertNull(proxyFailure(ERROR_TIMEOUT, "Read timed out") { "http://proxy:8000" })
    assertNull(proxyFailure(ERROR_FAILED_SSL_HANDSHAKE, "") { error("certificate") })
  }
}
