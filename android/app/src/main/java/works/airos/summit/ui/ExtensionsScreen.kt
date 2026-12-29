package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.selection.selectable
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import org.wpewebkit.wpeview.WebView
import works.airos.summit.extensions.Extensions
import works.airos.summit.extensions.ExtensionsNative

/**
 * Installed extensions: Firefox (.xpi), Chrome (.crx) and unpacked (.zip)
 * packages, and Safari web extensions in their apps (an iOS .ipa, a zipped
 * macOS .app), run by the same engine code as on air/OS. They come from a
 * file or the stores' "Add to Summit".
 */
@Composable
fun ExtensionsScreen(extensions: Extensions, onAddFromFile: () -> Unit, onDone: () -> Unit) {
  val options = extensions.options
  if (options != null) {
    Column(Modifier.fillMaxSize().panelBack { extensions.closeOptions() }) {
      PanelTitle(options.title, { extensions.closeOptions() })
      key(options) {
        AndroidView(
          factory = { context ->
            options.viewAttached = true
            WebView.createEmpty(context).apply { setPage(options.page) }
          },
          onRelease = { view ->
            view.setPage(null)
            view.destroy()
            extensions.optionsViewReleased(options)
          },
          modifier = Modifier.fillMaxSize(),
        )
      }
    }
    return
  }
  Column(Modifier.fillMaxSize()) {
    PanelTitle("Extensions", onDone) {
      TextButton(onClick = onAddFromFile) { Text("Add from File…") }
    }
    extensions.status?.let {
      Text(it, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
    }
    // Updates from the Chrome Web Store and Firefox Add-ons (#481): daily by themselves, or now.
    Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      Text(extensions.updateStatus ?: "", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.weight(1f).padding(horizontal = 12.dp))
      if (extensions.installed.isNotEmpty()) TextButton(onClick = { extensions.checkForUpdates() }) { Text("Check for Updates") }
    }
    LazyColumn(Modifier.weight(1f)) {
      if (extensions.installed.isEmpty()) {
        item {
          Text("No extensions yet. Add a Firefox (.xpi), Chrome (.crx) or Safari (.ipa, or a zipped app) package.",
            color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(24.dp))
        }
      }
      items(extensions.installed, key = { it.identifier }) { extension ->
        // Tapping an extension shows its site access (#446).
        var open by rememberSaveable(extension.identifier) { mutableStateOf(false) }
        Row(Modifier.fillMaxWidth().clickable { open = !open }.padding(start = 16.dp, top = 8.dp, bottom = 8.dp),
          verticalAlignment = Alignment.CenterVertically) {
          Column(Modifier.weight(1f)) {
            Text(extension.name, style = MaterialTheme.typography.bodyLarge)
            Text(extension.error ?: when {
                !extension.enabled -> "Turned off"
                extension.loaded -> "Version ${extension.version}"
                else -> "Loading…"
              },
              style = MaterialTheme.typography.bodySmall,
              color = if (extension.error != null) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
            extension.blockingFaultReason.takeIf { it.isNotEmpty() }?.let {
              Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
            extensions.updateNotes[extension.identifier]?.let {
              Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
          }
          if (extension.identifier in extensions.waitingUpdates)
            TextButton(onClick = { extensions.approveUpdate(extension.identifier) }) { Text("Update") }
          TextButton(onClick = { extensions.setExtensionEnabled(extension, !extension.enabled) }) {
            Text(if (extension.enabled) "Turn Off" else "Turn On")
          }
          TextButton(onClick = { extensions.remove(extension) }) { Text("Remove") }
        }
        if (open) SiteAccessSection(extensions, extension)
      }
    }
  }

}

private val siteModes = listOf("click" to "When you click it", "sites" to "On specific sites", "all" to "On all sites it asks for")

/**
 * An extension's site access (#446), as air/OS's Extensions window: when it may read and change the sites it asks for,
 * the sites it has (always or for a day, each removable), a site to add, and its user scripts.
 */
@Composable
private fun SiteAccessSection(extensions: Extensions, extension: Extensions.Installed) {
  LaunchedEffect(extension.identifier, extension.loaded) { if (extension.loaded) extensions.changeSiteAccess(extension.identifier) }
  val state = extensions.siteAccess[extension.identifier]
  val small = MaterialTheme.typography.bodySmall
  val muted = MaterialTheme.colorScheme.onSurfaceVariant
  Column(Modifier.fillMaxWidth().padding(start = 24.dp, end = 16.dp, bottom = 12.dp)) {
    if (extension.entry.optString("source").isNotEmpty()) {
      Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Text("Update automatically", modifier = Modifier.weight(1f).padding(end = 12.dp))
        Switch(checked = extension.autoUpdate, onCheckedChange = { extensions.setAutoUpdate(extension, it) })
      }
    }
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
      Text("Allow in private tabs", modifier = Modifier.weight(1f).padding(end = 12.dp))
      Switch(checked = extension.allowPrivateBrowsing, enabled = !extension.entry.optBoolean("restrictPrivateBrowsing"),
        onCheckedChange = { extensions.setPrivateAccess(extension, it) })
    }
    if (state == null) {
      Text(if (extension.loaded) "Reading its sites…" else "Its sites show while it runs.", style = small, color = muted)
      return@Column
    }
    var problem by remember(extension.identifier) { mutableStateOf<String?>(null) }
    val mode = state.mode
    val asks = state.requested.isNotEmpty()
    Text("Can read and change sites", style = MaterialTheme.typography.titleSmall)
    if (asks) {
      for ((value, label) in siteModes) {
        Row(Modifier.fillMaxWidth().selectable(selected = mode == value, onClick = {
            problem = null
            extensions.setSiteAccessMode(extension.identifier, value)
          }), verticalAlignment = Alignment.CenterVertically) {
          RadioButton(selected = mode == value, onClick = null)
          Text(label, modifier = Modifier.padding(start = 8.dp))
        }
      }
    }
    Text(problem ?: state.note ?: when {
        !asks && state.granted.isEmpty() -> "It asks for no sites."
        !asks -> "Only on the sites you allowed when it asked."
        mode == "click" -> "It gets a site when you tap its button there, until you leave the site."
        mode == "sites" -> "Only on the sites listed. On others, tap its button to let it in."
        else -> "On every site it asks for."
      }, style = small, color = if (problem != null) MaterialTheme.colorScheme.error else muted)
    if (asks || state.granted.isNotEmpty()) {
      val now = System.currentTimeMillis()
      for ((origin, expires) in state.granted) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
          Column(Modifier.weight(1f)) {
            Text(origin, style = MaterialTheme.typography.bodyMedium)
            if (expires > 0) {
              val hours = ((expires - now) / 3_600_000).coerceAtLeast(0.0)
              Text(if (hours < 1) "Less than an hour left" else "${kotlin.math.ceil(hours).toInt()} hours left", style = small, color = muted)
            }
          }
          TextButton(onClick = { extensions.revokeSite(extension.identifier, origin) }) { Text("Remove") }
        }
      }
    }
    if (asks) {
      var site by remember(extension.identifier) { mutableStateOf("") }
      var oneDay by remember(extension.identifier) { mutableStateOf(false) }
      val refusal = remember(extension.identifier) { Refusal() }
      EntryField(site, { site = it }, refusal, label = "Allow on a site (example.com)",
        modifier = Modifier.fillMaxWidth().padding(top = 4.dp))
      Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Checkbox(checked = oneDay, onCheckedChange = { oneDay = it })
        Text("For one day", modifier = Modifier.weight(1f))
        TextButton(onClick = {
          if (refusal.check(extensions.allowSite(extension.identifier, site, oneDay).orEmpty())) site = ""
        }) { Text("Allow") }
      }
    }
    for (permission in extensions.allowedLater(extension)) {
      Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
          Text(ExtensionsNative.permissionText(permission), style = MaterialTheme.typography.bodyMedium)
          Text("Allowed when it asked", style = small, color = muted)
        }
        TextButton(onClick = { extensions.revokePermission(extension.identifier, permission) }) { Text("Remove") }
      }
    }
    // userScripts: off until the person turns it on, as in Chrome and Firefox.
    if (state.userScriptsRequested) {
      Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
          Text("Allow user scripts")
          Text("Scripts you add to it, on the sites it may change.", style = small, color = muted)
        }
        Switch(checked = "userScripts" in state.permissions, onCheckedChange = { extensions.setUserScriptsAllowed(extension.identifier, it) })
      }
    }
  }
}

/** Asks the person to approve an extension being added, wherever they are. */
@Composable
fun ExtensionApprovalDialog(extensions: Extensions) {
  extensions.pending?.let { pending ->
    AlertDialog(
      onDismissRequest = { extensions.approve(false) },
      title = { Text("Add ${pending.name}?") },
      text = {
        Column(Modifier.heightIn(max = 360.dp).verticalScroll(rememberScrollState())) {
          Text("Version ${pending.version}", style = MaterialTheme.typography.bodySmall)
          // Firefox's browser_specific_settings.gecko_android: whether it was made for Firefox for Android.
          if (pending.androidNote.isNotEmpty()) Text(pending.androidNote, style = MaterialTheme.typography.bodySmall)
          if (pending.startupURL.isNotEmpty()) Text("Open ${pending.startupURL} when Summit starts", style = MaterialTheme.typography.bodySmall)
          if (pending.permissions.isNotEmpty() || pending.origins.isNotEmpty()) {
            Text("It can:", modifier = Modifier.padding(top = 8.dp))
            for (p in pending.permissions) Text("• ${ExtensionsNative.permissionText(p)}", style = MaterialTheme.typography.bodySmall)
            for (o in pending.origins.take(20)) Text("• Use $o", style = MaterialTheme.typography.bodySmall)
            if (pending.origins.size > 20) Text("• …and ${pending.origins.size - 20} more sites", style = MaterialTheme.typography.bodySmall)
          }
        }
      },
      confirmButton = { TextButton(onClick = { extensions.approve(true) }) { Text("Add") } },
      dismissButton = { TextButton(onClick = { extensions.approve(false) }) { Text("Cancel") } },
    )
  }
}

/** An extension asks to remove an extension (management.uninstall): the person decides. */
@Composable
fun ExtensionRemovalDialog(extensions: Extensions) {
  extensions.removalPrompt?.let { prompt ->
    AlertDialog(
      onDismissRequest = { prompt.answer(false) },
      title = { Text(prompt.question) },
      confirmButton = { TextButton(onClick = { prompt.answer(true) }) { Text("Remove") } },
      dismissButton = { TextButton(onClick = { prompt.answer(false) }) { Text("Cancel") } },
    )
  }
}

/**
 * An extension's action popup, in a sheet over the page as Firefox for Android
 * shows them: its own view on the popup's page, which is no tab, so the
 * extension's "active tab" stays the page it was opened for.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun ExtensionPopupSheet(extensions: Extensions) {
  val popup = extensions.popup ?: return
  val activityContext = LocalContext.current
  ModalBottomSheet(
    onDismissRequest = { extensions.closePopup() },
    sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
  ) {
    if (popup.title.isNotEmpty()) {
      Text(popup.title, style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
    }
    // A new popup gets a new view.
    key(popup) {
      var preparing by remember { mutableStateOf(false) }
      LaunchedEffect(popup) {
        while (extensions.popup === popup) {
          preparing = extensions.popupPreparingRules(popup.extension)
          kotlinx.coroutines.delay(500)
        }
      }
      if (preparing) {
        Text("Preparing blocking rules…", modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
      }
      AndroidView(
        factory = {
          popup.viewAttached = true
          WebView.createEmpty(activityContext).apply { setPage(popup.page) }
        },
        onRelease = { view ->
          view.setPage(null)
          view.destroy()
          extensions.popupViewReleased(popup)
        },
        modifier = Modifier.fillMaxWidth().fillMaxHeight(0.75f),
      )
    }
  }
}
