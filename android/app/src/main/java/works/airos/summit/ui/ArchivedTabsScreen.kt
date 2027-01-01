package works.airos.summit.ui

import java.text.DateFormat
import java.util.Date
import androidx.compose.foundation.clickable
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Spaces
import works.airos.summit.core.SummitCore

/** The tabs Summit archived because they were not used (#741), by day, with a search (#1355): open one again, or forget them. */
@Composable
internal fun ArchivedTabsScreen(browser: Browser, onOpen: () -> Unit, onDone: () -> Unit) {
  val archive = browser.archive
  var locked by remember { mutableStateOf(false) }
  val all = remember(archive.version) { locked = false; archive.pages { locked = true } }
  var query by rememberSaveable { mutableStateOf("") }
  val spaces = browser.spaces.list.takeIf { it.size > 1 }.orEmpty().associateBy { it.id }
  val words = query.trim().split(' ').filter { it.isNotEmpty() }
  val pages = remember(all, query, spaces) {
    if (words.isEmpty()) all else all.filter { page ->
      words.all { word -> listOf(page.title, page.url, spaces[page.space]?.name.orEmpty()).any { it.contains(word, ignoreCase = true) } }
    }
  }
  var confirm by remember { mutableStateOf(false) }
  Column(Modifier.fillMaxSize()) {
    PanelTitle("Archived tabs", onDone) {
      if (all.isNotEmpty()) TextButton(onClick = { confirm = true }) { Text("Clear") }
    }
    if (all.isNotEmpty()) LibrarySearch(query, "Search archived tabs") { query = it }
    LazyColumn(Modifier.weight(1f)) {
      if (pages.isEmpty()) item {
        Text(if (words.isNotEmpty() && all.isNotEmpty()) "Nothing matches \u201c${query.trim()}\u201d."
        else if (SummitCore.setting("closeUnusedHours") == "0")
          "Summit can archive tabs you have not used for a while: Settings › Tabs and appearance › Archive tabs not used for."
        else "Tabs you have not used for a while appear here.",
          color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(24.dp))
      }
      var day = ""
      for (page in pages) {
        val label = dayLabel(page.time * 1000)
        if (label != day) {
          day = label
          item(key = "day:$label") {
            Text(label, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
              modifier = Modifier.padding(start = 16.dp, top = 14.dp, bottom = 4.dp).semantics { heading() })
          }
        }
        item {
          Row(Modifier.fillMaxWidth().clickable(onClickLabel = "Open tab") {
            archive.open(page)
            onOpen()
          }.padding(start = 16.dp, top = 8.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
              Text(page.title.ifBlank { page.url }, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyLarge)
              Text(listOfNotNull(DateFormat.getTimeInstance(DateFormat.SHORT).format(Date(page.time * 1000)), spaces[page.space]?.name, page.container?.title,
                SummitCore.shortAddress(page.url)).joinToString(" · "),
                maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            IconButton(onClick = { archive.remove(page) }) { Icon(SummitIcons.Close, "Remove " + page.title.ifBlank { page.url }) }
          }
        }
      }
      if (locked) item {
        Text("Tabs of locked spaces are not listed.", style = MaterialTheme.typography.bodySmall,
          color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(16.dp))
      }
    }
  }
  if (confirm) AlertDialog(
    onDismissRequest = { confirm = false },
    title = { Text("Clear archived tabs?") },
    text = { Text("The list goes. The pages stay in your history.") },
    confirmButton = {
      TextButton(onClick = {
        confirm = false
        archive.remove(null)
      }) { Text("Clear") }
    },
    dismissButton = { TextButton(onClick = { confirm = false }) { Text("Cancel") } },
  )
}

/** core/TabHygiene's kCloseUnusedChoices, in hours. */
private val UNUSED_CHOICES = listOf(0 to "Never", 8 to "8 hours", 12 to "12 hours", 24 to "1 day", 168 to "7 days", 720 to "30 days")
private fun unusedLabel(hours: Int) = UNUSED_CHOICES.firstOrNull { it.first == hours }?.second ?: "Never"

/** Settings › Tabs and appearance: when tabs are archived, and the way to them. */
@Composable
internal fun ArchiveSettings(browser: Browser) {
  var hours by remember { mutableIntStateOf(SummitCore.setting("closeUnusedHours").toIntOrNull() ?: 0) }
  var choosing by remember { mutableStateOf(false) }
  SettingsLink("Archive tabs not used for", unusedLabel(hours)) { choosing = true }
  val count = remember(browser.archive.version) { browser.archive.count() }
  SettingsLink("Archived tabs", if (count == 0) "None" else "$count") { browser.showArchivedTabs?.invoke() }
  if (choosing) UnusedDialog("Archive tabs not used for", UNUSED_CHOICES, hours,
    "They go to the archived tabs. Pinned tabs, tabs in groups and playing tabs stay. A space can have a time of its own.",
    { choosing = false }) {
    hours = it
    SummitCore.setSetting("closeUnusedHours", it.toString())
    SummitCore.save()
    browser.archive.run()
  }
}

/** A space's own time (#1361). */
@Composable
internal fun SpaceHoursDialog(browser: Browser, space: Spaces.Space, dismiss: () -> Unit) {
  val general = unusedLabel(SummitCore.setting("closeUnusedHours").toIntOrNull() ?: 0)
  UnusedDialog("Archive tabs not used for in " + space.name, listOf(-1 to "As in Settings ($general)") + UNUSED_CHOICES, space.hours,
    "Pinned tabs, tabs in groups and playing tabs stay. The choice goes with the space to your other devices.", dismiss) {
    browser.spaces.setHours(space.id, it)
  }
}

@Composable
private fun UnusedDialog(title: String, choices: List<Pair<Int, String>>, chosen: Int, note: String, dismiss: () -> Unit, choose: (Int) -> Unit) =
  AlertDialog(
    onDismissRequest = dismiss,
    title = { Text(title) },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState()).selectableGroup()) {
        for ((id, label) in choices) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp)
          .selectable(selected = chosen == id, role = Role.RadioButton) {
            dismiss()
            choose(id)
          }, verticalAlignment = Alignment.CenterVertically) {
          RadioButton(selected = chosen == id, onClick = null, modifier = Modifier.padding(end = 12.dp))
          Text(label)
        }
        Text(note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
          modifier = Modifier.padding(top = 8.dp))
      }
    },
    confirmButton = { TextButton(onClick = dismiss) { Text("Cancel") } },
  )

/** A setting that opens something: its name, and what it is now. */
@Composable
internal fun SettingsLink(title: String, value: String, onClick: () -> Unit) {
  Column(Modifier.fillMaxWidth().clickable(role = Role.Button, onClick = onClick).heightIn(min = 48.dp)
    .padding(horizontal = 16.dp, vertical = 8.dp)) {
    Text(title)
    Text(value, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
  }
}
