package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Permissions
import works.airos.summit.browser.PermissionsNative
import works.airos.summit.core.SummitCore

// The permission question with its Remember menu (#344, #485) and Settings › Site Permissions, by permission, with
// Allow, Block and Remove (#485), as air/OS's and Linux's.

private val permissionWords = mapOf(
  "camera" to "use your camera",
  "microphone" to "use your microphone",
  "geolocation" to "know your location",
  "local-network" to "connect to devices on your local network",
  "loopback-network" to "connect to servers on this device",
  "notifications" to "show notifications",
  "display" to "see your screen",
  "storage-access" to "use its cookies and data on this site",
  "clipboard" to "read the clipboard",
  "protected-media" to "play protected video and audio",
)

/**
 * A site asks for a permission: Allow or Block, for as long as the Remember menu says. Camera, microphone and location
 * start on This visit, so nothing is kept unless the person chooses (#485); dismissing the question answers this
 * request only.
 */
@Composable
fun PermissionPromptDialog(browser: Browser, prompt: Browser.PermissionPrompt) {
  val kinds = prompt.permissions
  val what = when {
    "camera" in kinds && "microphone" in kinds -> "use your camera and microphone"
    else -> kinds.firstNotNullOfOrNull { permissionWords[it] } ?: "use a feature of this device"
  }
  val permissions = remember(prompt) { Permissions.get(browser) }
  val choices = remember(prompt) { permissions.durations(prompt.tab, kinds) }
  var duration by remember(prompt) {
    mutableStateOf(Permissions.defaultDuration(kinds, permissions.rememberable(kinds)).takeIf { it in choices } ?: choices.firstOrNull())
  }
  var menu by remember(prompt) { mutableStateOf(false) }
  // As air/OS's Tor windows: what is shared can show who you are.
  val torWarning = if (prompt.tab.tor) "Sharing this can identify you, which Tor otherwise hides." else null
  val settled = settled(prompt)
  AlertDialog(
    onDismissRequest = { settled { browser.answerPermission(prompt, allow = false, duration = null) } },
    title = { Text("${prompt.site} wants to $what") },
    text = {
      Column {
        if (torWarning != null) Text(torWarning, modifier = Modifier.padding(bottom = 8.dp))
        if ("protected-media" in kinds) Text("Android sets up a Widevine certificate for this site with Google. The site can " +
          "recognize this browser by it until you clear the site's data.", modifier = Modifier.padding(bottom = 8.dp))
        val chosen = duration
        if (chosen != null) {
          Box {
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.clickable { menu = true }.padding(vertical = 4.dp)) {
              Text("Remember: ", color = MaterialTheme.colorScheme.onSurfaceVariant)
              Text("${chosen.label(prompt.tab.tor)} ▾", color = MaterialTheme.colorScheme.primary)
            }
            DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
              for (choice in choices) DropdownMenuItem(text = { Text(choice.label(prompt.tab.tor)) }, onClick = {
                duration = choice
                menu = false
              })
            }
          }
        } else Text("Asked each time", color = MaterialTheme.colorScheme.onSurfaceVariant)
      }
    },
    confirmButton = { TextButton(onClick = { settled { browser.answerPermission(prompt, true, duration) } }) { Text("Allow") } },
    dismissButton = { TextButton(onClick = { settled { browser.answerPermission(prompt, false, duration) } }) { Text("Block") } },
  )
}

private data class SitePermissionEntry(val permission: String, val origin: String, val allowed: Boolean, val until: Long)

private val permissionNames = linkedMapOf(
  "camera" to "Camera", "microphone" to "Microphone", "geolocation" to "Location", "notifications" to "Notifications",
  "popups" to "Pop-ups", "autoplay" to "Autoplay", "storage-access" to "Cookies on other sites",
  "local-network" to "Local network", "loopback-network" to "This device's servers",
  "protected-media" to "Protected video and audio",
)

private fun sitePermissionEntries(): List<SitePermissionEntry> {
  if (PermissionsNative.dropExpired()) SummitCore.save()
  val list = org.json.JSONArray(SummitCore.sitePermissions())
  return (0 until list.length()).map { list.getJSONObject(it) }
    .map { SitePermissionEntry(it.getString("permission"), it.getString("origin"), it.getBoolean("allowed"), it.optLong("until")) }
    .filter { it.permission in permissionNames || it.permission.startsWith(OPENS) }
}

/** Links of a scheme that a site opens in other apps without a question (#815). */
private const val OPENS = "opens:"

private fun setAnswer(browser: Browser, entry: SitePermissionEntry, answer: String) {
  if (entry.permission.startsWith(OPENS)) return browser.externalLinks.forget(entry.permission.removePrefix(OPENS), entry.origin)
  PermissionsNative.setAnswer(entry.permission, entry.origin, answer, if (answer.isEmpty()) 0 else entry.until)
  Permissions.get(browser).forget(entry.permission, entry.origin)
}

private fun untilText(until: Long): String =
  if (until <= 0) "" else " until " + java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.MEDIUM, java.text.DateFormat.SHORT)
    .format(java.util.Date(until * 1000))

/**
 * Settings › Site Permissions (#485, #344): per permission, the sites allowed and blocked and until when, as air/OS's
 * Preferences and Linux's list them. Allow and Block change an answer (keeping its time), Remove forgets it (the site
 * then asks again).
 */
@Composable
fun SitePermissionsScreen(browser: Browser, onDone: () -> Unit) {
  var entries by remember { mutableStateOf(sitePermissionEntries()) }
  fun change(entry: SitePermissionEntry, answer: String) {
    setAnswer(browser, entry, answer)
    SummitCore.save()
    entries = sitePermissionEntries()
  }
  Column(Modifier.fillMaxSize()) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      Text("Site Permissions", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f).padding(12.dp))
      TextButton(onClick = onDone) { Text("Done") }
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
      SiteDefaults(browser)
      if (entries.isEmpty()) {
        Text("No site has a saved answer. Sites ask when they need your camera, microphone, location or notifications; " +
          "the question's Remember menu says for how long the answer is kept.",
          color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(16.dp))
      }
      val byPermission = entries.groupBy { it.permission }
      val opens = byPermission.keys.filter { it.startsWith(OPENS) }.sorted().associateWith { "Open ${it.removePrefix(OPENS)}: links in other apps" }
      for ((permission, name) in permissionNames + opens) {
        val answers = byPermission[permission] ?: continue
        Text(name, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
          modifier = Modifier.padding(start = 16.dp, top = 12.dp))
        for (entry in answers.sortedWith(compareBy({ !it.allowed }, { SummitCore.shortAddress(it.origin) }))) {
          Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 4.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
              Text(SummitCore.shortAddress(entry.origin))
              Text((if (entry.allowed) "Allowed" else "Blocked") + untilText(entry.until),
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            // Without its answer such a site asks: there is no lasting no.
            if (permission !in opens) TextButton(onClick = { change(entry, if (entry.allowed) "deny" else "allow") }) {
              Text(if (entry.allowed) "Block" else "Allow")
            }
            TextButton(onClick = { change(entry, "") }) { Text("Remove") }
          }
        }
      }
      if (entries.isNotEmpty()) {
        TextButton(onClick = {
          for (entry in entries) setAnswer(browser, entry, "")
          SummitCore.save()
          entries = sitePermissionEntries()
        }, modifier = Modifier.padding(8.dp)) { Text("Remove All") }
      }
    }
  }
}
