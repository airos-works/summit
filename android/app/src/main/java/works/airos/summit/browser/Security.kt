package works.airos.summit.browser

import android.content.Context
import java.io.File
import java.security.KeyStore
import java.security.MessageDigest
import java.security.cert.CertificateFactory
import java.security.cert.X509Certificate

/**
 * How a page's document came (#415): its TLS errors and certificate chain, from the engine
 * (WebPage.getTLSInfo). The address field draws the lock from it, not from the address.
 */
class Connection(val errors: Int, val certificates: List<X509Certificate>) {
  val secure: Boolean get() = errors == 0 && certificates.isNotEmpty()

  /** What is wrong with the certificate, in words (GTlsCertificateFlags). */
  val problems: List<String>
    get() = buildList {
      if (errors and 1 != 0) add("It is not signed by an authority Summit trusts.")
      if (errors and 2 != 0) add("It is not for this site.")
      if (errors and 4 != 0) add("It is not valid yet.")
      if (errors and 8 != 0) add("It has expired.")
      if (errors and 16 != 0) add("It has been revoked.")
      if (errors and 32 != 0) add("It uses an insecure algorithm.")
      if (errors and 64 != 0) add("It could not be checked.")
      // The engine's flag for Certificate Transparency (#408, SoupNetworkSession::certificateNotLoggedErrorSummit).
      if (errors and (1 shl 24) != 0) add("It was not publicly logged as browsers require (Certificate Transparency).")
    }

  companion object {
    fun parse(info: String?): Connection? {
      info ?: return null
      val newline = info.indexOf('\n')
      if (newline < 0) return null
      val errors = info.substring(0, newline).toIntOrNull() ?: return null
      val certificates = runCatching {
        CertificateFactory.getInstance("X.509").generateCertificates(info.substring(newline + 1).byteInputStream())
          .filterIsInstance<X509Certificate>()
      }.getOrDefault(emptyList())
      return Connection(errors, certificates)
    }

    fun sha256(certificate: X509Certificate): String =
      MessageDigest.getInstance("SHA-256").digest(certificate.encoded).joinToString(":") { "%02X".format(it) }
  }
}

/**
 * Settings that only Summit for Android has (not in the shared profile), kept in its own preferences file.
 */
object AndroidSettings {
  const val SAFE_BROWSING = "safeBrowsing"
  /** #480: certificate authorities the person installed (Settings › Security › Encryption) are trusted for pages. */
  const val TRUST_USER_CAS = "trustUserCertificateAuthorities"
  /** #479: private tabs are locked when Summit goes to the background, and open with the device's unlock. */
  const val LOCK_PRIVATE_TABS = "lockPrivateTabs"
  /** #479: screenshots and screen recording of private tabs (blocked unless this is on, as in Chrome). */
  const val PRIVATE_SCREENSHOTS = "privateScreenshots"
  /** #481: Summit looks for a newer build of itself once a day. */
  const val CHECK_FOR_UPDATES = "checkForUpdates"

  private fun preferences(context: Context) = context.getSharedPreferences(Profiles.preferenceName(context, "settings"), Context.MODE_PRIVATE)

  fun flag(context: Context, key: String, default: Boolean = false) = preferences(context).getBoolean(key, default)

  fun setFlag(context: Context, key: String, on: Boolean) = preferences(context).edit().putBoolean(key, on).apply()

  fun long(context: Context, key: String) = preferences(context).getLong(key, 0L)

  fun setLong(context: Context, key: String, value: Long) = preferences(context).edit().putLong(key, value).apply()

  fun string(context: Context, key: String) = preferences(context).getString(key, "").orEmpty()

  fun setString(context: Context, key: String, value: String) = preferences(context).edit().putString(key, value).apply()
}

/**
 * The certificate authorities the person installed, for page loads (#480). Pages trust the authorities Android trusts
 * by default (the network process writes them out when it starts: wpeview's TrustAnchors), without the ones the person
 * installed, as Firefox and Chrome do on Android; someone behind a company's TLS proxy turns this on. The network
 * process reads the marker file when it starts, so a change applies after Summit restarts.
 */
object UserCertificates {
  fun marker(context: Context) = File(context.filesDir, "tls/trust-user-cas")

  /** Writes (or removes) the marker the network process looks for; at start and when the setting changes. */
  fun update(context: Context) {
    val marker = marker(context)
    if (AndroidSettings.flag(context, AndroidSettings.TRUST_USER_CAS)) {
      marker.parentFile?.mkdirs()
      marker.createNewFile()
    } else {
      marker.delete()
    }
  }

  /** How many the person installed (for Settings). */
  fun count(): Int = runCatching {
    KeyStore.getInstance("AndroidCAStore").apply { load(null) }.aliases().toList().count { it.startsWith("user:") }
  }.getOrDefault(0)
}
