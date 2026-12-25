package works.airos.summit.ui

import android.text.format.Formatter
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.FormResends
import works.airos.summit.browser.HomeScreen
import works.airos.summit.browser.PageTranslation
import works.airos.summit.browser.Speech
import works.airos.summit.browser.Tab
import works.airos.summit.browser.WebApps
import works.airos.summit.core.SummitCore

private fun copy(context: android.content.Context, label: String, text: String) {
  works.airos.summit.browser.Clips.put(context, label, text)
}

/** Text whose language no voice of the device speaks (#1125). */
@Composable
internal fun MissingVoiceDialog(speech: Speech, missing: Speech.Missing) = AlertDialog(
  onDismissRequest = { speech.answer(missing, false) },
  title = { Text("No ${missing.language} voice") },
  text = { Text((if (missing.offline) "This device has no ${missing.language} voice that works without the internet, and Summit sends no text of private tabs to a voice service."
    else "This device has no voice for ${missing.language}.") + " You can add one in Android\u2019s settings.") },
  confirmButton = { TextButton(onClick = { speech.openSettings(missing) }) { Text("Voice Settings") } },
  dismissButton = { TextButton(onClick = { speech.answer(missing, true) }) { Text("Read Anyway") } },
)

/** A form that would be sent again (#912). Enter on a keyboard means Cancel too. */
@Composable
internal fun FormResendDialog(browser: Browser, question: FormResends.Question) = key(question) {
  val cancel = remember { FocusRequester() }
  val settled = settled(question)
  AlertDialog(
    onDismissRequest = { settled { browser.forms.answer(question, false) } },
    title = { Text(question.title) },
    text = { Text(question.text) },
    confirmButton = { TextButton(onClick = { settled { browser.forms.answer(question, true) } }) { Text(question.confirm) } },
    dismissButton = {
      TextButton(onClick = { settled { browser.forms.answer(question, false) } }, modifier = Modifier.focusRequester(cancel)) { Text(question.cancel) }
      LaunchedEffect(Unit) { cancel.requestFocus() }
    },
  )
}

/** What a page's menu and the bar of selected text open over the page (#951). */
@Composable
internal fun PageDialogs(browser: Browser) {
  val tab = browser.selected
  val hidden = tab == null || (tab.private && browser.privateLocked)
  browser.speech.missing?.let { MissingVoiceDialog(browser.speech, it) }
  browser.source?.let { source ->
    if (source.tab !== tab || hidden) LaunchedEffect(source) { browser.source = null }
    else SourceScreen(source) { browser.source = null }
  }
  browser.camera.question?.let { asked ->
    if (asked.tab !== tab || hidden) LaunchedEffect(asked) { browser.camera.cancel() }
    else CameraDialog(browser.camera, asked)
  }
  browser.homeScreenPage?.let { page ->
    if (page !== tab || hidden) LaunchedEffect(page) { browser.homeScreenPage = null }
    else AddToHomeScreenDialog(browser, page)
  }
  browser.translation.selected?.let { selected ->
    if (selected.tab !== tab || hidden) LaunchedEffect(selected) { browser.translation.closeSelected() }
    else SelectionTranslationDialog(browser.translation, selected)
  }
}

/** For a page's file field (#1005): the camera, or the files. */
@Composable
private fun CameraDialog(camera: works.airos.summit.browser.PageCamera, asked: works.airos.summit.browser.PageCamera.Question) {
  @Composable fun choice(icon: androidx.compose.ui.graphics.vector.ImageVector, text: String, action: () -> Unit) =
    Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).clickable(onClick = action).padding(horizontal = 8.dp, vertical = 14.dp),
      verticalAlignment = Alignment.CenterVertically) {
      Icon(icon, contentDescription = null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
      Text(text, Modifier.padding(start = 16.dp), style = MaterialTheme.typography.bodyLarge)
    }
  AlertDialog(
    onDismissRequest = camera::cancel,
    title = { Text(if (!asked.video) "Add a Picture" else if (!asked.photo) "Add a Video" else "Add a Picture or Video") },
    text = {
      Column {
        if (asked.photo) choice(SummitIcons.Camera, "Take Photo") { camera.take(video = false) }
        if (asked.video) choice(SummitIcons.Play, "Record Video") { camera.take(video = true) }
        choice(SummitIcons.Article, "Choose File") { camera.chooseFile() }
      }
    },
    confirmButton = {},
    dismissButton = { TextButton(onClick = camera::cancel) { Text("Cancel") } },
  )
}

@Composable
private fun SourceScreen(source: Browser.Source, onDone: () -> Unit) {
  val context = LocalContext.current
  BackHandler(onBack = onDone)
  Surface(Modifier.fillMaxSize()) {
    Column(Modifier.fillMaxSize().safeDrawingPadding()) {
      PanelTitle("Page Source", onDone)
      Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(SummitCore.shortAddress(source.url), Modifier.weight(1f), maxLines = 1, overflow = TextOverflow.Ellipsis,
          style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        // The clipboard takes no more than a megabyte from an app.
        if (source.lines.sumOf { it.length + 1 } <= 400_000)
          TextButton(onClick = { copy(context, "Page source", source.lines.joinToString("\n")) }) { Text("Copy all") }
      }
      SelectionContainer(Modifier.weight(1f)) {
        LazyColumn(Modifier.fillMaxSize().padding(horizontal = 8.dp)) {
          itemsIndexed(source.lines) { index, line ->
            Row {
              Text("${index + 1}", Modifier.width(48.dp).padding(end = 8.dp), textAlign = TextAlign.End, fontFamily = FontFamily.Monospace,
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
              Text(line, Modifier.weight(1f), fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
            }
          }
        }
      }
    }
  }
}

@Composable
private fun AddToHomeScreenDialog(browser: Browser, tab: Tab) {
  val context = LocalContext.current
  val title = remember(tab) { tab.title.ifBlank { android.net.Uri.parse(tab.url).host.orEmpty() }.take(60) }
  var name by remember(tab) { mutableStateOf(title) }
  var plan by remember(tab) { mutableStateOf<WebApps.Plan?>(null) }
  var looked by remember(tab) { mutableStateOf(false) }
  var window by remember(tab) { mutableStateOf(true) }
  LaunchedEffect(tab) {
    plan = WebApps.plan(tab)
    // What was typed meanwhile stays.
    plan?.takeIf { it.window && name == title }?.let { name = it.name.take(60) }
    looked = true
  }
  val app = plan?.takeIf { it.window }
  val dismiss = { browser.homeScreenPage = null }
  AlertDialog(
    onDismissRequest = dismiss,
    title = { Text("Add to Home Screen") },
    text = {
      Column {
        OutlinedTextField(name, { name = it }, singleLine = true, label = { Text("Name") }, modifier = Modifier.fillMaxWidth())
        Text(SummitCore.shortAddress(if (app != null && window) app.url else tab.url), Modifier.padding(top = 8.dp), maxLines = 1, overflow = TextOverflow.Ellipsis,
          style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (app != null) Row(Modifier.fillMaxWidth().padding(top = 8.dp).toggleable(window, role = Role.Switch) { window = it },
          verticalAlignment = Alignment.CenterVertically) {
          Text("Open as an app, in a window of its own", Modifier.weight(1f).padding(end = 12.dp))
          Switch(window, onCheckedChange = null)
        }
      }
    },
    // The site says within moments whether it is an app, and which icon it has.
    confirmButton = { TextButton(enabled = looked, onClick = {
      dismiss()
      val icon = plan?.icon ?: tab.icon?.asAndroidBitmap()
      val added = if (app != null && window) HomeScreen.add(context, app.url, name, icon, WebApps.App(app.url, name, tab.container?.id ?: 0))
        else HomeScreen.add(context, tab.url, name, icon)
      if (!added) browser.showBarMessage(Browser.BarMessage("The Home screen did not take the page"))
    }) { Text("Add") } },
    dismissButton = { TextButton(onClick = dismiss) { Text("Cancel") } },
  )
}

@Composable
private fun SelectionTranslationDialog(translation: PageTranslation, selected: PageTranslation.Selected) {
  val context = LocalContext.current
  AlertDialog(
    onDismissRequest = translation::closeSelected,
    title = { Text(selected.languages.ifEmpty { "Translate" }) },
    text = {
      when (selected.phase) {
        PageTranslation.Phase.Offer -> Text("Download language files (${Formatter.formatShortFileSize(context, selected.bytes)})? " +
          "Summit then translates on this device.")
        PageTranslation.Phase.Translated, PageTranslation.Phase.Error -> SelectionContainer {
          Text(selected.message, Modifier.verticalScroll(rememberScrollState()))
        }
        else -> LinearProgressIndicator(Modifier.fillMaxWidth())
      }
    },
    confirmButton = {
      when (selected.phase) {
        PageTranslation.Phase.Offer -> TextButton(onClick = { translation.translateSelected(selected.tab, selected.text, selected.bytes) }) { Text("Download") }
        PageTranslation.Phase.Translated -> TextButton(onClick = {
          copy(context, "Text", selected.message)
          translation.closeSelected()
        }) { Text("Copy") }
        else -> Unit
      }
    },
    dismissButton = { TextButton(onClick = translation::closeSelected) { Text("Close") } },
  )
}
