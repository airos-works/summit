package works.airos.summit.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.core.SummitCore

/** How Reader shows articles (#1366): colors, font, text size and width. The article behind the sheet changes at once. */
@Composable
internal fun ReaderLookSheet(browser: Browser) {
  if (!browser.reader.choosing) return
  var look by remember { mutableStateOf(JSONObject(SummitCore.readerLook())) }
  fun set(part: String, value: Any) {
    browser.reader.setLook(part, value)
    look = JSONObject(SummitCore.readerLook())
  }
  BottomSheet(onDismiss = { browser.reader.choosing = false }) {
    Column(Modifier.verticalScroll(rememberScrollState()).navigationBarsPadding().padding(start = 20.dp, end = 20.dp, bottom = 16.dp)) {
      Text("Reader appearance", style = MaterialTheme.typography.titleLarge, modifier = Modifier.semantics { heading() })
      Chips("Colors", look, "themes", "theme", ::set)
      Chips("Font", look, "fonts", "font", ::set)
      Title("Text size")
      Row(verticalAlignment = Alignment.CenterVertically) {
        val size = look.getInt("size")
        IconButton(onClick = { set("size", look.getInt("smaller")) }, enabled = look.getInt("smaller") != size) { Icon(SummitIcons.Remove, "Smaller text") }
        Text("$size%", Modifier.semantics { liveRegion = LiveRegionMode.Polite })
        IconButton(onClick = { set("size", look.getInt("larger")) }, enabled = look.getInt("larger") != size) { Icon(SummitIcons.Add, "Larger text") }
      }
      Chips("Width", look, "widths", "width", ::set)
      // Narrow is 560 px wide.
      if (LocalConfiguration.current.screenWidthDp < 600) Text("The width shows on wide screens.", style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
  }
}

@Composable
private fun Title(text: String) = Text(text, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
  modifier = Modifier.padding(top = 16.dp, bottom = 4.dp).semantics { heading() })

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun Chips(title: String, look: JSONObject, list: String, part: String, set: (String, Any) -> Unit) {
  Title(title)
  val choices = look.getJSONArray(list)
  FlowRow(Modifier.fillMaxWidth().selectableGroup(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
    for (i in 0 until choices.length()) {
      val choice = choices.getJSONObject(i)
      val id = choice.getString("id")
      FilterChip(selected = look.getString(part) == id, onClick = { set(part, id) }, label = { Text(choice.getString("label")) },
        modifier = Modifier.semantics { role = Role.RadioButton })
    }
  }
}
