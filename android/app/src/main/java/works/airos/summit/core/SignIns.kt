package works.airos.summit.core

import android.app.Activity
import android.app.KeyguardManager
import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.util.Base64
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.credentials.CreatePublicKeyCredentialRequest
import androidx.credentials.CreatePublicKeyCredentialResponse
import androidx.credentials.CredentialManager
import androidx.credentials.GetCredentialRequest
import androidx.credentials.GetPublicKeyCredentialOption
import androidx.credentials.PublicKeyCredential
import androidx.credentials.exceptions.CreateCredentialCancellationException
import androidx.credentials.exceptions.GetCredentialCancellationException
import kotlinx.coroutines.CancellationException
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Profiles
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import java.security.KeyStore
import javax.crypto.AEADBadTagException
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

  // The key that sealed the list is not on this device: a profile from a copy, or Android lost it. Not set by a locked
  // device or a Keystore that fails for the moment.
  @Volatile private var keyLost = false

  /** Starts a new list when the saved one can never be opened again. told: then, on the main thread. */
  fun checkList(told: () -> Unit) {
    Thread({
      if (listUnopenable() && keyLost && setAsideList()) {
        android.util.Log.w("Summit", "the saved sign-ins cannot be opened with this device's key: kept as a file, a new list begins")
        Handler(Looper.getMainLooper()).post(told)
      }
    }, "Saved sign-ins").start()
  }

  // Called from LocalSignIns under its write lock. Missing decryption
  // keys and bad tags fail the read and never create replacement keys.
  @JvmStatic fun protect(seal: Boolean, bytes: ByteArray): ByteArray? {
    try {
      if (lock.isDeviceLocked) return null
      val keys = KeyStore.getInstance(PROVIDER).apply { load(null) }
      val key = keys.getKey(keyAlias, null) as? SecretKey ?: if (seal) createKey() else {
        keyLost = true
        return null
      }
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
    } catch (error: Exception) {
      if (error is AEADBadTagException) keyLost = true
      return null
    } finally {
      bytes.fill(0)
    }
  }

  @JvmStatic external fun attach(view: Long, secure: Boolean)
  /** The view belongs to a tab without passkeys. */
  @JvmStatic external fun without(view: Long)
  @JvmStatic private external fun listUnopenable(): Boolean
  @JvmStatic private external fun setAsideList(): Boolean
  @JvmStatic private external fun answer(request: Long, account: Int, verified: Boolean)
  @JvmStatic private external fun answerProvider(request: Long, json: String)

  class Request(val view: Long, val id: Long, val event: JSONObject) {
    val local = event.optBoolean("local")
    // Older systems ignore origin. Never substitute the app's identity
    // when a site is the relying party.
    val provider = Build.VERSION.SDK_INT >= 34 && event.optString("options").isNotEmpty() &&
      event.optString("clientDataHash").isNotEmpty() && event.optString("origin").isNotEmpty()
  }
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
        return@post
      }
      val request = Request(view, id, data)
      if (!data.optBoolean("allowed") || !active(view) || pending != null || (!request.local && !request.provider))
        answer(id, -1, false)
      else pending = request
    }
  }

  fun finish(request: Request, choice: Int = -1, verified: Boolean = false) {
    if (pending !== request) return
    pending = null
    val allowed = request.local && choice >= 0 && active(request.view) && !lock.isDeviceLocked && (!lock.isDeviceSecure || verified)
    answer(request.id, if (allowed) choice else -1, allowed && verified)
  }

  // Only a click in Summit's native prompt starts this call. Disposing the
  // prompt cancels its coroutine and Android's operation. A late result can
  // never complete a different document's request.
  suspend fun useProvider(activity: Activity, request: Request): Boolean {
    if (pending !== request || !request.provider || !active(request.view) || lock.isDeviceLocked) {
      finish(request)
      return false
    }
    val result = try {
      val options = request.event.getString("options")
      val origin = request.event.getString("origin")
      val hash = Base64.decode(request.event.getString("clientDataHash"), Base64.URL_SAFE)
      require(hash.size == 32)
      val manager = CredentialManager.create(activity)
      if (request.event.getBoolean("create")) {
        val create = CreatePublicKeyCredentialRequest(requestJson = options, clientDataHash = hash, origin = origin)
        (manager.createCredential(activity, create) as? CreatePublicKeyCredentialResponse)?.registrationResponseJson
      } else {
        val option = GetPublicKeyCredentialOption(requestJson = options, clientDataHash = hash)
        val get = GetCredentialRequest(credentialOptions = listOf(option), origin = origin)
        (manager.getCredential(activity, get).credential as? PublicKeyCredential)?.authenticationResponseJson
      }
    } catch (e: CancellationException) {
      throw e
    } catch (_: CreateCredentialCancellationException) {
      finish(request)
      return true
    } catch (_: GetCredentialCancellationException) {
      finish(request)
      return true
    } catch (_: Exception) {
      // Includes providers that do not trust this build of Summit. Keep
      // the choice in the native UI and never retry without the origin.
      return false
    }
    if (pending !== request) return true
    if (!active(request.view) || lock.isDeviceLocked) {
      finish(request)
      return true
    }
    if (result.isNullOrEmpty() || result.length > 262144) return false
    pending = null
    answerProvider(request.id, result)
    return true
  }

  fun cancel(view: Long) {
    pending?.takeIf { it.view == view }?.let { finish(it) }
  }
}
