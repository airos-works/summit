package works.airos.summit.ui

import android.app.Activity
import android.hardware.biometrics.BiometricManager.Authenticators
import android.hardware.biometrics.BiometricPrompt
import android.os.CancellationSignal
import android.view.WindowManager
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.text.input.InputTransformation
import androidx.compose.foundation.text.input.TextFieldState
import androidx.compose.foundation.text.input.TextObfuscationMode
import androidx.compose.foundation.text.input.clearText
import androidx.compose.foundation.text.input.maxLengthReject
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedSecureTextField
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.core.SummitCore

// Use the device prompt for sign-ins wherever the device has a lock.
// The caller cancels the request when its page or activity goes away.
internal fun verifyOwner(activity: Activity, title: String, signal: CancellationSignal, done: (Boolean) -> Unit) {
  BiometricPrompt.Builder(activity)
    .setTitle(title)
    .setAllowedAuthenticators(Authenticators.BIOMETRIC_STRONG or Authenticators.DEVICE_CREDENTIAL)
    .build()
    .authenticate(signal, activity.mainExecutor, object : BiometricPrompt.AuthenticationCallback() {
      override fun onAuthenticationSucceeded(result: BiometricPrompt.AuthenticationResult) {
        if (!signal.isCanceled) done(true)
      }
      override fun onAuthenticationError(error: Int, text: CharSequence) {
        if (!signal.isCanceled) done(false)
      }
    })
}

@Composable
internal fun SyncScreen(browser: Browser, onDone: () -> Unit) {
  val activity = LocalContext.current as Activity
  var page by remember { mutableStateOf(JSONObject(requireNotNull(SummitCore.syncPage(true)))) }
  fun refresh() { SummitCore.syncPage(false)?.let { page = JSONObject(it) } }
  LaunchedEffect(Unit) {
    while (true) {
      delay(300)
      refresh()
    }
  }
  BackHandler(onBack = onDone)
  val revision = page.getLong("revision")
  val rows = page.getJSONArray("rows")
  key(revision) {
    // Do not save credentials in the activity's Bundle, IME learning
    // history, task previews or a serializable UI model.
    val fields = remember {
      mutableStateListOf<String>().apply {
        for (i in 0 until rows.length()) add(rows.getJSONArray(i).getString(3))
      }
    }
    // Use plain remember here. rememberTextFieldState saves its value
    // across activity recreation, which is inappropriate for a password.
    val passwords = remember {
      Array(rows.length()) { if (rows.getJSONArray(it).getString(0) == "password") TextFieldState() else null }
    }
    var prompt by remember { mutableStateOf<CancellationSignal?>(null) }
    var confirm by remember { mutableStateOf<Int?>(null) }
    val secret = passwords.any { it != null }
    DisposableEffect(activity) {
      val window = activity.window
      val wasSecure = window.attributes.flags and WindowManager.LayoutParams.FLAG_SECURE != 0
      if (secret) {
        window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
        activity.setRecentsScreenshotEnabled(false)
      }
      onDispose {
        prompt?.cancel()
        passwords.forEach { it?.clearText() }
        fields.indices.forEach { fields[it] = "" }
        if (secret && !wasSecure) {
          window.clearFlags(WindowManager.LayoutParams.FLAG_SECURE)
          activity.setRecentsScreenshotEnabled(true)
        }
      }
    }
    fun press(index: Int, verified: Boolean = false) {
      if (prompt != null) return
      val values = Array(fields.size) { (passwords[it]?.text?.toString() ?: fields[it]).encodeToByteArray() }
      val needsConsent = try {
        SummitCore.syncPress(revision, index, values, verified)
      } finally {
        values.forEach { it.fill(0) }
      }
      if (!needsConsent) refresh()
      else if (browser.deviceSecure()) {
        val signal = CancellationSignal()
        prompt = signal
        val replacing = rows.getJSONArray(index).getString(1).startsWith("keep-")
        verifyOwner(activity, if (replacing) "Replace saved password" else "Allow Summit to sync sign-ins", signal) {
          prompt = null
          if (it) press(index, true)
        }
      } else confirm = index
    }
    confirm?.let { index ->
      val replacing = rows.getJSONArray(index).getString(1).startsWith("keep-")
      AlertDialog(onDismissRequest = { confirm = null }, title = {
        Text(if (replacing) "Replace saved password?" else "Sync saved sign-ins?")
      }, text = {
        Text(if (replacing) "Your selection will replace the other password on your synced devices."
          else "Anyone with access to this vault can use the included sign-ins. This device has no screen lock.")
      },
        confirmButton = { TextButton(onClick = { confirm = null; press(index, true) }) { Text("Allow") } },
        dismissButton = { TextButton(onClick = { confirm = null }) { Text("Cancel") } })
    }

    IncognitoKeyboard(secret) {
      Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
          Text("Sync", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f))
          TextButton(onClick = onDone) { Text("Done") }
        }
        Column(Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(16.dp),
          verticalArrangement = Arrangement.spacedBy(12.dp)) {
          for (i in 0 until rows.length()) {
            val row = rows.getJSONArray(i)
            val kind = row.getString(0)
            val label = row.getString(2)
            when (kind) {
              "heading" -> Text(label, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.primary)
              "note", "problem" -> Text(label, style = MaterialTheme.typography.bodyMedium,
                color = if (kind == "problem") MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
              "provider" -> {
                val providers = row.getJSONArray(4)
                Text(label, style = MaterialTheme.typography.titleSmall)
                for (p in 0 until providers.length()) {
                  val provider = providers.getJSONArray(p)
                  val id = provider.getString(0)
                  Row(Modifier.fillMaxWidth().clickable { fields[i] = id; press(i) }, verticalAlignment = Alignment.CenterVertically) {
                    RadioButton(selected = fields[i] == id, onClick = null, modifier = Modifier.padding(12.dp))
                    Text(provider.getString(1))
                  }
                }
              }
              "interval" -> {
                val options = row.getJSONArray(4)
                var expanded by remember { mutableStateOf(false) }
                val selected = (0 until options.length()).firstOrNull { options.getJSONArray(it).getString(0) == fields[i] }
                  ?.let { options.getJSONArray(it).getString(1) }.orEmpty()
                Box {
                  Row(Modifier.fillMaxWidth().clickable { expanded = true }.padding(vertical = 12.dp),
                    verticalAlignment = Alignment.CenterVertically) {
                    Text(label, modifier = Modifier.weight(1f))
                    Text("$selected \u25BE", color = MaterialTheme.colorScheme.primary)
                  }
                  DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
                    for (index in 0 until options.length()) {
                      val option = options.getJSONArray(index)
                      DropdownMenuItem(text = { Text(option.getString(1)) }, onClick = {
                        fields[i] = option.getString(0)
                        expanded = false
                      })
                    }
                  }
                }
              }
              "choice" -> {
                val enabled = fields[i] == "1"
                Row(Modifier.fillMaxWidth().clickable { fields[i] = if (enabled) "0" else "1" }, verticalAlignment = Alignment.CenterVertically) {
                  Text(label, modifier = Modifier.weight(1f).padding(end = 12.dp))
                  Switch(checked = enabled, onCheckedChange = { fields[i] = if (it) "1" else "0" })
                }
              }
              "password" -> {
                OutlinedSecureTextField(requireNotNull(passwords[i]), label = { Text(label) },
                  modifier = Modifier.fillMaxWidth(), inputTransformation = InputTransformation.maxLengthReject(4096),
                  textObfuscationMode = TextObfuscationMode.Hidden,
                  keyboardOptions = KeyboardOptions(autoCorrectEnabled = false,
                    keyboardType = if (row.getString(1) == "code") KeyboardType.NumberPassword else KeyboardType.Password))
              }
              "text" -> {
                OutlinedTextField(fields[i], onValueChange = { if (it.length <= 4096) fields[i] = it },
                  label = { Text(label) }, singleLine = true, modifier = Modifier.fillMaxWidth(),
                  keyboardOptions = KeyboardOptions(autoCorrectEnabled = false,
                    keyboardType = if (row.getString(1) == "url") KeyboardType.Uri else KeyboardType.Text))
              }
              "primary" -> Button(onClick = { press(i) }, modifier = Modifier.fillMaxWidth()) { Text(label) }
              "button" -> TextButton(onClick = { press(i) }, modifier = Modifier.fillMaxWidth()) { Text(label) }
            }
          }
        }
      }
    }
  }
}
