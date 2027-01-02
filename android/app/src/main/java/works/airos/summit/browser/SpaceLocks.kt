package works.airos.summit.browser

import android.app.Activity
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.biometrics.BiometricManager
import android.hardware.biometrics.BiometricPrompt
import android.os.CancellationSignal
import android.os.Handler
import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import works.airos.summit.core.SummitCore

/** SpaceLockJni.cpp: core/SpaceLock.h. */
internal object SpaceLockNative {
  @JvmStatic external fun add(space: String): Boolean
  @JvmStatic external fun remove(space: String): Boolean
  @JvmStatic external fun unlock(space: String)
  @JvmStatic external fun lock(space: String): Boolean
  @JvmStatic external fun used()
  @JvmStatic external fun lockUnused(): Boolean
  @JvmStatic external fun delay(): Long
  @JvmStatic external fun minutes(): Int
  @JvmStatic external fun withScreen(): Boolean
  @JvmStatic external fun set(minutes: Int, withScreen: Boolean)
}

/** Asks for the device's fingerprint, face or screen lock; a cancel does nothing. */
internal fun askDevice(activity: Activity, title: String, done: () -> Unit) {
  BiometricPrompt.Builder(activity)
    .setTitle(title)
    .setAllowedAuthenticators(BiometricManager.Authenticators.BIOMETRIC_WEAK or BiometricManager.Authenticators.DEVICE_CREDENTIAL)
    .build()
    .authenticate(CancellationSignal(), activity.mainExecutor, object : BiometricPrompt.AuthenticationCallback() {
      override fun onAuthenticationSucceeded(result: BiometricPrompt.AuthenticationResult) = done()
    })
}

/**
 * Spaces that show only after the device's unlock (#1377, core/SpaceLock.h): on this device, locked at every start, after
 * a time without input and with the screen. It hides them; nothing is encrypted. Which are locked now is in [Spaces].
 */
class SpaceLocks(private val browser: Browser, private val context: Context, private val handler: Handler) {
  /** The space whose lock is being set up or changed (SpaceLockDialog). */
  internal var editing by mutableStateOf<Spaces.Space?>(null)
  private val check = Runnable { run() }
  private var used = 0L
  private var screen: BroadcastReceiver? = null

  /** What belongs to a locked space, or to one that was deleted on another device while it had a lock. */
  fun hides(tab: Tab): Boolean {
    if (!tab.recorded || tab.app != null) return false
    val pin = browser.spaces.pins[tab.pinId]
    return pin?.hidden ?: (tab.space in browser.spaces.shut)
  }

  /** The list of recent apps gets no picture of a space with a lock, open or not. */
  fun guards(tab: Tab?): Boolean {
    val spaces = browser.spaces
    return spaces.current.lock || tab != null && tab.recorded && tab.app == null && spaces.list.any { it.lock && it.id == tab.space } || tab != null && hides(tab)
  }

  /** Locks what was left unused, and waits for the next: at the start, on coming back and when something was unlocked. */
  fun run() {
    handler.removeCallbacks(check)
    if (SpaceLockNative.lockUnused()) changed()
    val delay = SpaceLockNative.delay()
    // The clock of delayed messages stands still while the device sleeps: coming back checks again.
    if (delay >= 0) handler.postDelayed(check, delay * 1000)
    if (screen == null && browser.spaces.list.any { it.lock }) screen = object : BroadcastReceiver() {
      override fun onReceive(context: Context, intent: Intent) {
        if (SpaceLockNative.withScreen() && SpaceLockNative.lock("")) changed()
      }
    }.also { context.registerReceiver(it, IntentFilter(Intent.ACTION_SCREEN_OFF)) }
  }

  /** The person touched or typed something. */
  fun used() {
    val now = SystemClock.uptimeMillis()
    if (now - used < 5000 || browser.spaces.list.none { it.lock && !it.shut }) return
    used = now
    // First what is overdue: this touch may be the first one after the device slept.
    run()
    SpaceLockNative.used()
  }

  private fun changed() {
    browser.spaces.refresh()
    browser.spaceLockChanged()
  }

  private fun ask(title: String, done: () -> Unit) {
    val activity = browser.host ?: return
    if (!browser.deviceSecure()) {
      browser.showBarMessage(Browser.BarMessage("Set a screen lock in Android’s settings first"))
      return
    }
    askDevice(activity, title, done)
  }

  fun add(space: Spaces.Space, done: () -> Unit) = ask("Lock " + space.name) {
    if (SpaceLockNative.add(space.id)) {
      SummitCore.save()
      changed()
      run()
      done()
    }
  }

  fun unlock(space: Spaces.Space, done: () -> Unit = {}) = ask("Unlock " + space.name) {
    SpaceLockNative.unlock(space.id)
    changed()
    run()
    done()
  }

  /** The tabs of spaces that are gone show in the first one again. */
  fun unlockGone() = ask("Unlock the tabs of a deleted space") {
    for (id in browser.spaces.gone) {
      SpaceLockNative.unlock(id)
      SpaceLockNative.remove(id)
    }
    SummitCore.save()
    changed()
  }

  /** Turns the lock off; not while it is shut. */
  fun remove(space: Spaces.Space) {
    if (SpaceLockNative.remove(space.id)) {
      SummitCore.save()
      changed()
    }
  }

  /** Lock This Space: the lock falls shut, or is set up. */
  fun lock(space: Spaces.Space) {
    if (!space.lock) editing = space
    else if (SpaceLockNative.lock(space.id)) changed()
  }

  fun lockAll() {
    if (SpaceLockNative.lock("")) changed()
    else browser.showBarMessage(Browser.BarMessage(if (browser.spaces.list.any { it.lock }) "All spaces with a lock are locked" else "No space has a lock"))
  }

  fun set(minutes: Int, withScreen: Boolean) {
    SpaceLockNative.set(minutes, withScreen)
    SummitCore.save()
    run()
  }
}
