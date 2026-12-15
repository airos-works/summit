package works.airos.summit.ui

import android.app.Activity
import android.os.CancellationSignal
import android.text.format.DateUtils
import android.view.WindowManager
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.core.SummitCore

/** Only site and account labels are displayed. Removing one entry works
 * even after the user disconnects the drive or locks Summit Sync. */
@Composable
internal fun SavedSignInsScreen(browser: Browser, onDone: () -> Unit) {
  val activity = LocalContext.current as Activity
  val lifecycle = LocalLifecycleOwner.current.lifecycle
  val scope = rememberCoroutineScope()
  var allowed by remember { mutableStateOf(false) }
  var entries by remember { mutableStateOf<JSONArray?>(null) }
  var confirm by remember { mutableStateOf<JSONObject?>(null) }
  var problem by remember { mutableStateOf("") }
  var busy by remember { mutableStateOf(false) }
  BackHandler(onBack = onDone)
  DisposableEffect(activity, lifecycle) {
    val window = activity.window
    val secure = window.attributes.flags and WindowManager.LayoutParams.FLAG_SECURE != 0
    window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
    activity.setRecentsScreenshotEnabled(false)
    val signal = CancellationSignal()
    val observer = LifecycleEventObserver { _, event ->
      if (event == Lifecycle.Event.ON_STOP && allowed) onDone()
    }
    lifecycle.addObserver(observer)
    if (browser.deviceSecure()) {
      verifyOwner(activity, "Manage saved Summit sign-ins", signal) { if (it) allowed = true else onDone() }
    } else allowed = true
    onDispose {
      signal.cancel()
      lifecycle.removeObserver(observer)
      if (!secure) {
        window.clearFlags(WindowManager.LayoutParams.FLAG_SECURE)
        activity.setRecentsScreenshotEnabled(true)
      }
    }
  }
  fun description(entry: JSONObject): String {
    val kind = when {
      !entry.getBoolean("passkey") -> "Password"
      entry.getBoolean("backedUp") -> "Passkey (backed up)"
      entry.getBoolean("eligible") -> "Passkey"
      else -> "Passkey (device only)"
    }
    val created = entry.getLong("created")
    val date = if (created <= 0) "" else DateUtils.formatDateTime(activity, created,
      DateUtils.FORMAT_SHOW_YEAR or DateUtils.FORMAT_SHOW_DATE or DateUtils.FORMAT_SHOW_TIME)
    return listOf(entry.getString("user"), kind, date).filter { it.isNotEmpty() }.joinToString(" · ")
  }
  suspend fun load() {
    entries = withContext(Dispatchers.IO) { SummitCore.savedSignIns()?.let { JSONArray(it) } }
    if (entries == null) problem = "Couldn’t open saved sign-ins. Check your device lock."
  }
  LaunchedEffect(allowed) { if (allowed) load() }
  Column(Modifier.fillMaxSize()) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
      Text("Saved sign-ins", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f))
      TextButton(onClick = onDone) { Text("Done") }
    }
    if (problem.isNotEmpty()) Text(problem, color = MaterialTheme.colorScheme.error, modifier = Modifier.padding(16.dp))
    entries?.let { rows ->
      if (rows.length() == 0) Text("No saved passwords or passkeys.", modifier = Modifier.padding(16.dp))
      LazyColumn(Modifier.weight(1f)) {
        items(rows.length()) { index ->
          val entry = rows.getJSONObject(index)
          Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
              Text(entry.getString("site"), style = MaterialTheme.typography.titleSmall)
              Text(description(entry),
                style = MaterialTheme.typography.bodyMedium)
            }
            TextButton(onClick = { confirm = entry }, enabled = !busy) { Text("Remove") }
          }
          HorizontalDivider()
        }
      }
    }
  }
  confirm?.let { row ->
    AlertDialog(onDismissRequest = { confirm = null },
      title = { Text("Remove this sign-in?") },
      text = { Text(row.getString("site") + "\n" + description(row) + "\n\nDeletions sync to your other devices when this category is enabled.") },
      confirmButton = {
        TextButton(onClick = {
          confirm = null
          busy = true
          scope.launch {
            val removed = withContext(Dispatchers.IO) { SummitCore.forgetSignIn(row.getLong("id")) }
            problem = if (removed) "" else "Couldn’t remove this sign-in."
            load()
            busy = false
          }
        }) { Text("Remove") }
      },
      dismissButton = { TextButton(onClick = { confirm = null }) { Text("Cancel") } })
  }
}
