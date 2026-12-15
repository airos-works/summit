package works.airos.summit.ui

import android.net.Uri
import android.widget.Toast
import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import kotlinx.coroutines.suspendCancellableCoroutine
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.browser.ContentBlockerNative
import works.airos.summit.browser.Tab
import kotlin.coroutines.resume

// attachEmbeds retains this isolated world. Only the native button can save a rule.
private const val WORLD = "summit-embeds"

@Composable
internal fun ElementPickerBar(browser: Browser, tab: Tab, wide: Boolean) {
  val page = tab.page ?: return
  val context = LocalContext.current
  val url = tab.url
  val host = remember(url) { Uri.parse(url).host.orEmpty() }
  var selection by remember(page, url) { mutableStateOf<JSONObject?>(null) }
  var preview by remember(page, url) { mutableStateOf(false) }
  var keep by remember(page, url) { mutableStateOf("") }
  var restart by remember { mutableIntStateOf(0) }

  fun stop() { if (browser.pickingElement === tab) browser.pickingElement = null }
  fun fail() {
    Toast.makeText(context, "Can’t block an element on this page", Toast.LENGTH_SHORT).show()
    stop()
  }
  suspend fun evaluate(script: String): String = suspendCancellableCoroutine { continuation ->
    page.evaluateJavascriptInWorld(WORLD, script) { if (continuation.isActive) continuation.resume(it) }
  }

  DisposableEffect(page, url) {
    onDispose {
      val hide = if (keep.isEmpty()) "" else "summitPicker.preview(" + JSONObject.quote(keep) + ")"
      page.evaluateJavascriptInWorld(WORLD, "if (globalThis.summitPicker) { summitPicker.finish(); $hide }", null)
      stop()
    }
  }
  LaunchedEffect(page, url, restart) {
    selection = null
    preview = false
    val script = context.assets.open("content-blocker/picker.js").bufferedReader().use { it.readText() }
    if (evaluate("$script\n;summitPicker.start()") != "true") return@LaunchedEffect fail()
    while (selection == null) {
      delay(150)
      val json = evaluate("summitPicker.state()")
      val state = runCatching { JSONObject(json) }.getOrNull()
      when (state?.optString("state")) {
        "picking" -> continue
        "picked" -> selection = state
        "cancelled" -> return@LaunchedEffect stop()
        else -> return@LaunchedEffect fail()
      }
    }
  }
  fun resize(up: Boolean) {
    preview = false
    page.evaluateJavascriptInWorld(WORLD, "summitPicker.resizeSelection($up)") { json ->
      selection = runCatching { JSONObject(json) }.getOrNull() ?: return@evaluateJavascriptInWorld fail()
    }
  }

  val picked = selection
  val candidate = picked?.optJSONArray("candidates")?.optJSONObject(0)
  val selector = candidate?.optString("selector").orEmpty()
  val rule = "$host##$selector"
  val valid = remember(picked) {
    picked != null && Uri.parse(picked.optString("url")).host == host && host.isNotEmpty() &&
      selector.isNotBlank() && rule.length <= 2048 && rule.none { it.isISOControl() } &&
      browser.contentBlocker.problems(rule).isEmpty()
  }
  Column(Modifier.fillMaxWidth().padding(horizontal = 8.dp)) {
    Text(when {
      picked == null -> "Tap an element to hide it"
      !valid -> "No valid filter for this element"
      else -> "$rule  (" + candidate?.optInt("count") + " matched)"
    }, maxLines = 2, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall)
    // Keep Block and Pick again reachable even when Preview becomes Undo preview.
    FlowRow(
      Modifier.fillMaxWidth(),
      maxItemsInEachRow = if (wide) 6 else 3,
      horizontalArrangement = Arrangement.SpaceBetween,
      itemVerticalAlignment = Alignment.CenterVertically,
    ) {
      if (picked != null) {
        TextButton(enabled = picked.optBoolean("narrower"), onClick = { resize(false) }) { Text("Narrower") }
        TextButton(enabled = picked.optBoolean("wider"), onClick = { resize(true) }) { Text("Wider") }
        TextButton(enabled = valid, onClick = {
          preview = !preview
          val value = if (preview) JSONObject.quote(selector) else "null"
          page.evaluateJavascriptInWorld(WORLD, "summitPicker.preview($value)", null)
        }) { Text(if (preview) "Undo preview" else "Preview") }
      }
      TextButton(onClick = { stop() }) { Text("Cancel") }
      if (picked != null) {
        TextButton(onClick = { restart++ }) { Text("Pick again") }
        Button(enabled = valid, onClick = {
          if (tab.page === page && tab.url == url && browser.pickingElement === tab) {
            if (!ContentBlockerNative.addMyFilter(rule)) {
              Toast.makeText(context, "Couldn’t save in My Filters", Toast.LENGTH_SHORT).show()
              return@Button
            }
            keep = selector
            Toast.makeText(context, "Saved in My Filters. Updating lists…", Toast.LENGTH_SHORT).show()
          }
          stop()
        }) { Text("Block") }
      }
    }
  }
}
