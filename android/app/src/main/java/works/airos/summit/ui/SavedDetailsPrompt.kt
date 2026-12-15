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
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser

@Composable
internal fun SavedDetailsPrompt(browser: Browser, modifier: Modifier) {
  val service = browser.savedDetails
  val item = service.pending ?: return
  key(item.id) {
    val activity = LocalContext.current as Activity
    val signal = remember { CancellationSignal() }
    var checking by remember { mutableStateOf(false) }
    DisposableEffect(item) { onDispose { signal.cancel() } }
    if (!item.confirming) {
      FilledTonalButton(modifier = modifier, onClick = { item.confirming = true }) {
        Text(if (item.passwords) "Use a Summit password" else "Fill with Summit")
      }
    } else {
      val operation = when {
        !item.saving -> "Fill"
        item.details.optBoolean("update") -> "Update"
        else -> "Save"
      }
      val what = if (item.passwords) "password" else if (item.saving) "address" else "saved details"
      AlertDialog(onDismissRequest = service::dismiss, title = { Text("$operation $what for " + displayAccount(item.origin) + "?") },
        text = {
          Column(Modifier.verticalScroll(rememberScrollState())) {
            if (item.saving) {
              Text(displayAccount(item.details.getString("summary")))
              Text("Summit will include this in your encrypted sync vault.", modifier = Modifier.padding(top = 8.dp))
            } else {
              for (i in 0 until item.choices.length()) {
                val option = item.choices.getJSONArray(i)
                Row(Modifier.fillMaxWidth().clickable(enabled = !checking) { item.selected = i },
                  verticalAlignment = Alignment.CenterVertically) {
                  RadioButton(item.selected == i, onClick = null, modifier = Modifier.padding(12.dp))
                  Column {
                    Text(displayAccount(option.getString(0)).ifEmpty { "Account " + (i + 1) })
                    if (option.getString(1).isNotEmpty()) Text(displayAccount(option.getString(1)))
                  }
                }
              }
            }
          }
        },
        confirmButton = {
          TextButton(enabled = !checking, onClick = {
            if (item.passwords && browser.deviceSecure()) {
              checking = true
              verifyOwner(activity, "$operation Summit password", signal) {
                if (it) service.commit(item) else service.dismiss()
              }
            } else service.commit(item)
          }) { Text(operation) }
        },
        dismissButton = { TextButton(onClick = service::dismiss) { Text("Cancel") } })
    }
  }
}
