package works.airos.summit.browser

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.content.Context
import android.os.Build
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.io.File
import java.io.InputStream
import org.json.JSONObject
import works.airos.summit.BuildConfig
import works.airos.summit.core.SummitCore

object CrashNative {
  @JvmStatic external fun report(signal: Int, exception: String, frames: String, version: String, system: String): String
}

/**
 * After a crash of Summit itself, the next start asks once whether to send a report (#956, core/CrashReport.h). Android
 * keeps the last crashes of an app: for one in native code, what debuggerd found, of which only the code's places are
 * read here. An exception in Java or Kotlin leaves a note of its own ([watch]) with its class and places, not its
 * message, which may name an address. Nothing leaves the device before the person opens the form.
 */
class CrashReports(private val context: Context) {
  companion object {
    private const val TAG = "Summit"
    private const val SEEN = "lastCrashSeen"
    private const val MOST_FRAMES = 64

    private fun note(context: Context) = File(context.noBackupFilesDir, "crash.note")

    fun watch(context: Context) {
      val system = Thread.getDefaultUncaughtExceptionHandler()
      Thread.setDefaultUncaughtExceptionHandler { thread, error ->
        runCatching {
          val cause = generateSequence(error) { it.cause }.take(16).last()
          note(context).writeText((listOf(BuildConfig.VERSION_NAME, cause.javaClass.name) +
            cause.stackTrace.take(MOST_FRAMES).map { it.toString() }).joinToString("\n"))
        }
        system?.uncaughtException(thread, error)
      }
    }
  }

  class Report(text: JSONObject) {
    val title: String = text.getString("title")
    val question: String = text.getString("question")
    val send: String = text.getString("send")
    val dontSend: String = text.getString("dontSend")
    val neverAsk: String = text.getString("neverAsk")
    val text: String = text.getString("text")
    val form: String = text.getString("form")
  }

  /** The report to ask about. */
  var report by mutableStateOf<Report?>(null)

  fun look() {
    val file = note(context)
    val lines = runCatching { file.takeIf { it.isFile }?.readLines() }.getOrNull()
    file.delete()
    val seen = AndroidSettings.long(context, SEEN)
    val crash = runCatching {
      context.getSystemService(ActivityManager::class.java).getHistoricalProcessExitReasons(null, 0, 16).firstOrNull {
        it.processName == context.packageName && it.timestamp > seen &&
          (it.reason == ApplicationExitInfo.REASON_CRASH_NATIVE || it.reason == ApplicationExitInfo.REASON_CRASH)
      }
    }.getOrNull()
    AndroidSettings.setLong(context, SEEN, System.currentTimeMillis())
    // The first start with this in it does not ask about a crash of long ago.
    if (crash == null || seen == 0L || !SummitCore.flag("askAfterCrash")) return
    val system = "Android ${Build.VERSION.RELEASE}, ${Build.SUPPORTED_ABIS.first()}, ${Build.MANUFACTURER} ${Build.MODEL}"
    val updated = runCatching { context.packageManager.getPackageInfo(context.packageName, 0).lastUpdateTime }.getOrDefault(0)
    val version = BuildConfig.VERSION_NAME + if (updated > crash.timestamp) " (updated after the crash)" else ""
    val found = runCatching {
      if (crash.reason == ApplicationExitInfo.REASON_CRASH) {
        if (lines == null || lines.size < 2) CrashNative.report(0, "of an unknown kind", "", version, system)
        else CrashNative.report(0, lines[1], lines.drop(2).joinToString("\n"), lines[0], system)
      } else {
        val tombstone = crash.traceInputStream?.use { Tombstone.read(it) }
        CrashNative.report(tombstone?.signal ?: crash.status, "", tombstone?.frames.orEmpty().joinToString("\n"), version, system)
      }
    }.onFailure { Log.w(TAG, "a crash report: $it") }.getOrNull() ?: return
    report = Report(JSONObject(found))
  }

  fun neverAsk() {
    SummitCore.setSetting("askAfterCrash", "false")
    SummitCore.save()
  }

  /**
   * What debuggerd writes of a crash (system/core/debuggerd/proto/tombstone.proto): only the signal's number, and the
   * crashed thread's code places by file. Its memory, registers and messages are passed over.
   */
  private class Tombstone(val signal: Int, val frames: List<String>) {
    companion object {
      fun read(input: InputStream): Tombstone {
        val bytes = input.readNBytes(8 * 1024 * 1024)
        var thread = 0L
        var signal = 0L
        val threads = HashMap<Long, IntRange>()
        fields(bytes, bytes.indices) { field, number, part ->
          when (field) {
            6 -> thread = number
            10 -> fields(bytes, part) { inner, value, _ -> if (inner == 1) signal = value }
            16 -> {
              var id = 0L
              var body = IntRange.EMPTY
              fields(bytes, part) { inner, value, content -> if (inner == 1) id = value else if (inner == 2) body = content }
              threads[id] = body
            }
          }
        }
        val frames = ArrayList<String>()
        fields(bytes, threads[thread] ?: IntRange.EMPTY) { field, _, part ->
          if (field == 4 && frames.size < MOST_FRAMES) {
            var place = 0L
            var file = ""
            fields(bytes, part) { inner, value, content ->
              if (inner == 1) place = value else if (inner == 6) file = String(bytes, content.first, content.count())
            }
            // A library in the package is "…/base.apk!libsummit.so".
            val name = file.substringAfterLast('/').substringAfterLast('!').replace(Regex("[^A-Za-z0-9._+-]"), "?").take(80)
            frames += if (name.isEmpty() || file.startsWith("[")) "(no file)" else "$name+0x${place.toString(16)}"
          }
        }
        return Tombstone(signal.toInt(), frames)
      }

      /** The fields of a protocol buffers message: its number, and the value or where the content is. */
      private fun fields(bytes: ByteArray, range: IntRange, each: (Int, Long, IntRange) -> Unit) {
        var at = range.first
        val end = range.last + 1
        fun number(): Long {
          var value = 0L
          var shift = 0
          while (true) {
            check(at < end && shift < 64)
            val byte = bytes[at++].toInt()
            value = value or ((byte and 0x7f).toLong() shl shift)
            if (byte >= 0) return value
            shift += 7
          }
        }
        while (at < end) {
          val key = number()
          val field = (key ushr 3).toInt()
          when ((key and 7).toInt()) {
            0 -> each(field, number(), IntRange.EMPTY)
            1 -> at += 8
            5 -> at += 4
            2 -> {
              val length = number()
              check(length >= 0 && length <= end - at)
              each(field, 0, at until at + length.toInt())
              at += length.toInt()
            }
            else -> error("not a tombstone")
          }
        }
      }
    }
  }
}
