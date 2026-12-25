package works.airos.summit.ui

import android.app.Activity
import android.os.CancellationSignal
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.launch
import works.airos.summit.browser.Browser
import works.airos.summit.core.SignIns

internal fun displayAccount(text: String): String =
  text.replace('\n', ' ').filterNot { it.isISOControl() || it.category == CharCategory.FORMAT }.take(120)

@Composable
internal fun PasskeyDialog(browser: Browser, request: SignIns.Request, visible: Boolean) {
  if (!visible) {
    LaunchedEffect(request) { SignIns.finish(request) }
    return
  }
  key(request.id) {
    val activity = LocalContext.current as Activity
    val event = request.event
    val create = event.getBoolean("create")
    val site = displayAccount(event.getString("site"))
    val accounts = event.getJSONArray("accounts")
    val signal = remember { CancellationSignal() }
    val scope = rememberCoroutineScope()
    var checking by remember { mutableStateOf(false) }
    var providerUnavailable by remember { mutableStateOf(false) }
    var selected by remember { mutableStateOf(if (request.local) 0 else -1) }
    val android = selected == -1
    val settled = settled(request)
    DisposableEffect(request) { onDispose { signal.cancel() } }
    AlertDialog(
      onDismissRequest = { SignIns.finish(request) },
      title = { Text(if (create) "Create a passkey for $site?" else "Sign in to $site with a passkey?") },
      text = {
        Column(Modifier.verticalScroll(rememberScrollState())) {
          Text("Requested by " + displayAccount(event.getString("origin")))
          if (create) {
            Text("Account " + displayAccount(event.getString("user")), modifier = Modifier.padding(vertical = 8.dp))
            if (request.local && request.provider) {
              Row(Modifier.fillMaxWidth().clickable(enabled = !checking) { selected = 0 },
                verticalAlignment = Alignment.CenterVertically) {
                RadioButton(selected = !android, onClick = null, modifier = Modifier.padding(12.dp))
                Text("Summit")
              }
            }
            if (!android) {
              if (event.getBoolean("replaces")) Text("This will replace the passkey for this account.")
              Text(if (event.getBoolean("backup")) "Summit will back up this passkey to your encrypted sync vault."
                   else "This passkey will stay on this device.")
            }
          } else {
            for (index in 0 until accounts.length()) {
              Row(Modifier.fillMaxWidth().clickable(enabled = !checking) { selected = index },
                verticalAlignment = Alignment.CenterVertically) {
                RadioButton(selected = selected == index, onClick = null, modifier = Modifier.padding(12.dp))
                Text(displayAccount(accounts.getString(index)).ifEmpty { "Account " + (index + 1) })
              }
            }
          }
          if (request.provider) {
            Row(Modifier.fillMaxWidth().clickable(enabled = !checking) { selected = -1 },
              verticalAlignment = Alignment.CenterVertically) {
              RadioButton(selected = android, onClick = null, modifier = Modifier.padding(12.dp))
              Text("Android password manager")
            }
            if (android && providerUnavailable)
              Text(if (create) "Android couldn't create this passkey. Your password manager must support Summit."
                   else "No matching passkey was available from Android. Your password manager must support Summit.")
          }
        }
      },
      confirmButton = {
        TextButton(enabled = !checking, onClick = { settled {
          if (android) {
            checking = true
            providerUnavailable = false
            scope.launch {
              providerUnavailable = !SignIns.useProvider(activity, request)
              checking = false
            }
          } else if (!browser.deviceSecure()) SignIns.finish(request, selected)
          else {
            checking = true
            verifyOwner(activity, if (create) "Create passkey for $site" else "Sign in to $site", signal) {
              SignIns.finish(request, if (it) selected else -1, it)
            }
          }
        } }) { Text(if (android) "Continue" else if (create) "Create" else "Sign in") }
      },
      dismissButton = { TextButton(onClick = { SignIns.finish(request) }) { Text("Cancel") } },
    )
  }
}
