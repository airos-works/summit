package works.airos.summit.ui

import androidx.activity.compose.PredictiveBackHandler
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.FiniteAnimationSpec
import androidx.compose.animation.core.snap
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.BottomSheetDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.MotionScheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.error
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

/** No movement, for "Reduce motion". */
private object NoMotion : MotionScheme {
  override fun <T> defaultSpatialSpec(): FiniteAnimationSpec<T> = snap()
  override fun <T> fastSpatialSpec(): FiniteAnimationSpec<T> = snap()
  override fun <T> slowSpatialSpec(): FiniteAnimationSpec<T> = snap()
  override fun <T> defaultEffectsSpec(): FiniteAnimationSpec<T> = snap()
  override fun <T> fastEffectsSpec(): FiniteAnimationSpec<T> = snap()
  override fun <T> slowEffectsSpec(): FiniteAnimationSpec<T> = snap()
}

/**
 * Material's sheet from the bottom edge: it can be dragged down, and Android shows its closing while the back gesture goes
 * on. A strip of the page stays above a long one, to tap on and to see that it is a sheet.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun BottomSheet(onDismiss: () -> Unit, color: Color = BottomSheetDefaults.ContainerColor, content: @Composable ColumnScope.() -> Unit) {
  val still = remember { SummitCore.flag("reduceMotion") }
  MaterialTheme(motionScheme = if (still) NoMotion else MaterialTheme.motionScheme) {
    ModalBottomSheet(onDismissRequest = onDismiss, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
      sheetMaxWidth = 560.dp, containerColor = color, dragHandle = {
        // Material's own takes 48 dp, and the menu's last item would be out of sight.
        Box(Modifier.padding(vertical = 10.dp).size(width = 32.dp, height = 4.dp)
          .background(MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.6f), RoundedCornerShape(2.dp)))
      },
      modifier = Modifier.windowInsetsPadding(WindowInsets.statusBars).padding(top = 24.dp), content = content)
  }
}

/** Why a field's text was not taken (#839), in words. */
internal class Refusal {
  var text by mutableStateOf("")
    private set
  /** The last try is over with the field still the place to go on. */
  internal var stay = true
    private set
  internal var tries by mutableIntStateOf(0)
    private set

  /** problem: "" when it was taken, which is the answer. stay: the field takes the focus back. */
  fun check(problem: String, stay: Boolean = true): Boolean {
    text = problem
    this.stay = stay
    if (problem.isNotEmpty()) tries++
    return problem.isEmpty()
  }

  fun clear() {
    text = ""
  }
}

/** A field that says under itself why its text was not taken; a screen reader says it too, again at each try. */
@Composable
internal fun EntryField(value: String, onValueChange: (String) -> Unit, refusal: Refusal, modifier: Modifier = Modifier,
  label: String = "", placeholder: String = "", singleLine: Boolean = true, minLines: Int = 1, focus: FocusRequester = remember { FocusRequester() },
  keyboardOptions: KeyboardOptions = KeyboardOptions.Default) {
  val view = LocalView.current
  LaunchedEffect(refusal.tries) {
    if (refusal.text.isEmpty()) return@LaunchedEffect
    if (refusal.stay) focus.requestFocus()
    say(view, refusal.text)
  }
  OutlinedTextField(value, onValueChange = {
    refusal.clear()
    onValueChange(it)
  }, singleLine = singleLine, minLines = minLines, label = if (label.isEmpty()) null else ({ Text(label) }),
    placeholder = if (placeholder.isEmpty()) null else ({ Text(placeholder) }), isError = refusal.text.isNotEmpty(),
    supportingText = if (refusal.text.isEmpty()) null else ({ Text(refusal.text) }), keyboardOptions = keyboardOptions,
    modifier = modifier.focusRequester(focus).semantics { if (refusal.text.isNotEmpty()) error(refusal.text) })
}

/** A live region is silent when its text is the same again. */
@Suppress("DEPRECATION")
internal fun say(view: android.view.View, text: String) = view.announceForAccessibility(text)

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

/** Follow the back gesture without reattaching the page or revealing a locked tab. */
@Composable
internal fun Modifier.panelBack(enabled: Boolean = true, onBack: () -> Unit): Modifier {
  val still = SummitCore.flag("reduceMotion")
  var progress by remember { mutableFloatStateOf(0f) }
  PredictiveBackHandler(enabled = enabled) { events ->
    try {
      events.collect { if (!still) progress = it.progress }
      onBack()
    } finally {
      // A cancelled gesture leaves the panel and all its edits in place.
      progress = 0f
    }
  }
  if (!enabled || still) return this
  return graphicsLayer {
    scaleX = 1f - progress * 0.08f
    scaleY = scaleX
    alpha = 1f - progress * 0.25f
  }
}

@Composable
internal fun PanelTitle(title: String, onBack: () -> Unit, close: Boolean = false, actions: @Composable () -> Unit = {}) {
  Row(Modifier.fillMaxWidth().padding(4.dp), verticalAlignment = Alignment.CenterVertically) {
    IconButton(onClick = onBack) {
      if (close) Icon(SummitIcons.Close, "Close $title") else Icon(SummitIcons.Back, "Back")
    }
    Text(title, style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f).semantics { heading() })
    actions()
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
