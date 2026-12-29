package works.airos.summit.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.ExternalLinks

/** A link for another app (#815): names the site that asks and the app. */
@Composable
fun ExternalLinkDialog(browser: Browser, question: ExternalLinks.Question) = key(question) {
  var always by remember { mutableStateOf(false) }
  val settled = settled(question)
  val cancel = { settled { browser.externalLinks.answer(question, open = false, always = false) } }
  AlertDialog(
    onDismissRequest = cancel,
    title = { Text(question.title) },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        Text(question.text)
        if (question.option.isNotEmpty())
          Row(Modifier.fillMaxWidth().padding(top = 8.dp).toggleable(always, role = Role.Checkbox) { always = it },
            verticalAlignment = Alignment.CenterVertically) {
            Checkbox(checked = always, onCheckedChange = null, modifier = Modifier.padding(top = 12.dp, end = 12.dp, bottom = 12.dp))
            Text(question.option)
          }
      }
    },
    confirmButton = { TextButton(onClick = { settled { browser.externalLinks.answer(question, open = true, always = always) } }) { Text("Open") } },
    dismissButton = { TextButton(onClick = cancel) { Text("Cancel") } },
  )
}
