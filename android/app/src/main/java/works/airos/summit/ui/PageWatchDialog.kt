package works.airos.summit.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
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
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.PageWatch

/** How often, and for what, a page is checked out of sight (#1376). */
@Composable
internal fun PageWatchDialog(browser: Browser) {
  val watch = browser.pageWatch
  val edit = watch.editing ?: return
  val had = edit.watch
  // core/PageWatch.h's kHours and Kind.
  val hours = listOf(1, 6, 24, 7 * 24)
  var often by remember(edit) { mutableIntStateOf(hours.indexOf(had?.hours ?: 24).coerceAtLeast(0)) }
  var kind by remember(edit) { mutableIntStateOf(had?.kind ?: 0) }
  var words by remember(edit) { mutableStateOf(had?.words.orEmpty()) }
  var amount by remember(edit) { mutableStateOf(had?.amount?.takeIf { it > 0 }?.let { java.math.BigDecimal.valueOf(it).stripTrailingZeros().toPlainString() }.orEmpty()) }
  var error by remember(edit) { mutableStateOf("") }
  var busy by remember(edit) { mutableStateOf(false) }
  val dismiss = { watch.editing = null }
  AlertDialog(
    onDismissRequest = dismiss,
    title = { Text("Notify when this page changes") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        ChoiceRow("Check", listOf("Every hour", "Every 6 hours", "Every day", "Every week"), often) { often = it }
        ChoiceRow("Notify when", listOf("Anything changes", "A text appears", "A text disappears", "The price is below"), kind) { kind = it; error = "" }
        if (kind == 1 || kind == 2) OutlinedTextField(words, { words = it.take(200); error = "" }, label = { Text("Text") }, singleLine = true,
          modifier = Modifier.fillMaxWidth())
        if (kind == 3) OutlinedTextField(amount, { amount = it.take(20); error = "" }, label = { Text("Amount") }, singleLine = true,
          keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal), modifier = Modifier.fillMaxWidth())
        if (error.isNotEmpty()) Text(error, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall,
          modifier = Modifier.padding(top = 8.dp).semantics { liveRegion = LiveRegionMode.Polite })
        Text("Summit loads the page out of sight with your sign-in there, and the site sees a visit. Android decides when Summit may do that " +
          "while it is closed: the chosen time is the earliest, not a promise. Not on a metered connection or with Battery Saver on.",
          style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 12.dp))
        if (had != null) TextButton(onClick = { dismiss(); watch.stop(had.key) }) { Text("Stop notifying") }
      }
    },
    confirmButton = {
      TextButton(enabled = !busy && ((kind != 1 && kind != 2) || words.isNotBlank()) && (kind != 3 || amount.isNotBlank()), onClick = {
        busy = true
        watch.start(edit, hours[often], kind, words, amount) { wrong ->
          busy = false
          error = wrong
          if (wrong.isEmpty() && watch.editing === edit) dismiss()
        }
      }) { Text(if (had == null) "Notify me" else "Save") }
    },
    dismissButton = { TextButton(onClick = dismiss) { Text("Cancel") } },
  )
}
