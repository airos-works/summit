package works.airos.summit.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser

/** Settings › Downloads: the folder, and whether each file's place is asked for (#954). */
@Composable
internal fun DownloadPlaceSettings(browser: Browser) {
  val downloads = browser.downloads
  var folder by remember { mutableStateOf(downloads.folder) }
  val name = remember(folder) { folder?.let { downloads.folderName(it) } }
  Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f)) {
      Text("Folder for downloads", style = MaterialTheme.typography.bodyLarge)
      Text(when {
        folder == null -> "Downloads"
        name == null -> "The folder is gone or can’t be used. Files go to Downloads."
        else -> name
      }, style = MaterialTheme.typography.bodyMedium,
        color = if (folder != null && name == null) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
    }
    if (folder != null) TextButton(onClick = {
      downloads.setFolder(null)
      folder = null
    }) { Text("Use Downloads") }
    TextButton(onClick = {
      browser.folderPicker?.pick(null) { chosen ->
        if (chosen != null) downloads.setFolder(chosen)
        folder = downloads.folder
      }
    }) { Text("Choose…") }
  }
  Toggle("Ask where to save each file", "askDownloadPlace")
}
