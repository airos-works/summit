package works.airos.summit.ui

import android.text.format.Formatter
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Downloads
import java.io.File

@Composable
internal fun DownloadsScreen(browser: Browser, private: Boolean, onDone: () -> Unit) {
  if (private && browser.privateLocked) {
    PrivateLock(browser)
    return
  }
  val downloads = browser.downloads
  LaunchedEffect(Unit) { downloads.findFiles() }
  val (active, finished) = downloads.items.filter { it.visibleIn(private, browser.privateLocked) }.partition { it.state == "active" }
  val (earlier, recent) = finished.partition { it.earlier }
  Box(Modifier.fillMaxSize().panelEntrance(), contentAlignment = Alignment.TopCenter) {
    Column(Modifier.widthIn(max = 680.dp).fillMaxSize()) {
      PanelTitle(if (private) "Private downloads" else "Downloads", onDone)
      if (active.isEmpty() && finished.isEmpty()) {
        Column(Modifier.weight(1f).fillMaxWidth().padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally,
          verticalArrangement = Arrangement.spacedBy(12.dp, Alignment.CenterVertically)) {
          Icon(SummitIcons.Download, null, Modifier.size(44.dp), tint = MaterialTheme.colorScheme.primary)
          Text("No downloads", style = MaterialTheme.typography.titleMedium)
          Text("Files you save are available in Android’s Downloads folder.", textAlign = TextAlign.Center,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
      } else {
        LazyColumn(Modifier.weight(1f).padding(horizontal = 16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
          if (active.isNotEmpty()) {
            item { DownloadHeading("In progress · ${active.size}") }
            items(active, key = { it.id }) { DownloadRow(downloads, it, browser::retryDownload) }
          }
          if (recent.isNotEmpty()) {
            item { DownloadHeading("This session") }
            items(recent, key = { if (it.id == 0L) it.path else it.id }) { DownloadRow(downloads, it, browser::retryDownload) }
          }
          if (earlier.isNotEmpty()) {
            item { DownloadHeading("Earlier") }
            items(earlier) { DownloadRow(downloads, it, browser::retryDownload) }
          }
          if (finished.isNotEmpty()) item {
            TextButton(onClick = { downloads.clearFinished(private) }, modifier = Modifier.fillMaxWidth()) { Text("Clear list") }
          }
        }
      }
      TextButton(onClick = downloads::showAll, modifier = Modifier.fillMaxWidth().padding(8.dp)) {
        Icon(SummitIcons.Folder, null, Modifier.padding(end = 8.dp).size(20.dp))
        Text("Open Android Downloads")
      }
    }
  }
}

@Composable
private fun DownloadHeading(text: String) {
  Text(text, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
    modifier = Modifier.padding(start = 4.dp, top = 12.dp))
}

@Composable
private fun DownloadRow(downloads: Downloads, item: Downloads.Item, onRetry: (Downloads.Item) -> Unit) {
  val context = LocalContext.current
  val progress = item.progress
  val size = Formatter.formatShortFileSize(context, item.received)
  val failed = item.state == "failed" && !item.cancelled
  val status = when {
    item.cancelled -> "Cancelled"
    item.error == "FILE_FAILED" -> "Could not save file"
    failed -> item.why.ifEmpty { "Download failed" }
    item.missing -> "Moved or deleted"
    item.state == "done" -> "Saved · $size"
    item.saving -> "Saving · $size"
    progress == null -> "$size received"
    else -> "${(progress * 100).toInt()}% · $size of ${Formatter.formatShortFileSize(context, item.total)}"
  }
  Surface(shape = RoundedCornerShape(18.dp), color = MaterialTheme.colorScheme.surfaceContainer) {
    Column(Modifier.fillMaxWidth().padding(12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
      Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        when {
          failed -> PanelIcon(SummitIcons.Warning, Accent.Rose)
          item.cancelled -> PanelIcon(SummitIcons.Close, Accent.Amber)
          item.state == "done" -> PanelIcon(SummitIcons.Check, Accent.Teal)
          else -> PanelIcon(SummitIcons.Download, Accent.Blue)
        }
        Column(Modifier.weight(1f)) {
          Text(item.displayName, style = MaterialTheme.typography.titleSmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
          Text(status, style = MaterialTheme.typography.bodySmall,
            color = if (failed) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
        }
        if (item.state == "active" && !item.saving) {
          IconButton(onClick = { downloads.cancel(item.id) }) { Icon(SummitIcons.Close, "Cancel ${item.name}") }
        } else if (item.state == "done" && !item.missing) {
          TextButton(onClick = { downloads.open(File(item.path), item.name) }) { Text("Open") }
        } else if (item.mayRetry) {
          TextButton(onClick = { onRetry(item) }) { Text("Try Again") }
        }
      }
      if (item.state == "active") {
        if (progress == null || item.saving) LinearProgressIndicator(Modifier.fillMaxWidth())
        else LinearProgressIndicator(progress = { progress }, modifier = Modifier.fillMaxWidth())
      }
      if (item.tor && item.state == "done") {
        Text("An app that opens this file may connect outside Tor.", style = MaterialTheme.typography.bodySmall)
      }
    }
  }
}
