package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.browser.AddressNative
import works.airos.summit.browser.Browser
import works.airos.summit.core.SummitCore

/** Settings › Search engine: the person's own engines (#721). They are choices of the lists above, too. */
@Composable
internal fun OwnEngineSettings(browser: Browser) {
  val engines = remember(browser.engines.version) { browser.engines.list() }
  Text("A page’s own search can be added from the page: type “add search engine” in the address field there.",
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  for (engine in engines) Column(Modifier.fillMaxWidth().clickable(role = Role.Button, onClickLabel = "Edit") { browser.engines.editing = engine }
    .heightIn(min = 48.dp).padding(horizontal = 16.dp, vertical = 8.dp)) {
    Text(engine.optString("name"))
    val keyword = engine.optString("keyword")
    Text(if (keyword.isEmpty()) engine.optString("address") else "Keyword $keyword", maxLines = 1,
      style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
  }
  TextButton(onClick = { browser.engines.editing = JSONObject() }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Add search engine") }
}

/** Adds or changes an engine, from Settings or for the page's own. */
@Composable
internal fun EngineDialog(browser: Browser) {
  val engine = browser.engines.editing ?: return
  val dismiss = { browser.engines.editing = null }
  var name by remember(engine) { mutableStateOf(engine.optString("name")) }
  var keyword by remember(engine) { mutableStateOf(engine.optString("keyword")) }
  var address by remember(engine) { mutableStateOf(engine.optString("address")) }
  var problem by remember(engine) { mutableStateOf("") }
  val id = engine.optString("id")
  AlertDialog(
    onDismissRequest = dismiss,
    title = { Text(if (id.isEmpty()) "Add search engine" else "Edit search engine") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        OutlinedTextField(name, { name = it }, label = { Text("Name") }, singleLine = true, modifier = Modifier.fillMaxWidth())
        OutlinedTextField(address, { address = it }, label = { Text("Address, with %s for the text") }, singleLine = true,
          modifier = Modifier.fillMaxWidth().padding(top = 8.dp), keyboardOptions = KeyboardOptions(autoCorrectEnabled = false, keyboardType = KeyboardType.Uri))
        OutlinedTextField(keyword, { keyword = it }, label = { Text("Keyword (optional)") }, singleLine = true,
          modifier = Modifier.fillMaxWidth().padding(top = 8.dp), keyboardOptions = KeyboardOptions(autoCorrectEnabled = false, keyboardType = KeyboardType.Uri))
        Text("Typed before the text, it searches with this engine.", style = MaterialTheme.typography.bodySmall,
          color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 4.dp))
        if (problem.isNotEmpty()) Text(problem, color = MaterialTheme.colorScheme.error,
          modifier = Modifier.padding(top = 8.dp).semantics { liveRegion = LiveRegionMode.Assertive })
        if (id.isNotEmpty()) TextButton(onClick = {
          browser.engines.remove(id)
          dismiss()
        }) { Text("Remove search engine", color = MaterialTheme.colorScheme.error) }
      }
    },
    confirmButton = {
      TextButton(onClick = {
        problem = browser.engines.save(JSONObject(engine.toString()).put("name", name).put("keyword", keyword).put("address", address))
        if (problem.isEmpty()) dismiss()
      }) { Text("Save") }
    },
    dismissButton = { TextButton(onClick = dismiss) { Text("Cancel") } },
  )
}

/** Sites the address field never offers (#1365), to take off the list again. */
@Composable
internal fun NeverSuggestedSettings() {
  var version by remember { mutableIntStateOf(0) }
  val sites = remember(version) { JSONArray(AddressNative.neverSuggested()).let { list -> List(list.length()) { list.getString(it) } } }
  var open by remember { mutableStateOf(false) }
  SettingsLink("Sites never suggested", if (sites.isEmpty()) "None" else "${sites.size}") { open = true }
  if (open) AlertDialog(
    onDismissRequest = { open = false },
    title = { Text("Sites never suggested") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        Text("The address field leaves them out. Their pages stay in your history and bookmarks. To add a site, press and hold it in the suggestions.",
          style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        for (site in sites) Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
          Text(site, Modifier.weight(1f))
          IconButton(onClick = {
            AddressNative.neverSuggest(site, false)
            SummitCore.save()
            version++
          }) { Icon(SummitIcons.Close, "Suggest $site again") }
        }
      }
    },
    confirmButton = { TextButton(onClick = { open = false }) { Text("Done") } },
  )
}
