package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser

/** The question after a crash (#956), with all that would be sent. Not over a private tab. */
@Composable
internal fun CrashReportDialog(browser: Browser) {
  val crashes = browser.crashReports
  val report = crashes.report ?: return
  if (browser.selected?.private == true || browser.question != null) return
  var never by remember { mutableStateOf(false) }
  fun close(send: Boolean) {
    crashes.report = null
    if (never) crashes.neverAsk()
    if (send) browser.newTab(report.form)
  }
  AlertDialog(
    onDismissRequest = { close(false) },
    title = { Text(report.title) },
    text = {
      Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(report.question)
        Surface(shape = RoundedCornerShape(12.dp), color = MaterialTheme.colorScheme.surfaceContainerHighest) {
          SelectionContainer(Modifier.fillMaxWidth().heightIn(max = 220.dp).verticalScroll(rememberScrollState())) {
            Text(report.text, Modifier.padding(12.dp), style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace)
          }
        }
        Row(Modifier.fillMaxWidth().clickable { never = !never }, verticalAlignment = Alignment.CenterVertically) {
          Checkbox(never, { never = it })
          Text(report.neverAsk)
        }
      }
    },
    confirmButton = { TextButton(onClick = { close(true) }) { Text(report.send) } },
    dismissButton = { TextButton(onClick = { close(false) }) { Text(report.dontSend) } },
  )
}
