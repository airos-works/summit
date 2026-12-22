package works.airos.summit.ui

import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.layout.Column
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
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
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

/** Mute Site in a tab's menu (TabMenuItems, #730): every tab of the site, from now on. */
@Composable
internal fun MuteSiteMenuItem(browser: Browser, tab: Tab, dismiss: () -> Unit) {
  if (browser.siteSound.site(tab).isEmpty()) return
  val muted = browser.siteSound.muted(tab)
  DropdownMenuItem(text = { Text(if (muted) "Unmute site" else "Mute site") }, onClick = {
    dismiss()
    browser.siteSound.set(tab, !muted)
  })
}

/** The top of Settings › Site Permissions: what applies to every site without an answer of its own (#730). */
@Composable
internal fun SiteDefaults(browser: Browser) {
  Text("All sites", style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
    modifier = Modifier.padding(start = 16.dp, top = 12.dp))
  Toggle("Block requests to send notifications", "blockNotificationRequests",
    "Sites can’t ask. Sites you already allowed go on sending them.")
  var autoplay by remember { mutableStateOf(SummitCore.setting("autoplay")) }
  var choosing by remember { mutableStateOf(false) }
  val choices = listOf("allow" to "Allow", "block-audio" to "Block audio", "block" to "Block all")
  SettingsLink("Autoplay", choices.firstOrNull { it.first == autoplay }?.second ?: "Allow") { choosing = true }
  if (choosing) AlertDialog(
    onDismissRequest = { choosing = false },
    title = { Text("Autoplay") },
    text = {
      Column {
        for ((id, label) in choices) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp)
          .selectable(selected = autoplay == id, role = Role.RadioButton) {
            SummitCore.setSetting("autoplay", id)
            SummitCore.save()
            autoplay = id
            choosing = false
          }, verticalAlignment = Alignment.CenterVertically) {
          RadioButton(selected = autoplay == id, onClick = null, modifier = Modifier.padding(end = 12.dp))
          Text(label)
        }
      }
    },
    confirmButton = { TextButton(onClick = { choosing = false }) { Text("Cancel") } },
  )
  val muted = browser.siteSound.sites
  if (muted.isNotEmpty()) {
    Text("Muted sites", style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
      modifier = Modifier.padding(start = 16.dp, top = 12.dp))
    for (site in muted.sorted()) Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 4.dp),
      verticalAlignment = Alignment.CenterVertically) {
      Text(site, Modifier.weight(1f))
      TextButton(onClick = { browser.siteSound.set(site, false) },
        modifier = Modifier.semantics { contentDescription = "Unmute $site" }) { Text("Unmute") }
    }
  }
  HorizontalDivider(Modifier.padding(vertical = 8.dp))
}
