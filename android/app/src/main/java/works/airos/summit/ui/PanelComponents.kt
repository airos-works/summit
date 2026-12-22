package works.airos.summit.ui

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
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
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import works.airos.summit.core.SummitCore

/** Animate only the incoming panel. A private or locked view must disappear immediately. */
@Composable
internal fun Modifier.panelEntrance(destination: Any = Unit): Modifier {
  val progress = remember(destination) { Animatable(if (SummitCore.flag("reduceMotion")) 1f else 0f) }
  LaunchedEffect(progress) { if (progress.value < 1f) progress.animateTo(1f, tween(180)) }
  return graphicsLayer {
    alpha = progress.value
    translationY = (1f - progress.value) * 12.dp.toPx()
  }
}

/** A choice of few: its name and what is chosen, which opens the list. */
@Composable
internal fun ChoiceRow(label: String, choices: List<String>, selected: Int, modifier: Modifier = Modifier, onChoose: (Int) -> Unit) {
  var open by remember { mutableStateOf(false) }
  Box(modifier) {
    Column(Modifier.fillMaxWidth().clickable(role = Role.DropdownList) { open = true }.padding(vertical = 6.dp)) {
      Text(label)
      Text("${choices.getOrElse(selected) { "" }} \u25BE", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.primary)
    }
    DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
      choices.forEachIndexed { index, choice ->
        DropdownMenuItem(text = { Text(choice) }, trailingIcon = if (index == selected) ({ Icon(SummitIcons.Check, "Selected") }) else null,
          onClick = {
            open = false
            if (index != selected) onChoose(index)
          })
      }
    }
  }
}

@Composable
internal fun PanelTitle(title: String, onDone: () -> Unit, onBack: (() -> Unit)? = null) {
  Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp, vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
    if (onBack != null) IconButton(onClick = onBack) { Icon(SummitIcons.Back, "Back") }
    Text(title, style = MaterialTheme.typography.titleLarge,
      modifier = Modifier.weight(1f).padding(start = if (onBack == null) 16.dp else 0.dp).semantics { heading() })
    TextButton(onClick = onDone) { Text("Done") }
  }
}

internal enum class Accent(val light: Color, val dark: Color) {
  Blue(Color(0xFF205DAF), Color(0xFFA9CBFF)),
  Teal(Color(0xFF006C60), Color(0xFF84DECD)),
  Violet(Color(0xFF6942A4), Color(0xFFD4B6FF)),
  Amber(Color(0xFF995000), Color(0xFFFFC079)),
  Rose(Color(0xFFAA3558), Color(0xFFFFB1C4)),
}

@Composable
internal fun PanelIcon(icon: ImageVector, accent: Accent) {
  val tint = if (MaterialTheme.colorScheme.surface.luminance() > 0.5f) accent.light else accent.dark
  Box(Modifier.size(36.dp).background(tint.copy(alpha = 0.13f), RoundedCornerShape(11.dp)),
    contentAlignment = Alignment.Center) {
    Icon(icon, null, Modifier.size(21.dp), tint = tint)
  }
}
