package works.airos.summit.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.DpSize
import androidx.compose.ui.unit.dp
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Spaces
import works.airos.summit.core.SummitCore

/** The tab screen's space selector, favourites and pins. Drilling into a
 * folder keeps the height fixed even for a large imported sidebar. */
@Composable
internal fun SpaceBar(browser: Browser, onDone: () -> Unit) {
  val spaces = browser.spaces
  val current = spaces.current
  var parent by remember(current.id) { mutableStateOf("") }
  val folder = spaces.pins[parent]?.takeIf { it.folder && !it.hidden && (it.space == "*" || it.space == current.id) }
  val rows = spaces.pins.values.filter {
    !it.hidden && !current.shut && it.parent == (folder?.id ?: "") && (it.space == "*" || it.space == current.id)
  }
  var menu by remember { mutableStateOf(false) }
  var action by remember { mutableStateOf("") }
  var item by remember { mutableStateOf("") }
  var importing by remember { mutableStateOf(false) }
  val export = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/html")) { uri ->
    browser.leftForResult = false
    if (uri != null) browser.bookmarkFiles.exportSpaces(uri, spaces.openTabs())
  }
  val choose = { what: String, id: String ->
    menu = false
    action = what
    item = id
  }
  Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp), verticalAlignment = Alignment.CenterVertically) {
    val state = androidx.compose.foundation.lazy.rememberLazyListState()
    LaunchedEffect(current.id) { state.scrollToItem(spaces.list.indexOf(current).coerceAtLeast(0)) }
    LazyRow(Modifier.weight(1f), state = state, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
      items(spaces.list, key = { it.id }) { space ->
        FilterChip(selected = space == current, onClick = { if (space != current) spaces.switchTo(space.id) },
          leadingIcon = if (space.color.isEmpty()) null else ({
            Box(Modifier.size(10.dp).background(groupColor(space.color), CircleShape))
          }),
          trailingIcon = if (!space.lock) null else ({
            Icon(SummitIcons.Lock, if (space.shut) "Locked" else "Unlocked", Modifier.size(16.dp),
              tint = LocalContentColor.current.copy(alpha = if (space.shut) 1f else 0.5f))
          }),
          label = { Text((space.icon + " " + space.name).trim(), Modifier.widthIn(max = 180.dp),
            maxLines = 1, overflow = TextOverflow.Ellipsis) })
      }
    }
    IconButton(onClick = { choose("New space", "") }, enabled = spaces.list.size < 32) {
      Icon(SummitIcons.Add, "New space")
    }
    Box {
      IconButton(onClick = { menu = true }) { Icon(SummitIcons.More, "Space options") }
      DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
        if (current.shut) DropdownMenuItem(text = { Text("Unlock space") }, onClick = {
          menu = false
          browser.spaceLocks.unlock(current)
        }) else {
        DropdownMenuItem(text = { Text("Rename space") }, onClick = { choose("Rename space", current.id) })
        DropdownMenuItem(text = { Text("Close unpinned tabs") }, onClick = {
          menu = false
          browser.archive.clear(current.id)
        })
        DropdownMenuItem(text = { Text("Return all pinned tabs to their pages") }, onClick = {
          menu = false
          spaces.returnPins()
        })
        DropdownMenuItem(text = { Text("Archive unused tabs") }, onClick = { choose("Hours", current.id) })
        DropdownMenuItem(text = { Text(if (current.lock) "Lock space now" else "Lock this space…") }, onClick = {
          menu = false
          browser.spaceLocks.lock(current)
        })
        if (current.lock) DropdownMenuItem(text = { Text("Lock options…") }, onClick = {
          menu = false
          browser.spaceLocks.editing = current
        })
        DropdownMenuItem(text = { Text("Delete space") }, enabled = spaces.list.size > 1,
          onClick = { choose("Delete space", current.id) })
        DropdownMenuItem(text = { Text("Copy links") }, onClick = {
          menu = false
          spaces.copySpace(current.id)
        })
        DropdownMenuItem(text = { Text("New folder") }, onClick = { choose("New folder", folder?.id ?: "") })
        }
        if (spaces.gone.isNotEmpty()) DropdownMenuItem(text = { Text("Unlock the tabs of a deleted space") }, onClick = {
          menu = false
          browser.spaceLocks.unlockGone()
        })
        DropdownMenuItem(text = { Text("Export spaces") }, onClick = {
          menu = false
          // The system's file picker covers Summit: that is not leaving it.
          browser.leftForResult = true
          if (runCatching { export.launch("spaces.html") }.isFailure) browser.leftForResult = false
        })
        DropdownMenuItem(text = { Text("Import from Arc") }, onClick = { menu = false; importing = true })
        if (spaces.canUndo) DropdownMenuItem(text = { Text("Undo import") }, onClick = {
          menu = false
          spaces.undoImport()
        })
      }
    }
  }
  if (folder != null || rows.isNotEmpty()) LazyRow(
    Modifier.fillMaxWidth(), contentPadding = PaddingValues(horizontal = 12.dp),
    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp),
  ) {
    if (folder != null) item {
      TextButton(onClick = { parent = folder.parent }) {
        Icon(SummitIcons.Back, "Up one folder")
        Text(folder.title, Modifier.widthIn(max = 100.dp), maxLines = 1, overflow = TextOverflow.Ellipsis)
      }
    }
    items(rows, key = { it.id }) { pin ->
      val tab = browser.tabs.find { it.pinId == pin.id }
      InputChip(selected = browser.selected?.pinId == pin.id, onClick = {
        if (pin.folder) parent = pin.id else if (spaces.open(pin.id)) onDone()
      }, label = { Text(pin.title, Modifier.widthIn(max = 140.dp), maxLines = 1, overflow = TextOverflow.Ellipsis) },
        leadingIcon = {
          when {
            pin.folder -> Icon(SummitIcons.Folder, "Folder")
            pin.space == "*" -> Box {
              Icon(SummitIcons.Star, if (tab?.leftPin == true) "Favorite, $NOT_ON_PIN" else "Favorite")
              if (tab?.leftPin == true) LeftPinDot()
            }
            else -> PinnedIcon(browser, tab, DpSize(32.dp, 32.dp)) { Icon(SummitIcons.Pin, "Pinned tab") }
          }
        }, trailingIcon = {
          IconButton(onClick = { choose("Options", pin.id) }, modifier = Modifier.size(32.dp)) {
            Icon(SummitIcons.More, "Options for " + pin.title, Modifier.size(18.dp))
          }
        })
    }
  }
  val pin = spaces.pins[item]
  val dismiss = { action = "" }
  if (action == "Options" && pin != null)
    PinOptions(browser, pin, dismiss, openAll = {
      val (ids, ask) = spaces.pinsIn(pin.id)
      when {
        ids.isEmpty() -> { dismiss(); browser.showBarMessage(Browser.BarMessage("This folder has no pins")) }
        ask -> choose("Open all", pin.id)
        else -> { dismiss(); if (spaces.openAll(ids)) onDone() }
      }
    }) { choose("Rename", pin.id) }
  else if (action == "Open all" && pin != null) {
    val ids = remember(pin.id) { spaces.pinsIn(pin.id).first }
    AlertDialog(onDismissRequest = dismiss, title = { Text("Open ${ids.size} pinned tabs?") },
      text = { Text("The first one is shown. The others load when you open them.") },
      confirmButton = { TextButton(onClick = { dismiss(); if (spaces.openAll(ids)) onDone() }) { Text("Open all") } },
      dismissButton = { TextButton(onClick = dismiss) { Text("Cancel") } })
  }
  else if (action == "Hours") SpaceHoursDialog(browser, current, dismiss)
  else if (action == "Delete space") {
    AlertDialog(onDismissRequest = dismiss, title = { Text("Delete " + current.name + "?") },
      text = { Text("Its tabs and pins will appear in the first remaining space.") },
      confirmButton = { TextButton(onClick = { dismiss(); spaces.change("deleteSpace", item) }) { Text("Delete") } },
      dismissButton = { TextButton(onClick = dismiss) { Text("Cancel") } })
  } else if (action.isNotEmpty() && action != "Options") {
    var name by remember(action, item) {
      mutableStateOf(when (action) { "Rename space" -> current.name; "Rename" -> pin?.title.orEmpty(); else -> "" })
    }
    AlertDialog(onDismissRequest = dismiss, title = { Text(action) },
      text = { OutlinedTextField(name, { name = it }, label = { Text("Name") }, singleLine = true) },
      confirmButton = { TextButton(enabled = name.isNotBlank(), onClick = {
        when (action) {
          "New space" -> spaces.change("newSpace", name = name)
          "Rename space" -> spaces.change("renameSpace", item, name)
          "New folder" -> spaces.change("folder", name = name, space = pin?.space ?: current.id, parent = item)
          "Rename" -> spaces.change("renamePin", item, name)
        }
        dismiss()
      }) { Text("Save") } },
      dismissButton = { TextButton(onClick = dismiss) { Text("Cancel") } })
  }
  if (importing) SidebarImport(browser) { importing = false }
}

@Composable
private fun PinOptions(browser: Browser, pin: Spaces.Pin, dismiss: () -> Unit, openAll: () -> Unit, rename: () -> Unit) {
  val spaces = browser.spaces
  fun move(space: String, parent: String = "") {
    dismiss()
    spaces.change("movePin", pin.id, space = space, parent = parent)
  }
  AlertDialog(onDismissRequest = dismiss, title = { Text(pin.title, maxLines = 2, overflow = TextOverflow.Ellipsis) },
    text = {
      androidx.compose.foundation.lazy.LazyColumn {
        item {
          browser.tabs.find { it.pinId == pin.id && it.leftPin }?.let { tab ->
            TextButton(onClick = { dismiss(); spaces.backToPin(tab) }) { Text("Back to pinned page") }
          }
          if (pin.folder) {
            TextButton(onClick = openAll) { Text("Open all") }
            TextButton(onClick = { dismiss(); spaces.copyFolder(pin) }) { Text("Copy links") }
          }
          TextButton(onClick = rename) { Text("Rename") }
          TextButton(onClick = { dismiss(); spaces.change("deletePin", pin.id) }) {
            Text(if (pin.folder) "Remove folder and keep tabs" else "Unpin")
          }
          HorizontalDivider()
          Text("Move to", style = MaterialTheme.typography.labelLarge, modifier = Modifier.padding(vertical = 8.dp))
          TextButton(onClick = { move("*") }) { Text("Favorites") }
        }
        items(spaces.list) { space -> TextButton(onClick = { move(space.id) }) { Text(space.name) } }
        items(spaces.pins.values.filter { it.folder && !it.hidden && it.id != pin.id }) { target ->
          TextButton(onClick = { move(target.space, target.id) }) {
            Icon(SummitIcons.Folder, "Folder")
            Text(target.title)
          }
        }
      }
    }, confirmButton = { TextButton(onClick = dismiss) { Text("Cancel") } })
}

@Composable
private fun SidebarImport(browser: Browser, dismiss: () -> Unit) {
  val context = LocalContext.current
  val scope = rememberCoroutineScope()
  var message by remember { mutableStateOf("Choose StorableSidebar.json or Arc Data Export.md.\n\n" + SummitCore.sidebarLocation()) }
  var previewId by remember { mutableLongStateOf(0L) }
  var changed by remember { mutableStateOf(false) }
  // Of the list of links: what it says, and the preview of the other choice.
  var note by remember { mutableStateOf("") }
  var asOpen by remember { mutableStateOf("") }
  var open by remember { mutableStateOf(false) }
  DisposableEffect(Unit) {
    onDispose { if (previewId != 0L) SummitCore.discardSidebar(previewId) }
  }
  var busy by remember { mutableStateOf(false) }
  var done by remember { mutableStateOf(false) }
  val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
    if (uri != null) scope.launch {
      busy = true
      val preview = withContext(Dispatchers.IO) {
        runCatching {
          val file = File.createTempFile("sidebar-", ".json", context.cacheDir)
          try {
            context.contentResolver.openInputStream(uri)!!.use { input ->
              file.outputStream().use { output ->
                val buffer = ByteArray(32768)
                var remaining = 32 * 1024 * 1024
                while (true) {
                  val count = input.read(buffer)
                  if (count < 0) break
                  remaining -= count
                  require(remaining >= 0)
                  output.write(buffer, 0, count)
                }
              }
            }
            JSONObject(SummitCore.importSidebar(file.path, "", 0, false))
          } finally {
            file.delete()
          }
        }.getOrNull()
      }
      previewId = preview?.optLong("id") ?: 0L
      message = preview?.optString("preview")?.takeIf { it.isNotEmpty() } ?:
        ((preview?.optString("error")?.ifEmpty { null } ?: "This file could not be read, or it is larger than 32 MB.") + " Nothing was changed.")
      note = preview?.optString("note").orEmpty()
      asOpen = preview?.optString("asOpen").orEmpty()
      open = false
      busy = false
    }
  }
  AlertDialog(onDismissRequest = { if (!busy) dismiss() }, title = { Text("Import from Arc") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        val list = !busy && !done && previewId != 0L && note.isNotEmpty()
        Text(if (busy) "Reading the file…" else if (list && open) asOpen else message)
        if (list) {
          Text(note, Modifier.padding(top = 12.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
          Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).toggleable(open, role = Role.Checkbox) { open = it }, verticalAlignment = Alignment.CenterVertically) {
            Checkbox(open, onCheckedChange = null)
            Text("As open tabs, not pinned", Modifier.padding(start = 12.dp))
          }
        }
      }
    },
    confirmButton = {
      TextButton(enabled = !busy, onClick = {
        when {
          done -> dismiss()
          previewId == 0L -> picker.launch(arrayOf("*/*"))
          else -> {
            browser.saveSession()
            val result = JSONObject(SummitCore.importSidebar("", browser.spaces.active, previewId, open))
            val summary = result.optString("summary")
            changed = summary.isNotEmpty()
            if (changed) browser.spaces.imported(result)
            val notes = result.optJSONArray("notes")
            message = buildString {
              append(if (!result.has("summary")) "Import failed." else summary.ifEmpty { "There was nothing new to bring over." })
              if (notes != null) for (i in 0 until notes.length()) append("\n" + notes.getString(i))
            }
            done = true
          }
        }
      }) { Text(when { done -> "Done"; previewId != 0L -> "Import"; else -> "Choose file" }) }
    }, dismissButton = {
      if (!done) TextButton(enabled = !busy, onClick = dismiss) { Text("Cancel") }
      else if (changed && browser.spaces.canUndo) TextButton(onClick = { browser.spaces.undoImport(); dismiss() }) { Text("Undo import") }
    })
}
