package works.airos.summit.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.SpaceLockNative
import works.airos.summit.browser.Tab

/** In place of a page or the cards of a locked space (#1377). The space's name stays, as in the tab screen. */
@Composable
internal fun SpaceLock(browser: Browser, tab: Tab?) {
  val spaces = browser.spaces
  val space = if (tab == null) spaces.current else spaces.list.firstOrNull { it.id == (spaces.pins[tab.pinId]?.space ?: tab.space) }
  Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(24.dp), verticalArrangement = Arrangement.Center,
    horizontalAlignment = Alignment.CenterHorizontally) {
    Icon(SummitIcons.Lock, contentDescription = null, modifier = Modifier.size(48.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
    Spacer(Modifier.height(16.dp))
    Text(if (space == null) "This tab’s space was deleted on another device while it was locked here" else "${space.name} is locked",
      style = MaterialTheme.typography.titleMedium)
    Spacer(Modifier.height(8.dp))
    TextButton(onClick = { if (space == null) browser.spaceLocks.unlockGone() else browser.spaceLocks.unlock(space) }) { Text("Unlock") }
  }
}

/** When the locks of all spaces fall shut, in the dialog and in Settings › Security. */
@Composable
internal fun SpaceLockChoices(browser: Browser, modifier: Modifier = Modifier) {
  // core/SpaceLock.h's kMinutes.
  val choices = listOf(1, 5, 15, 30, 60, 0)
  var minutes by remember { mutableIntStateOf(SpaceLockNative.minutes()) }
  var screen by remember { mutableStateOf(SpaceLockNative.withScreen()) }
  ChoiceRow("Lock spaces after a time without input", choices.map { when (it) { 0 -> "Never"; 1 -> "1 minute"; else -> "$it minutes" } },
    choices.indexOf(minutes).coerceAtLeast(0), modifier) {
    minutes = choices[it]
    browser.spaceLocks.set(minutes, screen)
  }
  Row(modifier.fillMaxWidth().heightIn(min = 48.dp).toggleable(screen, role = Role.Switch) {
    screen = it
    browser.spaceLocks.set(minutes, screen)
  }, verticalAlignment = Alignment.CenterVertically) {
    Text("Lock spaces when the screen turns off", Modifier.weight(1f).padding(end = 12.dp))
    Switch(screen, onCheckedChange = null)
  }
}

/** Gives a space a lock, or changes and takes it off. */
@Composable
internal fun SpaceLockDialog(browser: Browser) {
  val locks = browser.spaceLocks
  val space = locks.editing ?: return
  val dismiss = { locks.editing = null }
  val secure = remember(space) { browser.deviceSecure() }
  AlertDialog(
    onDismissRequest = dismiss,
    title = { Text(if (space.lock) "Lock of ${space.name}" else "Lock ${space.name}?") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        if (!space.lock) {
          if (!secure) Text("This needs a screen lock. Set one in Android’s settings first.", color = MaterialTheme.colorScheme.error,
            modifier = Modifier.padding(bottom = 8.dp))
          Text("Its tabs and pins then show only after your fingerprint, face or screen lock. It is locked at every start.")
          Text("The lock hides them; it encrypts nothing. Pages stay in your history, unless the space’s container has a history of its own. " +
            "Extensions with access to tabs still see them, and your other devices show the synced tabs and pins without a lock.",
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(vertical = 8.dp))
        }
        SpaceLockChoices(browser)
        if (space.lock) TextButton(onClick = { dismiss(); locks.remove(space) }) { Text("Turn the lock off") }
      }
    },
    confirmButton = {
      if (space.lock) TextButton(onClick = dismiss) { Text("Done") }
      else TextButton(enabled = secure, onClick = { locks.add(space) { dismiss() } }) { Text("Lock") }
    },
    dismissButton = if (space.lock) null else ({ TextButton(onClick = dismiss) { Text("Cancel") } }),
  )
}
