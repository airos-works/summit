package works.airos.summit.browser

import org.wpewebkit.wpeview.WPEResourceError

/** Which peer failed, before WebKit displays its own error page (#923).
 * Only the device connects to the proxy. The proxy connects to the site. */
internal fun proxyFailure(code: Int, description: String, route: () -> String): String? {
  if (code == WPEResourceError.ERROR_PROXY_TUNNEL) return "byproxy"
  if (code != WPEResourceError.ERROR_CONNECT && code != WPEResourceError.ERROR_HOST_LOOKUP &&
    code != WPEResourceError.ERROR_TIMEOUT) return null
  if (description.startsWith("Secure DNS is unavailable")) return null
  val proxy = route()
  if (proxy.isEmpty()) return null
  // Android's GLib uses CONNECTION_REFUSED for both a refused socket and a SOCKS reply.
  if (proxy.startsWith("socks") && description.contains("through SOCKS")) return "byproxy"
  // With local resolution a SOCKS destination can fail lookup on this device.
  if (code == WPEResourceError.ERROR_HOST_LOOKUP && proxy.startsWith("socks5://")) return null
  if (code == WPEResourceError.ERROR_TIMEOUT && !description.startsWith("Could not connect to proxy server")) return null
  return "proxy"
}
