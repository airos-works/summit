package works.airos.summit.browser

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import works.airos.summit.core.SummitCore
import java.net.Proxy
import java.net.URL
import java.util.concurrent.Executors
import javax.net.ssl.HttpsURLConnection

/** Blend in (#549). Keep only the current VPN's approximate time zone, in memory. */
class VpnTimeZone(context: Context, private val changed: () -> Unit) {
  private val connectivity = context.getSystemService(ConnectivityManager::class.java)
  private val main = Handler(Looper.getMainLooper())
  private val worker = Executors.newSingleThreadExecutor()
  private var network: Network? = null
  @Volatile private var generation = 0
  var checking by mutableStateOf(false)
    private set
  var status by mutableStateOf("")
    private set
  private var zone = ""

  private fun vpn(): Network? {
    val current = connectivity?.activeNetwork ?: return null
    val capabilities = connectivity.getNetworkCapabilities(current) ?: return null
    return current.takeIf { capabilities.hasTransport(NetworkCapabilities.TRANSPORT_VPN) }
  }

  // Run on the main thread. Keep an earlier result only for the same network.
  // Proxy sessions may have a different exit from the device VPN.
  fun update(enabled: Boolean, direct: Boolean, refresh: Boolean = false): String {
    val active = if (enabled && direct) vpn() else null
    if (active != null && active == network && !refresh) return zone
    network = active
    val request = ++generation
    zone = ""
    checking = active != null
    status = when {
      !enabled -> ""
      !direct -> "A proxy is in use. Keeping the device time zone."
      active == null -> "Waiting for a VPN connection."
      else -> "Checking the VPN exit…"
    }
    if (active == null) return ""
    worker.execute {
      if (request != generation) return@execute
      val result = runCatching { if (vpn() == active) lookup(active) else "" }.getOrDefault("")
      main.post {
        if (request != generation) return@post
        checking = false
        if (vpn() == active) {
          zone = result
          status = if (zone.isEmpty()) "Couldn’t check the exit. Keeping the device time zone."
            else "Estimated time zone: $zone"
        }
        changed()
      }
    }
    return ""
  }

  private fun lookup(active: Network): String {
    // Pin even DNS to this VPN. Never fall back to a direct connection
    // on another network, follow redirects, or put the response on disk.
    val url = URL("https://vpn-api.proton.me/vpn/v1/location")
    val connection = active.openConnection(url, Proxy.NO_PROXY) as HttpsURLConnection
    try {
      connection.connectTimeout = 6000
      connection.readTimeout = 6000
      connection.useCaches = false
      connection.instanceFollowRedirects = false
      connection.setRequestProperty("User-Agent", SummitCore.backgroundUserAgent())
      connection.setRequestProperty("Accept", "application/json")
      if (connection.responseCode != 200) return ""
      val bytes = connection.inputStream.use { it.readNBytes(8193) }
      if (bytes.size > 8192) return ""
      val location = JSONObject(String(bytes, Charsets.UTF_8))
      if (location.optInt("Code") != 1000) return ""
      return SummitCore.exitTimeZone(location.optString("Country"), location.optDouble("Lat"), location.optDouble("Long"))
    } finally {
      connection.disconnect()
    }
  }
}
