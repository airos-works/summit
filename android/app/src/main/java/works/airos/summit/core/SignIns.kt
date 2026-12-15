package works.airos.summit.core

import android.app.KeyguardManager
import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Profiles
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/** Device protection of Summit's own sign-ins. No credentials or
 * encryption keys from Android Autofill services are requested. */
object SignIns {
  private const val PROVIDER = "AndroidKeyStore"
  private lateinit var keyAlias: String
  private lateinit var lock: KeyguardManager

  fun initialize(context: Context) {
    // Profiles are fixed for the process lifetime. The default profile
    // keeps its original alias. Each other profile has an independent key.
    keyAlias = Profiles.preferenceName(context, "works.airos.summit.signins.v1")
    lock = context.getSystemService(KeyguardManager::class.java)
  }

  private fun createKey(): SecretKey {
    val options = KeyGenParameterSpec.Builder(keyAlias, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
      .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
      .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
      .setKeySize(256)
    // Before Android 15 the system could lose such keys when a screen
    // lock was removed. Check KeyguardManager on all supported releases.
    if (Build.VERSION.SDK_INT >= 35) options.setUnlockedDeviceRequired(true)
    return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, PROVIDER).run {
      init(options.build())
      generateKey()
    }
  }

  // Called from LocalSignIns under its write lock. Missing decryption
  // keys and bad tags fail the read and never create replacement keys.
  @JvmStatic fun protect(seal: Boolean, bytes: ByteArray): ByteArray? {
    try {
      if (lock.isDeviceLocked) return null
      val keys = KeyStore.getInstance(PROVIDER).apply { load(null) }
      val key = keys.getKey(keyAlias, null) as? SecretKey ?: if (seal) createKey() else return null
      val cipher = Cipher.getInstance("AES/GCM/NoPadding")
      if (seal) {
        cipher.init(Cipher.ENCRYPT_MODE, key)
        if (cipher.iv.size != 12) return null
      } else {
        if (bytes.size <= 28) return null
        cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, bytes, 0, 12))
      }
      cipher.updateAAD(keyAlias.encodeToByteArray())
      return if (seal) cipher.iv + cipher.doFinal(bytes) else cipher.doFinal(bytes, 12, bytes.size - 12)
    } catch (_: Exception) {
      return null
    } finally {
      bytes.fill(0)
    }
  }

  @JvmStatic external fun attach(view: Long, secure: Boolean)
  @JvmStatic private external fun answer(request: Long, account: Int, verified: Boolean)

  data class Request(val view: Long, val id: Long, val event: JSONObject)
  var pending by mutableStateOf<Request?>(null)
    private set
  private val main = Handler(Looper.getMainLooper())

  private fun active(view: Long): Boolean {
    val browser = Browser.instanceOrNull() ?: return false
    val tab = browser.visibleTab ?: return false
    return !tab.private && !tab.tor && tab.page?.engineHandle == view
  }

  // Leave the engine's request callback before replying to it.
  @JvmStatic fun request(view: Long, id: Long, event: String) {
    main.post {
      val data = JSONObject(event)
      if (data.optBoolean("withdrawn")) {
        if (pending?.id == id) pending = null
      } else if (!data.optBoolean("allowed") || !active(view) || pending != null) answer(id, -1, false)
      else pending = Request(view, id, data)
    }
  }

  fun finish(request: Request, choice: Int = -1, verified: Boolean = false) {
    if (pending !== request) return
    pending = null
    val allowed = choice >= 0 && active(request.view) && !lock.isDeviceLocked && (!lock.isDeviceSecure || verified)
    answer(request.id, if (allowed) choice else -1, allowed && verified)
  }

  fun cancel(view: Long) {
    pending?.takeIf { it.view == view }?.let { finish(it) }
  }
}
