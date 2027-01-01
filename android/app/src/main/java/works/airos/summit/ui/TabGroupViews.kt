package works.airos.summit.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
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
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.zIndex
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.browser.TabGroup
import works.airos.summit.browser.TabGroups

private val groupColors = mapOf(
  "grey" to Color(0xFF5F6368), "blue" to Color(0xFF1A73E8), "red" to Color(0xFFD93025), "yellow" to Color(0xFFE37400),
  "green" to Color(0xFF188038), "pink" to Color(0xFFD01884), "purple" to Color(0xFF9334E6), "cyan" to Color(0xFF007B83),
  "orange" to Color(0xFFC26401),
)

internal fun groupColor(name: String) = groupColors[name] ?: Color(0xFF5F6368)
internal fun groupName(group: TabGroup) = group.title.ifEmpty { "Unnamed group" }
private fun tabCount(count: Int) = if (count == 1) "1 tab" else "$count tabs"

/** A line under a tab of a group, in the tablet's strip and the vertical tabs. */
internal fun Modifier.groupLine(tab: Tab): Modifier {
  val group = tab.group ?: return this
  return drawBehind {
    val width = 3.dp.toPx()
    drawLine(groupColor(group.color), Offset(0f, size.height - width / 2), Offset(size.width, size.height - width / 2), width)
  }
}

/** The group's name on its first tab in a strip; a tap opens the group's menu. */
@Composable
internal fun GroupChip(browser: Browser, tab: Tab, modifier: Modifier = Modifier) {
  val group = tab.group ?: return
  if (browser.tabs.firstOrNull { it.group === group } !== tab) return
  var menu by remember { mutableStateOf(false) }
  Box(modifier) {
    Text(group.title.ifEmpty { "${browser.groups.tabs(group).size}" }, maxLines = 1, overflow = TextOverflow.Ellipsis,
      style = MaterialTheme.typography.labelMedium, color = Color.White,
      modifier = Modifier.widthIn(max = 72.dp).clip(RoundedCornerShape(6.dp)).background(groupColor(group.color))
        .clickable(role = Role.Button, onClickLabel = "Group options") { menu = true }
        .semantics { contentDescription = "Group ${groupName(group)}" }.padding(horizontal = 6.dp, vertical = 3.dp))
    DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) { GroupMenuItems(browser, group) { menu = false } }
  }
}

@Composable
internal fun GroupMenuItems(browser: Browser, group: TabGroup, dismiss: () -> Unit) {
  @Composable fun item(label: String, action: () -> Unit) = DropdownMenuItem(text = { Text(label) }, onClick = {
    dismiss()
    action()
  })
  val tabs = browser.groups.tabs(group)
  item("Edit group…") { browser.groups.editing = TabGroups.Edit(group, emptyList()) }
  tabs.lastOrNull()?.let { last -> item("New tab in group") { browser.newTab(private = last.private, tor = last.tor, after = last) } }
  if (tabs.any { it.live && it !== browser.visibleTab }) item("Unload tabs") { browser.groups.unload(group) }
  item("Copy links") { browser.spaces.copyGroup(group) }
  item("Ungroup") { browser.groups.ungroup(group) }
  item("Close group") { browser.groups.close(group) }
}

/** Add to Group and Remove from Group in a tab's menu (TabMenuItems). */
@Composable
internal fun GroupTabMenuItems(browser: Browser, tab: Tab, dismiss: () -> Unit) {
  if (tab.pinned) return
  DropdownMenuItem(text = { Text(if (tab.group == null) "Add to group…" else "Move to group…") }, onClick = {
    dismiss()
    val groups = browser.groups.all(tab.private).filter { it !== tab.group }
    if (groups.isEmpty()) browser.groups.editing = TabGroups.Edit(null, listOf(tab)) else browser.groups.choosing = tab
  })
  if (tab.group != null) DropdownMenuItem(text = { Text("Remove from group") }, onClick = {
    dismiss()
    browser.groups.remove(tab)
  })
}

/** The dialogs for [TabGroups.editing] and [TabGroups.choosing]; one place for every list of tabs. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun TabGroupDialogs(browser: Browser) {
  val groups = browser.groups
  groups.choosing?.let { tab ->
    AlertDialog(onDismissRequest = { groups.choosing = null }, title = { Text("Add to group") }, text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        @Composable fun choice(label: String, color: Color?, action: () -> Unit) =
          Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).clip(RoundedCornerShape(12.dp)).clickable(role = Role.Button) {
            groups.choosing = null
            if (tab in browser.tabs) action()
          }, verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.padding(horizontal = 12.dp).size(18.dp), contentAlignment = Alignment.Center) {
              if (color == null) Icon(SummitIcons.Add, null) else Box(Modifier.size(14.dp).background(color, CircleShape))
            }
            Text(label, maxLines = 1, overflow = TextOverflow.Ellipsis)
          }
        for (group in groups.all(tab.private)) if (group !== tab.group)
          choice(groupName(group) + " · " + tabCount(groups.tabs(group).size), groupColor(group.color)) { groups.add(tab, group) }
        choice("New group…", null) { groups.editing = TabGroups.Edit(null, listOf(tab)) }
      }
    }, confirmButton = { TextButton(onClick = { groups.choosing = null }) { Text("Cancel") } })
  }
  groups.editing?.let { edit ->
    val private = edit.tabs.firstOrNull()?.private ?: (edit.group?.let { groups.tabs(it).firstOrNull()?.private } == true)
    var name by remember(edit) {
      val text = edit.group?.title ?: groups.suggestName(edit.tabs)
      mutableStateOf(TextFieldValue(text, TextRange(0, text.length)))
    }
    var color by remember(edit) { mutableStateOf(edit.group?.color ?: groups.freeColor(private)) }
    fun save() {
      groups.editing = null
      if (edit.group != null) groups.edit(edit.group, name.text, color) else groups.create(edit.tabs, name.text, color)
    }
    AlertDialog(onDismissRequest = { groups.editing = null }, title = { Text(if (edit.group == null) "New group" else "Edit group") },
      text = {
        Column(Modifier.verticalScroll(rememberScrollState())) {
          OutlinedTextField(name, onValueChange = { name = it }, label = { Text("Name") }, singleLine = true, modifier = Modifier.fillMaxWidth(),
            keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done, capitalization = KeyboardCapitalization.Sentences),
            keyboardActions = KeyboardActions(onDone = { save() }))
          FlowRow(Modifier.fillMaxWidth().padding(top = 12.dp)) {
            for (choice in TabGroups.COLORS) Box(Modifier.size(48.dp).clip(CircleShape)
              .selectable(selected = choice == color, role = Role.RadioButton) { color = choice }
              .semantics { contentDescription = choice.replaceFirstChar { it.uppercase() } }, contentAlignment = Alignment.Center) {
              Box(Modifier.size(28.dp).background(groupColor(choice), CircleShape), contentAlignment = Alignment.Center) {
                if (choice == color) Icon(SummitIcons.Check, null, Modifier.size(18.dp), tint = Color.White)
              }
            }
          }
        }
      },
      confirmButton = { TextButton(onClick = { save() }) { Text("Save") } },
      dismissButton = { TextButton(onClick = { groups.editing = null }) { Text("Cancel") } })
  }
}

/** A group in the tab switcher: its name, and its first four pages. [tab] is its first tab, which stands for it in the grid. */
@Composable
internal fun GroupCard(browser: Browser, group: TabGroup, tab: Tab, aspect: Float, modifier: Modifier, reorder: TabReorder, onOpen: () -> Unit) {
  var menu by remember { mutableStateOf(false) }
  val tabs = browser.tabs.filter { it.group === group }
  val current = browser.selected?.group === group
  val lifted = reorder.tab === tab
  val colors = MaterialTheme.colorScheme
  val shape = RoundedCornerShape(18.dp)
  val color = groupColor(group.color)
  Column(modifier.zIndex(if (lifted) 1f else 0f).graphicsLayer {
    if (lifted) {
      translationX = reorder.offset.x
      translationY = reorder.offset.y
      scaleX = 1.04f
      scaleY = 1.04f
    }
  }.then(if (lifted) Modifier.shadow(8.dp, shape).background(colors.surfaceContainerHigh) else Modifier)
    .semantics(mergeDescendants = true) { selected = current }.clickable(onClickLabel = "Open group", onClick = onOpen)
    .tabReorder(reorder, tab, back = "Move group back", forward = "Move group forward") { menu = true }) {
    Row(Modifier.fillMaxWidth().height(48.dp).padding(start = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      Box(Modifier.padding(end = 8.dp).size(14.dp).background(color, CircleShape))
      Text(groupName(group), maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.labelLarge,
        color = if (current) colors.primary else colors.onSurface, modifier = Modifier.weight(1f))
      Box {
        IconButton(onClick = { menu = true }, modifier = Modifier.size(48.dp)) { Icon(SummitIcons.More, "Group options", Modifier.size(19.dp)) }
        DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) { GroupMenuItems(browser, group) { menu = false } }
      }
    }
    Box(Modifier.fillMaxWidth().aspectRatio(aspect).clip(shape).background(if (current) colors.primaryContainer else colors.surfaceContainer)
      .border(if (current) 3.dp else 1.dp, if (current) colors.primary else colors.outlineVariant, shape).padding(8.dp)) {
      Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
        for (row in 0..1) Row(Modifier.weight(1f), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
          for (place in 0..1) {
            val index = row * 2 + place
            Box(Modifier.weight(1f).fillMaxSize().clip(RoundedCornerShape(10.dp))
              .background(if (index < tabs.size) colors.surface else Color.Transparent), contentAlignment = Alignment.Center) {
              if (index == 3 && tabs.size > 4) Text("+${tabs.size - 3}", style = MaterialTheme.typography.titleMedium)
              else tabs.getOrNull(index)?.let { SmallPage(it, 24.dp) }
            }
          }
        }
      }
    }
    Text(tabCount(tabs.size), style = MaterialTheme.typography.bodySmall, color = colors.onSurfaceVariant,
      modifier = Modifier.padding(start = 4.dp, top = 2.dp))
  }
}

@Composable
private fun SmallPage(tab: Tab, size: Dp) {
  val picture = tab.picture
  val icon = tab.icon
  when {
    picture != null -> Image(picture, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop, alignment = Alignment.TopStart)
    tab.emblem.isNotEmpty() -> TabEmblem(tab.emblem, size)
    icon != null -> Image(icon, null, Modifier.size(size))
    else -> Text(tab.displayTitle.take(1).uppercase(), style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.primary)
  }
}
