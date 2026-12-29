package works.airos.summit.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.BookmarkEdit
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Container
import works.airos.summit.core.SummitCore
import java.text.DateFormat
import java.util.Calendar
import java.util.Date

/** Bookmarks, Reading List and History: the profile air/OS's Summit keeps, in the same format. */
@Composable
fun LibraryScreen(browser: Browser, initialSection: Int = 0, onOpen: (String) -> Unit, onDone: () -> Unit) {
  var section by remember { mutableIntStateOf(initialSection) }
  var revision by remember { mutableIntStateOf(0) }
  var confirmClear by remember { mutableStateOf(false) }
  var query by remember(section) { mutableStateOf("") }
  var folder by remember { mutableLongStateOf(BookmarkEdit.OTHER) }
  val searching = query.isNotBlank()
  val archived = remember(section, browser.archive.version) { if (section == 2) browser.archive.pages().size else 0 }
  val syncsTabs = remember(section) { section == 2 && browser.deviceTabs.devices() != null }
  val separate = browser.ownHistories
  var source by remember(separate) { mutableIntStateOf(-1) }
  val sources = remember(separate) {
    mapOf(-1 to "All", 0 to "Without own history") + separate.associate { it.id to it.title }
  }
  // History lists the latest 400 visits; a search looks through all of them.
  val all = remember(section, revision, searching, source, separate) {
    when (section) {
      0 -> emptyList() // BookmarkList
      1 -> SummitCore.readingListPages()
      else -> SummitCore.historyPages(if (searching) 0 else 400, source)
    }
  }
  val pages = remember(all, query) {
    val words = query.trim().split(Regex("\\s+")).filter { it.isNotEmpty() }
    if (words.isEmpty()) all
    else all.filter { page -> words.all { page.title.contains(it, ignoreCase = true) || page.url.contains(it, ignoreCase = true) } }
  }

  Column(Modifier.fillMaxSize()) {
    PanelTitle(listOf("Bookmarks", "Reading List", "History")[section], onDone) {
      if (section == 0) BookmarkFilesMenu(browser) { browser.bookmarkEdit.newFolder(folder) }
      if (section == 2) TextButton(onClick = { confirmClear = true }) { Text("Clear") }
    }
    if (section == 2 && separate.isNotEmpty()) {
      var expanded by remember { mutableStateOf(false) }
      Box {
        TextButton(onClick = { expanded = true }) { Text("Show · ${sources.getValue(source)} ▾") }
        DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
          for ((id, label) in sources) DropdownMenuItem(text = { Text(label) }, onClick = {
            source = id
            expanded = false
          })
        }
      }
    }
    LibrarySearch(query, listOf("Search bookmarks", "Search the reading list", "Search history")[section]) { query = it }
    if (section == 0) BookmarkList(browser, query, folder, Modifier.weight(1f), { folder = it }, onOpen)
    else LazyColumn(Modifier.weight(1f)) {
      if (pages.isEmpty()) {
        item {
          Text(
            if (searching) "Nothing matches \u201c${query.trim()}\u201d."
            else if (section == 1) "Pages saved to read later appear here." else "Pages you visit appear here.",
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(24.dp),
          )
        }
      }
      if (section == 2 && !searching) item(key = "closed") {
        SettingsLink("Recently closed", "Tabs to open again") { browser.showClosedTabs?.invoke() }
      }
      if (section == 2 && !searching && archived > 0) item(key = "archived") {
        SettingsLink("Archived tabs", if (archived == 1) "1 tab closed because it was not used" else "$archived tabs closed because they were not used") {
          browser.showArchivedTabs?.invoke()
        }
      }
      if (section == 2 && !searching && syncsTabs) item(key = "devices") {
        SettingsLink("Tabs from other devices", "Open in Summit elsewhere") { browser.showDeviceTabs?.invoke() }
      }
      // History in days, newest first, each visit with its time, as Chrome's and Firefox's.
      var day = ""
      for (page in pages) {
        if (section == 2 && page.visited > 0) {
          val label = dayLabel(page.visited * 1000)
          if (label != day) {
            day = label
            item(key = "day:$label") {
              Text(label, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
                modifier = Modifier.padding(start = 16.dp, top = 14.dp, bottom = 4.dp))
            }
          }
        }
        item {
        val container = Container.find(page.container)
        Row(Modifier.fillMaxWidth().containerMark(container).clickable {
          // Visiting a history row must not copy it to a different history.
          val active = browser.selected?.container?.takeIf { it in separate }
          if (section == 2 && active != container && browser.selected?.recorded != false) {
            browser.newTab(page.url, container = container)
            onDone()
          } else onOpen(page.url)
        }.padding(start = 16.dp, top = 8.dp, bottom = 8.dp),
          verticalAlignment = Alignment.CenterVertically) {
          Column(Modifier.weight(1f)) {
            if (container != null) ContainerBadge(container)
            Text(page.title.ifBlank { page.url }, maxLines = 1, overflow = TextOverflow.Ellipsis,
              style = MaterialTheme.typography.bodyLarge)
            val detail = if (section == 2 && page.visited > 0)
              DateFormat.getTimeInstance(DateFormat.SHORT).format(Date(page.visited * 1000)) + " · " +
                SummitCore.shortAddress(page.url)
            else SummitCore.shortAddress(page.url)
            Text(detail, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall,
              color = MaterialTheme.colorScheme.onSurfaceVariant)
          }
          if (section == 2) {
            IconButton(onClick = {
              browser.privacy.removeHistory(page.url, page.container)
              revision++
            }) { Icon(SummitIcons.Close, "Remove") }
          }
        }
        }
      }
    }
    SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth().padding(12.dp)) {
      listOf("Bookmarks", "Reading List", "History").forEachIndexed { index, label ->
        SegmentedButton(selected = section == index, onClick = { section = index },
          shape = SegmentedButtonDefaults.itemShape(index, 3)) { Text(label, maxLines = 1) }
      }
    }
  }

  // Clear History for a time range, and the other browsing data if wanted (#529).
  if (confirmClear) {
    if (source < 0) ClearBrowsingDataDialog(browser, onDismiss = { confirmClear = false }, historyOnly = true, onCleared = { revision++ })
    else ClearSelectedHistory(browser, source, sources.getValue(source), { confirmClear = false }) { revision++ }
  }
}

/** A new folder, Import and Export of the bookmarks (#823), and what came of it. */
@Composable
private fun BookmarkFilesMenu(browser: Browser, onNewFolder: () -> Unit) {
  val files = browser.bookmarkFiles
  var open by remember { mutableStateOf(false) }
  // The system's file picker covers Summit: that is not leaving it (private tabs stay unlocked).
  val export = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/html")) { uri ->
    browser.leftForResult = false
    if (uri != null) files.export(uri)
  }
  val import = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
    browser.leftForResult = false
    if (uri != null) files.import(uri)
  }
  // A device without a file picker.
  fun choose(launch: () -> Unit) {
    open = false
    browser.leftForResult = true
    if (runCatching(launch).isFailure) browser.leftForResult = false
  }
  Box {
    IconButton(onClick = { open = true }, enabled = !files.working) { Icon(SummitIcons.More, "New folder, import and export") }
    DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
      DropdownMenuItem(text = { Text("New folder…") }, onClick = {
        open = false
        onNewFolder()
      })
      DropdownMenuItem(text = { Text("Import bookmarks…") }, onClick = { choose { import.launch(BOOKMARK_FILES) } })
      DropdownMenuItem(text = { Text("Export bookmarks…") }, onClick = { choose { export.launch("bookmarks.html") } })
    }
  }
  if (files.message.isNotEmpty()) AlertDialog(onDismissRequest = { files.dismiss() }, text = { Text(files.message) },
    confirmButton = { TextButton(onClick = { files.dismiss() }) { Text("OK") } })
}

/** A page of bookmarks from any browser, or Chrome's own file, which has no type. */
private val BOOKMARK_FILES = arrayOf("text/html", "application/xhtml+xml", "application/json", "text/plain", "application/octet-stream")

/** "Today", "Yesterday", or the date of the day of a time (milliseconds). */
private fun dayLabel(millis: Long): String {
  val day = Calendar.getInstance().apply { timeInMillis = millis }
  val today = Calendar.getInstance()
  fun same(a: Calendar, b: Calendar) = a.get(Calendar.YEAR) == b.get(Calendar.YEAR) && a.get(Calendar.DAY_OF_YEAR) == b.get(Calendar.DAY_OF_YEAR)
  if (same(day, today)) return "Today"
  today.add(Calendar.DAY_OF_YEAR, -1)
  if (same(day, today)) return "Yesterday"
  return DateFormat.getDateInstance(DateFormat.FULL).format(Date(millis))
}

/** The Library's search field: filters the list shown by title and address. */
@Composable
private fun LibrarySearch(query: String, hint: String, onChange: (String) -> Unit) {
  Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 4.dp).clip(RoundedCornerShape(20.dp))
    .background(MaterialTheme.colorScheme.surfaceContainerHighest).padding(start = 12.dp),
    verticalAlignment = Alignment.CenterVertically) {
    Icon(SummitIcons.Search, null, Modifier.size(18.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
    Box(Modifier.weight(1f).padding(horizontal = 10.dp, vertical = 10.dp)) {
      if (query.isEmpty()) Text(hint, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
      BasicTextField(query, onChange, singleLine = true, modifier = Modifier.fillMaxWidth(),
        textStyle = MaterialTheme.typography.bodyLarge.copy(color = MaterialTheme.colorScheme.onSurface),
        cursorBrush = SolidColor(MaterialTheme.colorScheme.primary),
        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search))
    }
    if (query.isNotEmpty()) IconButton(onClick = { onChange("") }) { Icon(SummitIcons.Close, "Clear search", Modifier.size(18.dp)) }
  }
}
