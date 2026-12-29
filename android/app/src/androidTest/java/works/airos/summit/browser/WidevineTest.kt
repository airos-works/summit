package works.airos.summit.browser

import android.media.MediaCrypto
import android.media.MediaDrm
import android.media.NotProvisionedException
import android.util.Base64
import androidx.test.platform.app.InstrumentationRegistry
import java.net.URL
import java.util.UUID
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.TimeUnit
import javax.net.ssl.HttpsURLConnection
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

/** Native control for the web test. Opt in explicitly because this can provision the device. */
class WidevineTest {
  @Test fun streamingLicense() {
    assumeTrue(InstrumentationRegistry.getArguments().getString("widevine") == "true")
    val uuid = UUID.fromString("edef8ba9-79d6-4ace-a3c8-27dcd51d21ed")
    assertTrue("Device has no Widevine provider", MediaDrm.isCryptoSchemeSupported(uuid, "video/mp4"))
    // Google Shaka demo's Angel One AVC track. Only the public PSSH and expected KID.
    val init = Base64.decode("AAAAPnBzc2gAAAAA7e+LqXnWSs6jyCfc1R0h7QAAAB4iFnNoYWthX2NlYzJmNjRhYTc4OTBhMTFI49yVmwY=", Base64.DEFAULT)
    val kid = UUID.fromString("800aacaa-5229-58ae-8880-62b5695db6bf")
    val expected = java.nio.ByteBuffer.allocate(16).putLong(kid.mostSignificantBits).putLong(kid.leastSignificantBits).array()
    MediaDrm(uuid).use { drm ->
      // Match the NDK provider selection even when the phone defaults to L1.
      if (drm.getPropertyString("securityLevel") != "L3")
        drm.setPropertyString("securityLevel", "L3")
      assertEquals("L3", drm.getPropertyString("securityLevel"))
      val session = try {
        drm.openSession()
      } catch (_: NotProvisionedException) {
        val request = drm.provisionRequest
        drm.provideProvisionResponse(post(request.defaultUrl, "application/json",
          JSONObject().put("signedRequest", String(request.data)).toString().toByteArray()))
        drm.openSession()
      }
      try {
        assertEquals(MediaDrm.SECURITY_LEVEL_SW_SECURE_CRYPTO, drm.getSecurityLevel(session))
        val usable = ArrayBlockingQueue<Boolean>(1)
        drm.setOnKeyStatusChangeListener({ _, id, statuses, _ ->
          if (id.contentEquals(session) && statuses.any { it.keyId.contentEquals(expected) && it.statusCode == MediaDrm.KeyStatus.STATUS_USABLE })
            usable.offer(true)
        }, null)
        val request = drm.getKeyRequest(session, init, "video/mp4", MediaDrm.KEY_TYPE_STREAMING, null)
        drm.provideKeyResponse(session, post("https://proxy.uat.widevine.com/proxy", "application/octet-stream", request.data))
        assertEquals("No usable video key", true, usable.poll(10, TimeUnit.SECONDS))
        val crypto = MediaCrypto(uuid, session)
        try {
          assertFalse("Playback requires protected output", crypto.requiresSecureDecoderComponent("video/avc"))
        } finally {
          crypto.release()
        }
      } finally {
        drm.closeSession(session)
      }
    }
  }

  private fun post(address: String, type: String, body: ByteArray): ByteArray {
    val server = URL(address).openConnection() as HttpsURLConnection
    try {
      server.instanceFollowRedirects = false
      server.connectTimeout = 10000
      server.readTimeout = 15000
      server.requestMethod = "POST"
      server.doOutput = true
      server.setRequestProperty("Content-Type", type)
      server.outputStream.use { it.write(body) }
      assertEquals(server.url.host, 200, server.responseCode)
      return server.inputStream.use { it.readNBytes(1024 * 1024) }
    } finally {
      server.disconnect()
    }
  }
}
