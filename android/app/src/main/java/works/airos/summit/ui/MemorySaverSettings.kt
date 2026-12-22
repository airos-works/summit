package works.airos.summit.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import org.json.JSONArray
import works.airos.summit.browser.Browser
import works.airos.summit.core.SummitCore

/** Settings › Tabs and appearance › Memory Saver (#735). */
@Composable
internal fun MemorySaverSettings(browser: Browser) {
  var mode by remember { mutableStateOf(SummitCore.setting("memorySaver")) }
  var choosing by remember { mutableStateOf(false) }
  // [{"mode", "label", "awake", "minutes"}] for this device.
  val modes = remember {
    val list = JSONArray(SummitCore.memorySaverModes(browser.deviceMemory, browser.maxLivePages))
    (0 until list.length()).map { list.getJSONObject(it) }
  }
  fun detail(mode: String): String {
    val choice = modes.firstOrNull { it.getString("mode") == mode } ?: return ""
    val awake = choice.getInt("awake")
    return if (awake == 0 || awake >= browser.maxLivePages && mode == "off") "Keeps up to ${browser.maxLivePages} pages loaded"
    else "Keeps $awake pages loaded, unloads others after ${choice.getInt("minutes")} minutes"
  }
  val label = modes.firstOrNull { it.getString("mode") == mode }?.getString("label") ?: "Balanced"
  SettingsLink("Memory Saver", label + " · " + detail(mode)) { choosing = true }
  if (choosing) AlertDialog(
    onDismissRequest = { choosing = false },
    title = { Text("Memory Saver") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        Column(Modifier.selectableGroup()) {
          for (choice in modes) {
            val id = choice.getString("mode")
            Row(Modifier.fillMaxWidth().heightIn(min = 56.dp).selectable(selected = mode == id, role = Role.RadioButton) {
              mode = id
              choosing = false
              SummitCore.setSetting("memorySaver", id)
              SummitCore.save()
              browser.memorySaver.schedule()
            }, verticalAlignment = Alignment.CenterVertically) {
              RadioButton(selected = mode == id, onClick = null, modifier = Modifier.padding(end = 12.dp))
              Column {
                Text(choice.getString("label"))
                Text(detail(id), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
              }
            }
          }
        }
        Text("Tabs go sooner when memory is short. They keep their place and load again when you go back to them. " +
          "Tabs that play sound or hold a form you filled in stay.",
          style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
          modifier = Modifier.padding(top = 8.dp))
      }
    },
    confirmButton = { TextButton(onClick = { choosing = false }) { Text("Cancel") } },
  )
}
