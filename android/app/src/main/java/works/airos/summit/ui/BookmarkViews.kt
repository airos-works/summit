package works.airos.summit.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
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
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.BookmarkEdit
import works.airos.summit.browser.Browser
import works.airos.summit.core.SummitCore

/** The Library's bookmarks in their folders (#941); a search looks through all of them. */
@Composable
internal fun BookmarkList(browser: Browser, query: String, folder: Long, modifier: Modifier, onFolder: (Long) -> Unit, onOpen: (String) -> Unit) {
  val edit = browser.bookmarkEdit
  val roots = remember(browser.bookmarksVersion, browser.bookmarkFiles.version) { SummitCore.bookmarkFolders() }
  // A folder that went meanwhile (Sync, an extension): the top.
  val path = remember(roots, folder) { SummitCore.bookmarkPath(roots, folder).ifEmpty { listOf(roots.last()) } }
  val here = path.last()
  val words = query.trim().split(Regex("\\s+")).filter { it.isNotEmpty() }
  val items = remember(roots, folder, query) {
    if (words.isEmpty()) here.children
    else roots.flatMap { it.pages() }.filter { page -> words.all { page.title.contains(it, ignoreCase = true) || page.url.contains(it, ignoreCase = true) } }
  }
  val top = here.id == BookmarkEdit.OTHER
  BackHandler(enabled = !top && words.isEmpty()) { onFolder(if (path.size > 1) path[path.size - 2].id else BookmarkEdit.OTHER) }
  LazyColumn(modifier) {
    if (words.isEmpty()) {
      if (top) item(key = "bar") { FolderRow(roots.first(), null) { onFolder(BookmarkEdit.BAR) } }
      else item(key = "back") {
        Row(Modifier.fillMaxWidth().heightIn(min = 52.dp)
          .clickable(role = Role.Button, onClickLabel = "Folder above") { onFolder(if (path.size > 1) path[path.size - 2].id else BookmarkEdit.OTHER) }
          .padding(horizontal = 16.dp),
          verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
          Icon(SummitIcons.Back, null, tint = MaterialTheme.colorScheme.primary)
          Text(path.filter { it.id != BookmarkEdit.OTHER }.joinToString(" › ") { it.title }, maxLines = 2, overflow = TextOverflow.Ellipsis,
            style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
        }
      }
    }
    if (items.isEmpty()) item(key = "empty") {
      Text(if (words.isNotEmpty()) "Nothing matches \u201c${query.trim()}\u201d."
        else if (top) "No bookmarks yet. Tap ☆ or Add Bookmark to keep a page here." else "This folder is empty.",
        color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(24.dp))
    }
    items(items, key = { it.id }) { item ->
      val menu = @Composable { BookmarkMenu(edit, item, moves = words.isEmpty(), first = item === items.first(), last = item === items.last()) }
      if (item.url.isEmpty()) FolderRow(item, menu) { onFolder(item.id) }
      else Row(Modifier.fillMaxWidth().clickable { onOpen(item.url) }.padding(start = 16.dp, top = 8.dp, bottom = 8.dp),
        verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
          Text(item.title.ifBlank { item.url }, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyLarge)
          Text(SummitCore.shortAddress(item.url), maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        menu()
      }
    }
  }
}

@Composable
private fun FolderRow(folder: SummitCore.BookmarkItem, menu: (@Composable () -> Unit)?, onClick: () -> Unit) {
  Row(Modifier.fillMaxWidth().heightIn(min = 60.dp).clickable(role = Role.Button, onClick = onClick).padding(start = 16.dp),
    verticalAlignment = Alignment.CenterVertically) {
    Icon(SummitIcons.Folder, null, Modifier.padding(end = 16.dp).size(24.dp), tint = MaterialTheme.colorScheme.primary)
    Column(Modifier.weight(1f)) {
      Text(folder.title.ifBlank { "Folder" }, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyLarge)
      val count = folder.pages().size
      Text(if (count == 0) "No bookmarks" else if (count == 1) "1 bookmark" else "$count bookmarks",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    menu?.invoke()
  }
}

@Composable
private fun BookmarkMenu(edit: BookmarkEdit, item: SummitCore.BookmarkItem, moves: Boolean, first: Boolean, last: Boolean) {
  var open by remember { mutableStateOf(false) }
  Box {
    IconButton(onClick = { open = true }) { Icon(SummitIcons.More, "Options for ${item.title.ifBlank { item.url }}") }
    DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
      fun act(run: () -> Unit): () -> Unit = {
        open = false
        run()
      }
      DropdownMenuItem(text = { Text("Edit…") }, onClick = act { edit.edit(item) })
      if (moves && !first) DropdownMenuItem(text = { Text("Move up") }, onClick = act { edit.step(item, -1) })
      if (moves && !last) DropdownMenuItem(text = { Text("Move down") }, onClick = act { edit.step(item, 1) })
      DropdownMenuItem(text = { Text("Delete") }, onClick = act { edit.remove(item) })
    }
  }
}

/** A bookmark's name, address and folder, or a folder's name and place. */
@Composable
internal fun BookmarkDialog(edits: BookmarkEdit, edit: BookmarkEdit.Edit) {
  val item = edit.item
  val isFolder = item == null || item.url.isEmpty()
  var title by remember(edit) { mutableStateOf(item?.title.orEmpty()) }
  var address by remember(edit) { mutableStateOf(item?.url.orEmpty()) }
  var folder by remember(edit) { mutableLongStateOf(edit.parent) }
  var wrong by remember(edit) { mutableStateOf(false) }
  var choosing by remember(edit) { mutableStateOf(false) }
  val folders = remember(edit) { edits.folders(item) }
  AlertDialog(
    onDismissRequest = { edits.edit = null },
    title = { Text(if (item == null) "New Folder" else if (isFolder) "Edit Folder" else "Edit Bookmark") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        OutlinedTextField(title, { title = it }, singleLine = true, label = { Text("Name") }, modifier = Modifier.fillMaxWidth())
        if (!isFolder) OutlinedTextField(address, {
          address = it
          wrong = false
        }, singleLine = true, label = { Text("Address") }, isError = wrong,
          supportingText = if (wrong) ({ Text("Summit cannot keep this address.") }) else null, modifier = Modifier.fillMaxWidth())
        Box {
          Column(Modifier.fillMaxWidth().clickable(role = Role.DropdownList) { choosing = true }.padding(vertical = 6.dp)) {
            Text("Folder", style = MaterialTheme.typography.bodyMedium)
            Text("${folders.firstOrNull { it.id == folder }?.title.orEmpty()} \u25BE", color = MaterialTheme.colorScheme.primary)
          }
          DropdownMenu(expanded = choosing, onDismissRequest = { choosing = false }) {
            for (choice in folders) DropdownMenuItem(text = { Text(choice.title, Modifier.padding(start = (choice.depth.coerceAtMost(8) * 16).dp)) },
              trailingIcon = if (choice.id == folder) ({ Icon(SummitIcons.Check, "Selected") }) else null,
              onClick = {
                choosing = false
                folder = choice.id
              })
          }
        }
      }
    },
    confirmButton = { TextButton(onClick = { wrong = !edits.save(edit, title, address, folder) }) { Text("Save") } },
    dismissButton = {
      if (item != null) TextButton(onClick = {
        edits.edit = null
        edits.remove(item)
      }) { Text("Delete") }
      TextButton(onClick = { edits.edit = null }) { Text("Cancel") }
    },
  )
}
