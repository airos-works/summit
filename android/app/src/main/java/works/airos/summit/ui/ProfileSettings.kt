package works.airos.summit.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Container
import works.airos.summit.browser.Profiles

@Composable
fun ContainerBadge(container: Container) {
  Text(container.title, style = MaterialTheme.typography.labelSmall, color = Color.White,
    modifier = Modifier.padding(end = 6.dp).background(Color(container.color), RoundedCornerShape(6.dp))
      .padding(horizontal = 6.dp, vertical = 2.dp))
}

@Composable
fun ProfileSettings(browser: Browser) {
  val context = LocalContext.current
  val active = Profiles.id(context)
  var data by remember { mutableStateOf(Profiles.entries(context)) }
  val profiles = data.getJSONObject("profiles")
  var show by remember { mutableStateOf(false) }
  var name by remember { mutableStateOf("") }
  var selected by remember { mutableStateOf("") }
  var error by remember { mutableStateOf("") }
  Column(Modifier.padding(horizontal = 16.dp)) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
      Text("Profile · ${profiles.getString(active)}", modifier = Modifier.weight(1f))
      TextButton(onClick = { show = !show }) { Text(if (show) "Hide" else "Manage") }
    }
    if (show) {
      Text("Profiles have separate tabs, history, bookmarks, extensions and site data.", style = MaterialTheme.typography.bodySmall)
      for (id in profiles.keys()) {
        if (id != active) TextButton(onClick = { selected = id }) { Text("Switch to ${profiles.getString(id)}") }
      }
      Row(verticalAlignment = Alignment.CenterVertically) {
        OutlinedTextField(name, { name = it }, singleLine = true, modifier = Modifier.weight(1f), label = { Text("New profile") })
        TextButton(enabled = name.isNotBlank(), onClick = {
          data = Profiles.entries(context, name)
          error = data.optString("error")
          if (error.isEmpty()) name = ""
        }) { Text("Create") }
      }
      if (error.isNotEmpty()) Text(error, color = MaterialTheme.colorScheme.error)
    }
  }
  if (selected.isNotEmpty()) AlertDialog(
    onDismissRequest = { selected = "" },
    title = { Text("Switch to ${profiles.getString(selected)}?") },
    text = { Text("Summit will save your tabs, apply your settings for quitting and close private tabs. Reopen Summit to use the new profile.") },
    confirmButton = { TextButton(onClick = {
      val activity = context as? android.app.Activity
      if (activity != null && Profiles.switchOnLaunch(context, selected)) browser.privacy.quit(activity)
      else error = "Could not switch profiles."
      selected = ""
    }) { Text("Switch and quit") } },
    dismissButton = { TextButton(onClick = { selected = "" }) { Text("Cancel") } },
  )
}
