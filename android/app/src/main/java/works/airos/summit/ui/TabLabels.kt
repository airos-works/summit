package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab

/**
 * The icon the person gave a tab (#712), an emoji or one or two letters, where the site's icon would be: as large as
 * that one, whatever the font size. Decoration for screen readers, which have the tab's name beside it.
 */
@Composable
internal fun TabEmblem(emblem: String, size: Dp, modifier: Modifier = Modifier) {
  // Letters are wider than they are tall next to an emoji's square.
  val letters = emblem.all { it.code < 0x2000 }
  val text = with(LocalDensity.current) { (size * if (letters && emblem.length > 1) 0.68f else 0.84f).toSp() }
  Box(modifier.size(size), contentAlignment = Alignment.Center) {
    Text(emblem, maxLines = 1, softWrap = false, style = TextStyle(fontSize = text, fontWeight = FontWeight.Bold),
      modifier = Modifier.clearAndSetSemantics { })
  }
}

/** Rename and Change Icon in a tab's menu (TabMenuItems). */
@Composable
internal fun TabLabelMenuItems(browser: Browser, tab: Tab, dismiss: () -> Unit) {
  DropdownMenuItem(text = { Text("Rename tab…") }, onClick = {
    dismiss()
    browser.labelEdit = Browser.LabelEdit(tab, icon = false)
  })
  DropdownMenuItem(text = { Text("Change tab icon…") }, onClick = {
    dismiss()
    browser.labelEdit = Browser.LabelEdit(tab, icon = true)
  })
}

// A few to start from; the field takes any emoji the keyboard has.
private val suggestions = listOf("⭐", "❤️", "🔥", "✅", "📌", "📝", "📚", "💼", "🏠", "🛒", "✈️", "💰",
  "🎵", "🎬", "🎮", "📷", "💬", "📧", "📅", "📈", "🔧", "🧪", "🍳", "⚽")

/** A tab's name, or its icon: emptied, the page's own title or icon shows again. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun TabLabelDialog(browser: Browser, edit: Browser.LabelEdit) {
  val tab = edit.tab
  val dismiss = { browser.labelEdit = null }
  if (tab !in browser.tabs || (tab.private && browser.privateLocked)) {
    LaunchedEffect(edit) { dismiss() }
    return
  }
  val requester = remember { FocusRequester() }
  // The name is replaced by typing, as the address field's text is.
  var value by remember(edit) {
    val text = if (edit.icon) tab.emblem else tab.name.ifEmpty { tab.pageTitle }
    mutableStateOf(TextFieldValue(text, TextRange(0, text.length)))
  }
  fun save(text: String) {
    dismiss()
    if (tab !in browser.tabs) return
    if (edit.icon) browser.setLabel(tab, icon = text)
    // The page's own title left as it was is no name: the tab goes on following the page.
    else if (tab.name.isNotEmpty() || text != tab.pageTitle) browser.setLabel(tab, name = text)
  }
  AlertDialog(
    onDismissRequest = dismiss,
    title = { Text(if (edit.icon) "Change Tab Icon" else "Rename Tab") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        OutlinedTextField(
          value, onValueChange = { value = it }, singleLine = true,
          label = { Text(if (edit.icon) "An emoji, or one or two letters" else "Name") },
          keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done,
            capitalization = if (edit.icon) KeyboardCapitalization.None else KeyboardCapitalization.Sentences),
          keyboardActions = KeyboardActions(onDone = { save(value.text) }),
          modifier = Modifier.fillMaxWidth().focusRequester(requester),
        )
        if (edit.icon) FlowRow(Modifier.fillMaxWidth().padding(top = 12.dp)) {
          for (emoji in suggestions) {
            Box(Modifier.size(48.dp).clip(RoundedCornerShape(12.dp)).clickable(role = Role.Button) { save(emoji) },
              contentAlignment = Alignment.Center) { Text(emoji, style = androidx.compose.material3.MaterialTheme.typography.titleLarge) }
          }
        } else Text("Leave it empty for the page’s own title.", Modifier.padding(top = 8.dp).heightIn(min = 20.dp),
          style = androidx.compose.material3.MaterialTheme.typography.bodySmall)
      }
    },
    confirmButton = { TextButton(onClick = { save(value.text) }) { Text("Save") } },
    dismissButton = {
      if (if (edit.icon) tab.emblem.isNotEmpty() else tab.name.isNotEmpty())
        TextButton(onClick = { save("") }) { Text(if (edit.icon) "Remove Icon" else "Use Page Title") }
      TextButton(onClick = dismiss) { Text("Cancel") }
    },
  )
  LaunchedEffect(edit) { if (!edit.icon) runCatching { requester.requestFocus() } }
}
