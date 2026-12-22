package works.airos.summit.ui

import android.text.format.DateUtils
import androidx.activity.compose.BackHandler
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
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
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
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import works.airos.summit.browser.Browser
import works.airos.summit.browser.DeviceTabs
import works.airos.summit.core.SummitCore

private fun detail(device: DeviceTabs.Device): String {
  val system = when (device.platform) {
    "airos" -> "air/OS"
    "haiku" -> "Haiku"
    "linux" -> "Linux"
    "windows" -> "Windows"
    "android" -> "Android"
    else -> ""
  }
  if (device.updated <= 0) return system
  val time = device.updated * 1000
  val ago = if (System.currentTimeMillis() - time < 2 * DateUtils.MINUTE_IN_MILLIS) "just now" else DateUtils.getRelativeTimeSpanString(time).toString()
  return listOf(system, ago).filter { it.isNotEmpty() }.joinToString(" · ")
}

/** Tabs from Other Devices (#725): what is open in Summit elsewhere, by device, the latest first. */
@Composable
internal fun DeviceTabsScreen(browser: Browser, onSync: () -> Unit, onOpen: () -> Unit, onDone: () -> Unit) {
  var devices by remember { mutableStateOf(browser.deviceTabs.devices()) }
  var forget by remember { mutableStateOf<DeviceTabs.Device?>(null) }
  LaunchedEffect(Unit) {
    while (true) {
      delay(1000)
      devices = browser.deviceTabs.devices()
    }
  }
  BackHandler(onBack = onDone)
  Column(Modifier.fillMaxSize()) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      IconButton(onClick = onDone) { Icon(SummitIcons.Back, "Back") }
      Text("Tabs from other devices", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f).padding(vertical = 12.dp))
    }
    LazyColumn(Modifier.weight(1f)) {
      val list = devices
      if (list.isNullOrEmpty()) item {
        Column(Modifier.padding(horizontal = 12.dp)) {
          Text(if (list == null) "To see the tabs of your other devices here, turn on Open tabs in Sync, on each of them."
          else "The tabs of your other devices appear here once they have synced.",
            color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(12.dp))
          if (list == null) TextButton(onClick = onSync) { Text("Open Sync settings") }
        }
      }
      for (device in list.orEmpty()) {
        item(key = device.id) {
          Row(Modifier.fillMaxWidth().padding(start = 16.dp, top = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f).semantics(mergeDescendants = true) { heading() }) {
              Text(device.name, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.primary)
              Text(detail(device), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            IconButton(onClick = { forget = device }) { Icon(SummitIcons.Close, "Remove ${device.name} from the list") }
          }
        }
        if (device.tabs.isEmpty()) item { Text("No open tabs", Modifier.padding(16.dp), color = MaterialTheme.colorScheme.onSurfaceVariant) }
        items(device.tabs) { page ->
          Column(Modifier.fillMaxWidth().clickable(onClickLabel = "Open in new tab") {
            browser.newTab(page.url)
            onOpen()
          }.padding(horizontal = 16.dp, vertical = 8.dp)) {
            Text(page.title.ifBlank { page.url }, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyLarge)
            Text(SummitCore.shortAddress(page.url), maxLines = 1, overflow = TextOverflow.Ellipsis,
              style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
          }
        }
      }
    }
  }
  forget?.let { device ->
    AlertDialog(onDismissRequest = { forget = null }, title = { Text("Remove ${device.name}?") },
      text = { Text("It leaves this list on all your devices, until it syncs again.") },
      confirmButton = {
        TextButton(onClick = {
          forget = null
          browser.deviceTabs.forget(device)
          devices = browser.deviceTabs.devices()
        }) { Text("Remove") }
      }, dismissButton = { TextButton(onClick = { forget = null }) { Text("Cancel") } })
  }
}

/** Send to Device: which one. */
@Composable
internal fun SendToDevice(browser: Browser, url: String, title: String, dismiss: () -> Unit) {
  val devices = remember { browser.deviceTabs.devices().orEmpty() }
  AlertDialog(onDismissRequest = dismiss, title = { Text("Send to device") }, text = {
    Column(Modifier.verticalScroll(rememberScrollState())) {
      if (devices.isEmpty()) Text("No other device has synced its open tabs yet.")
      for (device in devices) Column(Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable {
        dismiss()
        browser.deviceTabs.send(device, url, title)
      }.padding(vertical = 8.dp)) {
        Text(device.name, style = MaterialTheme.typography.bodyLarge)
        Text(detail(device), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
      }
    }
  }, confirmButton = { TextButton(onClick = dismiss) { Text("Cancel") } })
}
