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
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Container
import works.airos.summit.core.SummitCore

private class ClosedTab(val id: String, val title: String, val url: String, val container: Container?)
private class ClosedEntry(val id: String, val time: Long, val tabs: List<ClosedTab>)

private fun closedEntries(): List<ClosedEntry> {
  fun <T> JSONArray.each(make: (JSONObject) -> T) = (0 until length()).map { make(getJSONObject(it)) }
  return JSONArray(SummitCore.closedSessions()).each { entry ->
    ClosedEntry(entry.getString("id"), entry.getLong("time"), entry.getJSONArray("tabs").each { tab ->
      val url = tab.getString("url")
      ClosedTab(tab.getString("id"), tab.getString("name").ifEmpty { tab.getString("title") }.ifBlank { url }, url,
        Container.find(tab.getInt("container")))
    })
  }
}

/** Recently Closed (#818): tabs that were closed in one go come back together, or one alone. */
@Composable
internal fun ClosedTabsScreen(browser: Browser, onOpen: () -> Unit, onDone: () -> Unit) {
  val entries = remember { closedEntries() }
  fun reopen(id: String) {
    if (browser.reopenClosed(id)) onOpen()
  }
  BackHandler(onBack = onDone)
  Column(Modifier.fillMaxSize()) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      IconButton(onClick = onDone) { Icon(SummitIcons.Back, "Back") }
      Text("Recently closed", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f).padding(vertical = 12.dp))
    }
    LazyColumn(Modifier.weight(1f)) {
      if (entries.isEmpty()) item {
        Text("Tabs you close appear here. Private and Tor tabs do not.", color = MaterialTheme.colorScheme.onSurfaceVariant,
          modifier = Modifier.padding(24.dp))
      }
      for (entry in entries) {
        val several = entry.tabs.size > 1
        if (several) item(key = entry.id) {
          Row(Modifier.fillMaxWidth().padding(start = 16.dp, top = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Text("${entry.tabs.size} tabs · ${ago(entry.time)}", style = MaterialTheme.typography.titleSmall,
              color = MaterialTheme.colorScheme.primary, modifier = Modifier.weight(1f).semantics { heading() })
            TextButton(onClick = { reopen(entry.id) }) { Text("Reopen all") }
          }
        }
        items(entry.tabs, key = { "tab:${it.id}" }) { tab ->
          Column(Modifier.fillMaxWidth().clickable(onClickLabel = "Reopen") { reopen(tab.id) }.heightIn(min = 48.dp)
            .padding(horizontal = 16.dp, vertical = 8.dp)) {
            Text(tab.title, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyLarge)
            Text(listOfNotNull(tab.container?.title, SummitCore.shortAddress(tab.url), if (several) null else ago(entry.time)).joinToString(" · "),
              maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall,
              color = MaterialTheme.colorScheme.onSurfaceVariant)
          }
        }
        if (several) item(key = "end:${entry.id}") { HorizontalDivider(Modifier.padding(horizontal = 16.dp, vertical = 4.dp)) }
      }
    }
  }
}

private fun ago(seconds: Long): String {
  val time = seconds * 1000
  return if (System.currentTimeMillis() - time < DateUtils.MINUTE_IN_MILLIS) "just now" else DateUtils.getRelativeTimeSpanString(time).toString()
}
