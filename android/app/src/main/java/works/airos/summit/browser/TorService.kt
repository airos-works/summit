package works.airos.summit.browser

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.InputStream
import java.net.InetAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.util.concurrent.Executors

/**
 * Tor's state as the app and the page of new Tor tabs show it. [phase]: "stopped", "starting", "connecting", "ready",
 * "failed".
 */
data class TorState(
  val phase: String = "stopped",
  val progress: Int = 0,
  val summary: String = "",
  val warning: String = "",
  val error: String = "",
  val connection: String = "",
  val socksPort: Int = 0,
) {
  val ready: Boolean get() = phase == "ready" && socksPort > 0

  fun json(): String = JSONObject().put("phase", phase).put("progress", progress).put("summary", summary)
    .put("warning", warning).put("error", error).put("connection", connection).toString()
}

/**
 * Summit's own tor for Tor tabs (#357), as air/OS's TorService (#330): tor and lyrebird come with the app
 * (tools/android/build-tor.sh, run from the native library directory), the bridges from assets/tor/bridges.json.
 *
 * tor gets a torrc of core/Tor's (SOCKS and control ports on 127.0.0.1 at ports it picks, cookie authentication,
 * isolation by SOCKS credentials, client only, the bridges of the settings) and Summit's process as its owner: it quits
 * when Summit does, even if Summit is killed, and when Summit's control connection closes. Bootstrap progress comes from
 * STATUS_CLIENT events; tor that makes no progress for a minute after a warning, or for three minutes, failed.
 *
 * [start] and [stop] are called on the main thread, and [onChange] is called there.
 */
class TorService(private val context: Context, private val onChange: (TorState) -> Unit) {
  companion object {
    private const val TAG = "SummitTor"
    private const val SIGTERM = 15
  }

  private val directory = File(Profiles.files(context), "tor")
  private val main = Handler(Looper.getMainLooper())
  /** Starts and stops in order: a start waits until the tor before it is gone. */
  private val worker = Executors.newSingleThreadExecutor { Thread(it, "summit-tor") }
  /** Each start and stop is a new generation: a run whose generation is not the latest stops. */
  @Volatile private var generation = 0
  @Volatile private var socket: Socket? = null
  @Volatile private var process = 0

  var state = TorState()
    private set

  /** Started and not stopped (main thread): it is set at once, the state when tor's thread gets to it. */
  private var wanted = false

  val running: Boolean get() = wanted && state.phase != "failed"

  /** Starts tor with these settings (core Settings' JSON), stopping one that runs. */
  fun start(settings: String) {
    wanted = true
    stopRunning()
    val run = ++generation
    publish(run, TorState("starting", summary = "Starting Tor"))
    worker.execute {
      // The tor of an earlier run, if it left one.
      killTor()
      if (stopped(run)) return@execute
      try {
        runTor(settings, run)
      } catch (e: Exception) {
        Log.w(TAG, "tor failed", e)
        fail(run, TorState("failed"), "Summit could not run tor: ${e.message}")
      }
    }
  }

  /** Stops tor (the last Tor tab closed). */
  fun stop() {
    wanted = false
    stopRunning()
    val run = ++generation
    worker.execute { killTor() }
    publish(run, TorState())
  }

  private fun stopRunning() {
    runCatching { socket?.close() }
  }

  private fun stopped(run: Int) = run != generation

  private fun publish(run: Int, newState: TorState) {
    main.post {
      if (run != generation) return@post
      state = newState
      onChange(newState)
    }
  }

  private fun fail(run: Int, state: TorState, error: String) {
    runCatching { socket?.close() }
    socket = null
    killTor()
    publish(run, state.copy(phase = "failed", error = error, socksPort = 0))
  }

  private fun killTor() {
    val pid = process
    process = 0
    if (pid <= 0) return
    android.os.Process.sendSignal(pid, SIGTERM)
    // tor closes its circuits and goes within a second; then it is made to.
    repeat(40) {
      if (TorNative.reap(pid, false).isNotEmpty()) return
      SystemClock.sleep(50)
    }
    android.os.Process.killProcess(pid)
    TorNative.reap(pid, true)
  }

  private fun logTail(file: File): String = runCatching {
    file.readLines().takeLast(6).joinToString("\n")
  }.getOrDefault("")

  /** The built-in bridges (Tor Browser's, airos-ci summit/tor/bridges.json). */
  fun builtInBridges(): String = runCatching {
    context.assets.open("tor/bridges.json").bufferedReader().use { it.readText() }
  }.getOrDefault("")

  private fun runTor(settings: String, run: Int) {
    var state = TorState("starting", summary = "Starting Tor")
    val bridges = builtInBridges()
    state = state.copy(connection = TorNative.describeConnection(settings, bridges))
    val libraries = File(context.applicationInfo.nativeLibraryDir)
    val tor = File(libraries, "libtor.so")
    val lyrebird = File(libraries, "liblyrebird.so")
    if (!tor.canExecute()) return fail(run, state, "This copy of Summit has no tor (libtor.so).")
    directory.mkdirs()
    val data = File(directory, "Data").apply { mkdirs() }
    val controlPortFile = File(directory, "control-port")
    val cookieFile = File(directory, "control_auth_cookie")
    val logFile = File(directory, "tor.log")
    val paths = JSONObject().put("tor", tor.path).put("lyrebird", if (lyrebird.canExecute()) lyrebird.path else "")
      .put("data", data.path).put("controlPortFile", controlPortFile.path).put("cookieFile", cookieFile.path)
      .put("logFile", logFile.path)
    val torrc = JSONObject(TorNative.torrc(settings, bridges, paths.toString(), android.os.Process.myPid()))
    if (torrc.has("error")) return fail(run, state, androidWords(torrc.getString("error")))
    val torrcFile = File(directory, "torrc")
    val defaults = File(directory, "torrc-defaults")
    controlPortFile.delete()
    logFile.delete()
    torrcFile.writeText(torrc.getString("torrc"))
    defaults.writeText("")
    if (stopped(run)) return
    // tor alone, with this configuration only.
    val pid = TorNative.spawn(arrayOf(tor.path, "-f", torrcFile.path, "--defaults-torrc", defaults.path))
    if (pid <= 0) return fail(run, state, "Summit could not start tor (error ${-pid}).")
    process = pid
    Log.i(TAG, "started tor ($pid) for Tor tabs")

    // The control port, once tor has written where it is.
    var controlPort = 0
    val until = SystemClock.uptimeMillis() + 30_000
    while (SystemClock.uptimeMillis() < until && !stopped(run)) {
      val ended = TorNative.reap(pid, false)
      if (ended.isNotEmpty()) {
        process = 0
        val tail = logTail(logFile)
        return fail(run, state, "tor stopped as it started ($ended)" + if (tail.isEmpty()) "." else ":\n$tail")
      }
      if (controlPortFile.exists()) {
        controlPort = TorNative.listenerPort(runCatching { controlPortFile.readText() }.getOrDefault(""))
        if (controlPort > 0) break
      }
      SystemClock.sleep(100)
    }
    if (stopped(run)) return
    if (controlPort <= 0) return fail(run, state, "tor did not open its control port in time.")
    val connection = try {
      Socket(InetAddress.getByName("127.0.0.1"), controlPort)
    } catch (e: Exception) {
      return fail(run, state, "Summit could not connect to tor's control port.")
    }
    socket = connection
    if (stopped(run)) {
      runCatching { connection.close() }
      return
    }
    connection.soTimeout = 1000
    val control = Control(connection)
    val cookie = runCatching { cookieFile.readBytes() }.getOrDefault(ByteArray(0))
    if (cookie.size != 32 || control.command("AUTHENTICATE " + cookie.joinToString("") { "%02X".format(it) })?.ok != true)
      return fail(run, state, "tor did not accept Summit's control port cookie.")
    // tor goes when this connection closes, whatever happens to Summit.
    control.command("TAKEOWNERSHIP")
    control.command("RESETCONF __OwningControllerProcess")
    if (control.command("SETEVENTS STATUS_CLIENT")?.ok != true)
      return fail(run, state, "tor's control port did not take Summit's commands.")
    val socksPort = control.command("GETINFO net/listeners/socks")?.lines?.firstOrNull()?.let { TorNative.listenerPort(it) } ?: 0
    if (socksPort <= 0) return fail(run, state, "tor did not open its SOCKS port.")

    state = state.copy(phase = "connecting")
    var lastProgress = SystemClock.uptimeMillis()
    fun take(line: String) {
      val text = TorNative.bootstrap(line)
      if (text.isEmpty()) return
      val bootstrap = JSONObject(text)
      val progress = bootstrap.optInt("progress")
      var next = state
      if (progress > next.progress) {
        lastProgress = SystemClock.uptimeMillis()
        next = next.copy(warning = "")
      }
      next = next.copy(progress = maxOf(next.progress, progress))
      bootstrap.optString("summary").takeIf { it.isNotEmpty() }?.let { next = next.copy(summary = it) }
      if (bootstrap.optBoolean("problem") && bootstrap.optString("warning").isNotEmpty())
        next = next.copy(warning = bootstrap.optString("warning"))
      if (next.progress >= 100) next = next.copy(phase = "ready", socksPort = socksPort, warning = "")
      if (next != state) {
        state = next
        publish(run, state)
      }
    }
    control.command("GETINFO status/bootstrap-phase")?.lines?.firstOrNull()?.let { take(it) }
    for (event in control.events) take(event)
    control.events.clear()
    publish(run, state)
    // Events until Summit stops tor (or tor goes).
    while (!stopped(run)) {
      val reply = try {
        control.read()
      } catch (e: SocketTimeoutException) {
        null
      } catch (e: Exception) {
        if (stopped(run)) break
        val tail = logTail(logFile)
        return fail(run, state, "tor stopped" + if (tail.isEmpty()) "." else ":\n$tail")
      }
      reply?.lines?.forEach { take(it) }
      if (state.phase == "connecting") {
        // No progress for a while after tor warned (a blocked network, a bridge that does not answer), or none at
        // all for long: it failed.
        val stalled = SystemClock.uptimeMillis() - lastProgress
        if ((state.warning.isNotEmpty() && stalled > 60_000) || stalled > 180_000) {
          return fail(run, state, if (state.warning.isEmpty()) "tor could not connect to the Tor network."
            else "tor could not connect to the Tor network: ${state.warning}.")
        }
      }
    }
    runCatching { connection.close() }
    socket = null
  }

  /** air/OS's words for its preferences, as they are on Android. */
  private fun androidWords(text: String) = text.replace("Preferences › Privacy › Tor", "Settings › Tor")

  /** One reply of tor's control port (control-spec.txt): its status and lines (data lines joined with '\n'). */
  private class Reply(val status: Int, val lines: List<String>) {
    val ok: Boolean get() = status in 200..299
  }

  /** tor's control connection: commands and their replies, and the asynchronous events (650) that come between. */
  private class Control(private val socket: Socket) {
    private val input: InputStream = socket.getInputStream()
    private val pending = ByteArrayOutputStream()
    /** Event lines that came while a command waited for its reply. */
    val events = mutableListOf<String>()

    /** Sends a command and waits (up to 20 s) for its reply; null when tor did not answer. */
    fun command(line: String): Reply? {
      socket.getOutputStream().apply {
        write((line + "\r\n").toByteArray())
        flush()
      }
      val deadline = SystemClock.uptimeMillis() + 20_000
      while (SystemClock.uptimeMillis() < deadline) {
        val reply = try {
          read()
        } catch (e: SocketTimeoutException) {
          continue
        } catch (e: Exception) {
          return null
        }
        if (reply.status == 650) {
          events += reply.lines
          continue
        }
        return reply
      }
      return null
    }

    /** The next complete reply; a SocketTimeoutException when none came within the socket's timeout. */
    fun read(): Reply {
      val lines = mutableListOf<String>()
      var status = 0
      while (true) {
        val line = readLine()
        if (line.length < 4) {
          if (line.isEmpty()) continue
          return Reply(line.take(3).toIntOrNull() ?: 0, lines)
        }
        status = line.take(3).toIntOrNull() ?: 0
        val text = line.substring(4)
        when (line[3]) {
          ' ' -> {
            lines += text
            return Reply(status, lines)
          }
          '+' -> {
            val data = StringBuilder(text)
            while (true) {
              val dataLine = readLine()
              if (dataLine == ".") break
              data.append('\n').append(if (dataLine.startsWith("..")) dataLine.substring(1) else dataLine)
            }
            lines += data.toString()
          }
          else -> lines += text
        }
      }
    }

    /**
     * A line without its CRLF. What came before a timeout stays for the next call (BufferedReader would lose a partial
     * line).
     */
    private fun readLine(): String {
      while (true) {
        val bytes = pending.toByteArray()
        val end = bytes.indexOf('\n'.code.toByte())
        if (end >= 0) {
          pending.reset()
          pending.write(bytes, end + 1, bytes.size - end - 1)
          return String(bytes, 0, end, Charsets.UTF_8).trimEnd('\r')
        }
        val chunk = ByteArray(4096)
        val got = input.read(chunk)
        if (got < 0) throw java.io.EOFException("tor closed its control port")
        pending.write(chunk, 0, got)
      }
    }
  }
}
