package works.airos.summit.browser

/** libsummit's Tor bridge (cpp/TorJni.cpp): core/Tor, the engine's Tor session and starting tor. */
object TorNative {
  init {
    System.loadLibrary("summit")
  }

  /** Whether the engine can make a session the Tor session: without it Summit offers no Tor tabs. */
  @JvmStatic external fun engineSupportsTor(): Boolean
  /** Makes the network session the Tor session ([engineSettings]' JSON), or an ordinary one ("") again. */
  @JvmStatic external fun setSessionTor(session: Long, settings: String): Boolean
  /** The session's settings: tor's SOCKS port (0: not ready, nothing loads), the secret, {"site": generation}. */
  @JvmStatic external fun engineSettings(port: Int, secret: String, generations: String): String
  @JvmStatic external fun newSecret(): String
  /** {"torrc": text} or {"error": why}. */
  @JvmStatic external fun torrc(settings: String, bridges: String, paths: String, owningProcess: Int): String
  /** A bootstrap line's {"progress", "summary", "problem", "warning"}, or "". */
  @JvmStatic external fun bootstrap(line: String): String
  @JvmStatic external fun listenerPort(text: String): Int
  /** The page of new Tor tabs (summit:tor) for tor's state. */
  @JvmStatic external fun page(state: String, token: String): String
  /** A link of that page: {"action", "token"}, or "". */
  @JvmStatic external fun pageLink(url: String): String
  @JvmStatic external fun isOnionHost(host: String): Boolean
  /** An http(s) URL for typed text that names an onion site, or "". */
  @JvmStatic external fun onionAddress(typed: String): String
  /** The onion address a page's Onion-Location header offers, or "". */
  @JvmStatic external fun onionLocationOffer(pageUrl: String, header: String): String
  @JvmStatic external fun describeConnection(settings: String, bridges: String): String
  /** [{"id", "label"}]. */
  @JvmStatic external fun bridgeChoices(): String
  @JvmStatic external fun normalizeSettings(settings: String): String
  /** {"count": usable lines, "errors": [...]}. */
  @JvmStatic external fun checkBridges(text: String): String
  /** Starts a program: its process id, or -errno. */
  @JvmStatic external fun spawn(arguments: Array<String>): Int
  /** "" while the process runs, else how it ended. */
  @JvmStatic external fun reap(process: Int, block: Boolean): String
}
