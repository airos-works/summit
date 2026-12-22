package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import org.json.JSONArray
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Container
import works.airos.summit.browser.RoutingNative

/** Where a rule can send a link on a phone: ("tab" or "private", container). */
private val places = listOf(Triple("tab", "", "New tab"), Triple("private", "", "Private tab")) +
  Container.entries.map { Triple("tab", it.title, "${it.title} container") }

private fun placeOf(rule: JSONObject): String {
  val to = rule.optString("to")
  val container = rule.optString("container")
  return places.firstOrNull { it.first == to && it.second.equals(container, ignoreCase = true) }?.third
    // Made on a computer: kept as it is.
    ?: listOf(if (to == "window") "New window" else if (to == "small") "Small window" else "", container,
      rule.optString("space"), rule.optString("profile")).filter { it.isNotEmpty() }.joinToString(", ").ifEmpty { "As usual" }
}

private fun JSONArray?.objects(): List<JSONObject> = if (this == null) emptyList() else (0 until length()).map { getJSONObject(it) }

/** Settings › Links (#715): rules for where links open, hosts to rewrite, and a field to try them on. */
@Composable
internal fun LinkRulesSettings(browser: Browser) {
  val links = browser.linkRules
  val saved = remember(links.version) { links.rules() }
  val rules = remember(saved) { saved.optJSONArray("rules").objects() }
  val rewrites = remember(saved) { saved.optJSONArray("rewrites").objects() }
  var rule by remember { mutableStateOf<Int?>(null) }
  var rewrite by remember { mutableStateOf<Int?>(null) }
  var fallback by remember { mutableStateOf(false) }
  fun save(key: String, items: List<JSONObject>) = links.save(JSONObject(saved.toString()).put(key, JSONArray(items)))
  // -1 adds, null removes.
  fun <T> changed(items: List<T>, index: Int, item: T?) = when {
    item == null -> items.filterIndexed { i, _ -> i != index }
    index < 0 -> items + item
    else -> items.mapIndexed { i, old -> if (i == index) item else old }
  }

  Title("Rules")
  Hint("The first rule that matches decides where a link opens. Links followed in private tabs stay in private tabs.")
  rules.forEachIndexed { index, item ->
    val name = item.optString("text").ifEmpty { "Every link" }
    val app = item.optString("source")
    Item(name, placeOf(item) + (if (app.isNotEmpty()) " · from $app" else "") + if (item.optBoolean("pages")) " · also links in pages" else "",
      item.optBoolean("enabled", true), { on -> save("rules", changed(rules, index, JSONObject(item.toString()).put("enabled", on))) }) { rule = index }
  }
  TextButton(onClick = { rule = -1 }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Add rule") }
  SettingsLink("Other links from apps", placeOf(saved.optJSONObject("fallback") ?: JSONObject())) { fallback = true }

  HorizontalDivider(Modifier.padding(vertical = 8.dp))
  Title("Rewrites")
  Hint("Opens a site under another name, such as old.example.com for www.example.com. The rest of the address stays.")
  rewrites.forEachIndexed { index, item ->
    Item(item.optString("from"), "Opens ${item.optString("to")}", item.optBoolean("enabled", true),
      { on -> save("rewrites", changed(rewrites, index, JSONObject(item.toString()).put("enabled", on))) }) { rewrite = index }
  }
  TextButton(onClick = { rewrite = -1 }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Add rewrite") }

  HorizontalDivider(Modifier.padding(vertical = 8.dp))
  Title("Test a link")
  var link by rememberSaveable { mutableStateOf("") }
  Field(link, "Address of a link from another app", { link = it }, uri = true, modifier = Modifier.padding(horizontal = 16.dp))
  if (link.isNotBlank()) {
    val url = link.trim().let { if ("://" in it) it else "https://$it" }
    val result = remember(url, links.version) { JSONArray(RoutingNative.explain(url, "")).getString(0) }
    Text(result, Modifier.padding(horizontal = 16.dp, vertical = 8.dp).semantics { liveRegion = LiveRegionMode.Polite })
  }

  rule?.let { index ->
    RuleEditor(browser, rules.getOrNull(index), dismiss = { rule = null }) { item ->
      rule = null
      save("rules", changed(rules, index, item))
    }
  }
  rewrite?.let { index ->
    RewriteEditor(rewrites.getOrNull(index), dismiss = { rewrite = null }) { item ->
      rewrite = null
      save("rewrites", changed(rewrites, index, item))
    }
  }
  if (fallback) AlertDialog(
    onDismissRequest = { fallback = false },
    title = { Text("Other links from apps") },
    text = {
      val now = placeOf(saved.optJSONObject("fallback") ?: JSONObject())
      Column(Modifier.selectableGroup().verticalScroll(rememberScrollState())) {
        for ((to, container, label) in listOf(Triple("default", "", "As usual")) + places) Choice(label, label == now) {
          fallback = false
          links.save(JSONObject(saved.toString()).put("fallback", JSONObject().put("match", "any").put("to", to).put("container", container)))
        }
      }
    },
    confirmButton = { TextButton(onClick = { fallback = false }) { Text("Cancel") } },
  )
}

@Composable
private fun RuleEditor(browser: Browser, rule: JSONObject?, dismiss: () -> Unit, save: (JSONObject?) -> Unit) {
  var match by rememberSaveable { mutableStateOf(rule?.optString("match") ?: "site") }
  var text by rememberSaveable { mutableStateOf(rule?.optString("text").orEmpty()) }
  var app by rememberSaveable { mutableStateOf(rule?.optString("source").orEmpty()) }
  var pages by rememberSaveable { mutableStateOf(rule?.optBoolean("pages") ?: false) }
  val first = remember { rule?.let(::placeOf) ?: places[0].third }
  var place by rememberSaveable { mutableStateOf(first) }
  var problem by remember { mutableStateOf("") }
  AlertDialog(
    onDismissRequest = dismiss,
    title = { Text(if (rule == null) "Add rule" else "Edit rule") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        Title("Links to", inset = false)
        Column(Modifier.selectableGroup()) {
          for ((id, label) in listOf("site" to "A site and its subdomains", "pattern" to "Addresses like a pattern",
            "contains" to "Addresses that contain a text", "any" to "Any address")) Choice(label, match == id) {
            match = id
            problem = ""
          }
        }
        if (match != "any") Field(text, when (match) {
          "pattern" -> "*.example.com/docs/*"
          "contains" -> "Text"
          else -> "example.com"
        }, { text = it }, uri = true)
        Title("From", inset = false)
        Field(app, "Any app, or its package name", { app = it }, uri = true)
        for (name in browser.linkRules.recentApps.filter { it != app }) TextButton(onClick = { app = name }) { Text(name) }
        if (app.isBlank()) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp)
          .toggleable(value = pages, role = Role.Switch) { pages = it }, verticalAlignment = Alignment.CenterVertically) {
          Text("Also links in pages, to another site", Modifier.weight(1f).padding(end = 8.dp))
          Switch(pages, onCheckedChange = null)
        }
        Title("Open in", inset = false)
        Column(Modifier.selectableGroup()) {
          for (label in (places.map { it.third } + first).distinct()) Choice(label, place == label) { place = label }
        }
        if (rule != null) TextButton(onClick = { save(null) }) { Text("Delete rule", color = MaterialTheme.colorScheme.error) }
        Problem(problem)
      }
    },
    confirmButton = {
      TextButton(onClick = {
        val item = JSONObject((rule ?: JSONObject()).toString()).put("match", match).put("text", if (match == "any") "" else text.trim())
          .put("source", app.trim()).put("pages", pages && app.isBlank())
        if (place != first || rule == null) places.first { it.third == place }.let { (to, container, _) ->
          for (key in listOf("space", "profile")) item.remove(key)
          item.put("to", to).put("container", container)
        }
        problem = JSONArray(RoutingNative.problem(item.toString())).getString(0)
        if (problem.isEmpty()) save(item)
      }) { Text("Save") }
    },
    dismissButton = { TextButton(onClick = dismiss) { Text("Cancel") } },
  )
}

@Composable
private fun RewriteEditor(rewrite: JSONObject?, dismiss: () -> Unit, save: (JSONObject?) -> Unit) {
  var from by rememberSaveable { mutableStateOf(rewrite?.optString("from").orEmpty()) }
  var to by rememberSaveable { mutableStateOf(rewrite?.optString("to").orEmpty()) }
  var problem by remember { mutableStateOf("") }
  AlertDialog(
    onDismissRequest = dismiss,
    title = { Text(if (rewrite == null) "Add rewrite" else "Edit rewrite") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        Field(from, "Links to, such as www.example.com", { from = it }, uri = true)
        Field(to, "Open, such as old.example.com", { to = it }, uri = true, modifier = Modifier.padding(top = 8.dp))
        if (rewrite != null) TextButton(onClick = { save(null) }) { Text("Delete rewrite", color = MaterialTheme.colorScheme.error) }
        Problem(problem)
      }
    },
    confirmButton = {
      TextButton(onClick = {
        val item = JSONObject((rewrite ?: JSONObject()).toString()).put("from", from.trim()).put("to", to.trim())
        problem = JSONArray(RoutingNative.problem(item.toString())).getString(0)
        if (problem.isEmpty()) save(item)
      }) { Text("Save") }
    },
    dismissButton = { TextButton(onClick = dismiss) { Text("Cancel") } },
  )
}

@Composable
private fun Title(text: String, inset: Boolean = true) = Text(text, style = MaterialTheme.typography.titleSmall,
  color = MaterialTheme.colorScheme.primary,
  modifier = Modifier.padding(start = if (inset) 16.dp else 0.dp, top = 12.dp, bottom = 4.dp).semantics { heading() })

@Composable
private fun Hint(text: String) = Text(text, style = MaterialTheme.typography.bodySmall,
  color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))

@Composable
private fun Problem(text: String) {
  if (text.isNotEmpty()) Text(text, color = MaterialTheme.colorScheme.error,
    modifier = Modifier.padding(top = 8.dp).semantics { liveRegion = LiveRegionMode.Assertive })
}

@Composable
private fun Field(value: String, label: String, change: (String) -> Unit, uri: Boolean, modifier: Modifier = Modifier) =
  OutlinedTextField(value, onValueChange = change, label = { Text(label) }, singleLine = true, modifier = modifier.fillMaxWidth(),
    keyboardOptions = KeyboardOptions(autoCorrectEnabled = false, keyboardType = if (uri) KeyboardType.Uri else KeyboardType.Text))

@Composable
private fun Choice(label: String, selected: Boolean, onClick: () -> Unit) {
  Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).selectable(selected = selected, role = Role.RadioButton, onClick = onClick),
    verticalAlignment = Alignment.CenterVertically) {
    RadioButton(selected = selected, onClick = null, modifier = Modifier.padding(end = 12.dp))
    Text(label)
  }
}

@Composable
private fun Item(title: String, detail: String, enabled: Boolean, enable: (Boolean) -> Unit, edit: () -> Unit) {
  Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f).clickable(role = Role.Button, onClickLabel = "Edit", onClick = edit).heightIn(min = 48.dp)
      .padding(start = 16.dp, end = 8.dp, top = 8.dp, bottom = 8.dp)) {
      Text(title)
      Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Switch(enabled, onCheckedChange = enable, modifier = Modifier.padding(end = 16.dp).semantics { contentDescription = "Use $title" })
  }
}
