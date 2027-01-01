package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.ui.semantics.Role
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Privacy
import works.airos.summit.browser.Container

// Settings and dialogs for clearing and forgetting, link tracking protection and HTTPS-Only (#529), with air/OS's and
// Linux's words.


@Composable
private fun SwitchRow(label: String, detail: String?, initial: Boolean, onChange: (Boolean) -> Unit) {
  var on by remember { mutableStateOf(initial) }
  Row(Modifier.fillMaxWidth().clickable {
    on = !on
    onChange(on)
  }.padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f).padding(end = 12.dp)) {
      Text(label)
      if (detail != null) Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Switch(checked = on, onCheckedChange = {
      on = it
      onChange(it)
    })
  }
}

/** Settings › Privacy: link tracking protection (#324, #326) and forgetting bounce trackers (#326). */
@Composable
fun LinkPrivacySettings(browser: Browser) {
  val privacy = browser.privacy
  val settings = remember { privacy.settings() }
  SwitchRow("Remove tracking parameters from links", "On the way to another site, as in private tabs.",
    settings.optBoolean("removeTrackingParameters", true)) { privacy.setSetting("removeTrackingParameters", it) }
  SwitchRow("Skip tracking redirects", "Links through known redirectors go straight to where they lead; AMP pages open " +
    "as the publisher's own.", settings.optBoolean("skipTrackingRedirects", true)) {
    privacy.setSetting("skipTrackingRedirects", it)
    privacy.setSetting("skipAMP", it)
  }
  SwitchRow("Forget sites that pages only bounce through",
    "Cookies and storage of a site you passed through without using it are removed an hour later.",
    settings.optBoolean("forgetBounceTrackers", true)) { privacy.setSetting("forgetBounceTrackers", it) }
}

/** Settings › Always use HTTPS (#343); a site's own choice is the shield's Only HTTPS. */
@Composable
fun HttpsOnlySetting(browser: Browser) {
  val privacy = browser.privacy
  SwitchRow("Always use HTTPS", "Warn before loading a page over http. Turn it on or off for one site with the shield's " +
    "Only HTTPS.", remember { privacy.settings().optBoolean("httpsOnly") }) { privacy.setSetting("httpsOnly", it) }
}

/** Settings › History and Data: Clear Browsing Data, and what to clear when Summit quits (#328, #529). */
@Composable
fun HistoryAndDataSettings(browser: Browser) {
  val privacy = browser.privacy
  var clearing by remember { mutableStateOf(false) }
  TextButton(onClick = { clearing = true }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Clear Browsing Data…") }
  Text("When Summit quits, clear", modifier = Modifier.padding(start = 16.dp, top = 8.dp))
  Text("Quit is in the page menu while something is chosen here; removing Summit from the recent apps counts too. " +
    "Sites you stay signed in to (the shield) keep their cookies.",
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp))
  var choices by remember { mutableStateOf(privacy.quitChoices()) }
  for ((kind, label) in QUIT_KINDS) {
    Row(Modifier.fillMaxWidth().clickable {
      choices = if (kind in choices) choices - kind else choices + kind
      privacy.setQuitChoices(choices)
    }.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      Checkbox(checked = kind in choices, onCheckedChange = null, modifier = Modifier.padding(8.dp))
      if (kind == "forms") Column {
        Text(label)
        FormsSynced(browser)
      } else Text(label)
    }
  }
  ContainerHistorySettings(browser)
  if (clearing) ClearBrowsingDataDialog(browser, onDismiss = { clearing = false })
}

@Composable
private fun ContainerHistorySettings(browser: Browser) {
  var ending by remember { mutableStateOf<Container?>(null) }
  var error by remember { mutableStateOf("") }
  fun change(container: Container, on: Boolean, merge: Boolean = false) {
    ending = null
    error = browser.setOwnHistory(container, on, merge)
  }
  Column(Modifier.padding(horizontal = 16.dp)) {
    Text("Own history", style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 16.dp))
    Text("Start with an empty history, separate address suggestions and often visited sites. " +
      "History and open tabs in these containers won’t sync. Bookmarks, closed tabs, downloads and Android autofill stay shared.",
      style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    for (container in Container.entries) {
      val on = container in browser.ownHistories
      Row(Modifier.fillMaxWidth().toggleable(on, role = Role.Switch) {
        if (it) change(container, true) else ending = container
      }.padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) { ContainerBadge(container) }
        Switch(checked = on, onCheckedChange = null)
      }
    }
  }
  ending?.let { container ->
    AlertDialog(onDismissRequest = { ending = null },
      title = { Text("Turn off own history for ${container.title}?") },
      text = { Text("New visits will go into shared history. Merge existing visits into shared history or delete them?") },
      confirmButton = { TextButton(onClick = { change(container, false, merge = true) }) { Text("Merge") } },
      dismissButton = {
        TextButton(onClick = { change(container, false) }) { Text("Delete") }
        TextButton(onClick = { ending = null }) { Text("Cancel") }
      })
  }
  if (error.isNotEmpty()) AlertDialog(onDismissRequest = { error = "" },
    title = { Text("Couldn’t change history") }, text = { Text(error) },
    confirmButton = { TextButton(onClick = { error = "" }) { Text("OK") } })
}

/** Clearing from a filtered History list affects that history alone. */
@Composable
internal fun ClearSelectedHistory(browser: Browser, source: Int, label: String, dismiss: () -> Unit, cleared: () -> Unit) {
  var seconds by remember { mutableLongStateOf(3600L) }
  AlertDialog(onDismissRequest = dismiss, title = { Text("Clear history · $label") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        for ((span, name) in Privacy.RANGES) {
          Row(Modifier.fillMaxWidth().clickable { seconds = span }, verticalAlignment = Alignment.CenterVertically) {
            RadioButton(selected = seconds == span, onClick = null, modifier = Modifier.padding(8.dp))
            Text(name)
          }
        }
      }
    },
    confirmButton = { TextButton(onClick = {
      browser.privacy.clearHistoryOf(source, seconds)
      cleared()
      dismiss()
    }) { Text("Clear") } },
    dismissButton = { TextButton(onClick = dismiss) { Text("Cancel") } })
}

/** Beside a choice that clears form values: while they are synced, they go from the other devices too (#1321). */
@Composable
private fun FormsSynced(browser: Browser) {
  val text = remember { browser.privacy.formsSyncedText() }
  if (text.isNotEmpty()) Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

private val QUIT_KINDS = listOf("history" to "Browsing history", "forms" to "Form values", "cookies" to "Cookies and website data",
  "cache" to "Cached pages and images", "downloads" to "The downloads list")

private const val HISTORY_AND_FORMS = "History and form values"
private const val USED_BEFORE = "Also for sites you already used before"

/**
 * Clear Browsing Data (#529): a time range, as air/OS's Preferences and Linux's dialog offer, and what to clear. Private
 * tabs keep nothing to clear.
 */
@Composable
fun ClearBrowsingDataDialog(browser: Browser, onDismiss: () -> Unit, historyOnly: Boolean = false, onCleared: () -> Unit = {}) {
  val privacy = browser.privacy
  var seconds by remember { mutableLongStateOf(3600L) }
  var history by remember { mutableStateOf(true) }
  var cookies by remember { mutableStateOf(!historyOnly) }
  var cache by remember { mutableStateOf(!historyOnly) }
  var downloads by remember { mutableStateOf(false) }
  var usedBefore by remember { mutableStateOf(false) }
  AlertDialog(
    onDismissRequest = onDismiss,
    title = { Text("Clear Browsing Data") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        Text("Clear what was saved in:", style = MaterialTheme.typography.labelLarge)
        for ((span, label) in Privacy.RANGES) {
          Row(Modifier.fillMaxWidth().clickable { seconds = span }, verticalAlignment = Alignment.CenterVertically) {
            RadioButton(selected = seconds == span, onClick = null, modifier = Modifier.padding(4.dp))
            Text(label)
          }
        }
        val range = seconds > 0
        for ((label, value, set) in listOfNotNull<Triple<String, Boolean, (Boolean) -> Unit>>(
          Triple(HISTORY_AND_FORMS, history) { history = it },
          Triple("Cookies and website data (signs you out of sites)", cookies) { cookies = it },
          // Only a time range spares them.
          if (range && cookies) Triple(USED_BEFORE, usedBefore) { usedBefore = it } else null,
          Triple("Cached pages and images", cache) { cache = it },
          Triple("The downloads list", downloads) { downloads = it },
        )) {
          Row(Modifier.fillMaxWidth().clickable { set(!value) }.padding(start = if (label == USED_BEFORE) 24.dp else 0.dp),
            verticalAlignment = Alignment.CenterVertically) {
            Checkbox(checked = value, onCheckedChange = null, modifier = Modifier.padding(4.dp))
            if (label == HISTORY_AND_FORMS) Column {
              Text(label)
              val count = browser.ownHistories.size
              if (count > 0) Text(if (count == 1) "Includes 1 separate container history" else "Includes $count separate container histories",
                style = MaterialTheme.typography.bodySmall)
              FormsSynced(browser)
            } else Text(label)
          }
        }
        Text((if (range) "For a time range, sites you already used before stay signed in and keep their data, as do sites you keep signed in. " else "") +
          "Cached pages and images are always removed entirely.", style = MaterialTheme.typography.bodySmall,
          color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 8.dp))
      }
    },
    confirmButton = {
      val choices = Privacy.Choices(history, cookies, cache, downloads, usedBefore)
      TextButton(enabled = !choices.empty, onClick = {
        privacy.clearBrowsingData(seconds, choices)
        browser.saveSession()
        onCleared()
        onDismiss()
      }) { Text("Clear") }
    },
    dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
  )
}

/** Forget This Site's question (#529): what goes, as on air/OS and Linux. */
@Composable
fun ForgetSiteDialog(browser: Browser, site: String, onDismiss: () -> Unit, onForgotten: () -> Unit = {}) {
  val privacy = browser.privacy
  AlertDialog(
    onDismissRequest = onDismiss,
    title = { Text("Forget $site?") },
    text = {
      Text("Its cookies, sign-ins, stored data and cache, its pages in History, what you typed into its forms, its downloads in " +
        "the list and its permissions and protection choices are removed. Saved passwords and bookmarks stay." +
        remember { privacy.formsSyncedText() }.let { if (it.isEmpty()) "" else " $it" })
    },
    confirmButton = {
      TextButton(onClick = {
        privacy.forgetSite("https://$site/")
        onForgotten()
        onDismiss()
      }) { Text("Forget", color = MaterialTheme.colorScheme.error) }
    },
    dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
  )
}
