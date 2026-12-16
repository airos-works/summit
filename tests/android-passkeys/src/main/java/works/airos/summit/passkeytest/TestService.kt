package works.airos.summit.passkeytest

import android.app.Activity
import android.app.PendingIntent
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Bundle
import android.os.CancellationSignal
import android.os.OutcomeReceiver
import android.util.Base64
import androidx.credentials.CreatePublicKeyCredentialRequest
import androidx.credentials.CreatePublicKeyCredentialResponse
import androidx.credentials.GetCredentialResponse
import androidx.credentials.GetPublicKeyCredentialOption
import androidx.credentials.PublicKeyCredential
import androidx.credentials.exceptions.ClearCredentialException
import androidx.credentials.exceptions.CreateCredentialException
import androidx.credentials.exceptions.GetCredentialException
import androidx.credentials.provider.BeginCreateCredentialRequest
import androidx.credentials.provider.BeginCreateCredentialResponse
import androidx.credentials.provider.BeginCreatePublicKeyCredentialRequest
import androidx.credentials.provider.BeginGetCredentialRequest
import androidx.credentials.provider.BeginGetCredentialResponse
import androidx.credentials.provider.BeginGetPublicKeyCredentialOption
import androidx.credentials.provider.CallingAppInfo
import androidx.credentials.provider.CreateEntry
import androidx.credentials.provider.CredentialProviderService
import androidx.credentials.provider.PendingIntentHandler
import androidx.credentials.provider.ProviderClearCredentialStateRequest
import androidx.credentials.provider.PublicKeyCredentialEntry
import org.json.JSONObject
import java.security.KeyPair
import java.security.KeyPairGenerator
import java.security.MessageDigest
import java.security.Signature
import java.security.interfaces.ECPublicKey
import java.security.spec.ECGenParameterSpec

// One disposable, in-memory registration for tests/sync/relying_party.py.
// No storage, network, real accounts or automatic selection.
private const val SITE = "localhost"
private const val USER = "sync-fixture"
private var registration: Registration? = null
private fun ByteArray.sha256() = MessageDigest.getInstance("SHA-256").digest(this)
private fun ByteArray.base64() = Base64.encodeToString(this, Base64.NO_WRAP or Base64.NO_PADDING or Base64.URL_SAFE)

class TestService : CredentialProviderService() {
  private fun result(action: String) = PendingIntent.getActivity(this, 0,
    Intent(this, ResultActivity::class.java).setAction(action),
    PendingIntent.FLAG_MUTABLE or PendingIntent.FLAG_ONE_SHOT)

  override fun onClearCredentialStateRequest(request: ProviderClearCredentialStateRequest,
      cancellationSignal: CancellationSignal, callback: OutcomeReceiver<Void?, ClearCredentialException>) {
    callback.onResult(null)
  }

  override fun onBeginCreateCredentialRequest(request: BeginCreateCredentialRequest,
      cancellationSignal: CancellationSignal, callback: OutcomeReceiver<BeginCreateCredentialResponse, CreateCredentialException>) {
    val options = (request as? BeginCreatePublicKeyCredentialRequest)?.let { JSONObject(it.requestJson) }
    val match = options?.optJSONObject("rp")?.optString("id") == SITE &&
      options.optJSONObject("user")?.optString("name") == USER
    callback.onResult(if (match) BeginCreateCredentialResponse(listOf(CreateEntry(USER, result("create"))))
      else BeginCreateCredentialResponse())
  }

  override fun onBeginGetCredentialRequest(request: BeginGetCredentialRequest,
      cancellationSignal: CancellationSignal, callback: OutcomeReceiver<BeginGetCredentialResponse, GetCredentialException>) {
    val entries = request.beginGetCredentialOptions.filterIsInstance<BeginGetPublicKeyCredentialOption>()
      .filter { registration?.matches(JSONObject(it.requestJson)) == true }
      .map { PublicKeyCredentialEntry(this, USER, result("get"), it) }
    callback.onResult(BeginGetCredentialResponse(entries))
  }
}

class ResultActivity : Activity() {
  // Only a userdebug emulator and Summit signed with this same debug
  // certificate can complete a request. Ask AndroidX for the browser origin.
  private fun checkOrigin(caller: CallingAppInfo) {
    val info = packageManager.getPackageInfo(packageName, PackageManager.PackageInfoFlags.of(PackageManager.GET_SIGNING_CERTIFICATES.toLong()))
    val fingerprint = info.signingInfo!!.apkContentsSigners.single().toByteArray().sha256().joinToString(":") { "%02X".format(it) }
    val allow = """{"apps":[{"type":"android","info":{"package_name":"works.airos.summit",
      "signatures":[{"build":"userdebug","cert_fingerprint_sha256":"$fingerprint"}]}}]}"""
    check(caller.getOrigin(allow) == "http://localhost:8809")
  }

  override fun onCreate(state: Bundle?) {
    super.onCreate(state)
    try {
      val result = Intent()
      if (intent.action == "create") {
        val request = checkNotNull(PendingIntentHandler.retrieveProviderCreateCredentialRequest(intent))
        checkOrigin(request.callingAppInfo)
        val option = request.callingRequest as CreatePublicKeyCredentialRequest
        check(option.clientDataHash?.size == 32)
        val options = JSONObject(option.requestJson)
        val user = options.getJSONObject("user")
        check(options.getJSONObject("rp").getString("id") == SITE && user.getString("name") == USER)
        val account = Registration(user.getString("id"))
        PendingIntentHandler.setCreateCredentialResponse(result, CreatePublicKeyCredentialResponse(account.create()))
        registration = account
      } else {
        val request = checkNotNull(PendingIntentHandler.retrieveProviderGetCredentialRequest(intent))
        checkOrigin(request.callingAppInfo)
        val option = request.credentialOptions.single() as GetPublicKeyCredentialOption
        val account = checkNotNull(registration)
        check(account.matches(JSONObject(option.requestJson)))
        val response = account.sign(checkNotNull(option.clientDataHash))
        PendingIntentHandler.setGetCredentialResponse(result, GetCredentialResponse(PublicKeyCredential(response)))
      }
      setResult(RESULT_OK, result)
    } catch (_: Exception) {
      setResult(RESULT_CANCELED)
    }
    finish()
  }
}

private class Registration(private val user: String) {
  private val pair: KeyPair = KeyPairGenerator.getInstance("EC").run {
    initialize(ECGenParameterSpec("secp256r1"))
    generateKeyPair()
  }
  private val id = pair.public.encoded.sha256()
  private val site = SITE.encodeToByteArray().sha256()

  fun matches(options: JSONObject): Boolean {
    if (options.optString("rpId") != SITE) return false
    val list = options.optJSONArray("allowCredentials") ?: return true
    return list.length() == 0 || (0 until list.length()).any { list.getJSONObject(it).optString("id") == id.base64() }
  }

  private fun credential(fields: JSONObject) = JSONObject().put("id", id.base64()).put("rawId", id.base64())
    .put("type", "public-key").put("authenticatorAttachment", "platform").put("response", fields).toString()

  fun create(): String {
    val point = (pair.public as ECPublicKey).w
    fun coordinate(bytes: ByteArray) = (ByteArray(32) + bytes).takeLast(32).toByteArray()
    // COSE EC2 ES256 P-256, 32-byte X and Y.
    val key = "a5010203262001215820".hexToByteArray() + coordinate(point.affineX.toByteArray()) +
      "225820".hexToByteArray() + coordinate(point.affineY.toByteArray())
    val data = site + byteArrayOf(0x41) + ByteArray(4 + 16) + byteArrayOf(0, id.size.toByte()) + id + key
    // A fixed CBOR map with fmt=none, attStmt={} and authData.
    check(data.size < 256)
    val attestation = "a363666d74646e6f6e656761747453746d74a068617574684461746158".hexToByteArray() +
      data.size.toByte() + data
    return credential(JSONObject().put("attestationObject", attestation.base64()))
  }

  fun sign(hash: ByteArray): String {
    check(hash.size == 32)
    val data = site + byteArrayOf(1, 0, 0, 0, 0)
    val signature = Signature.getInstance("SHA256withECDSA").run {
      initSign(pair.private)
      update(data)
      update(hash)
      sign()
    }
    return credential(JSONObject().put("authenticatorData", data.base64()).put("userHandle", user)
      .put("signature", signature.base64()))
  }
}
