package works.airos.summit.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.key
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import works.airos.summit.browser.Browser
import works.airos.summit.browser.HttpSignIns

/** A server or proxy asks for a name and password (#800). Cancel shows the server's own page. */
@Composable
fun HttpSignInDialog(browser: Browser, question: HttpSignIns.Question) = key(question) {
  val name = remember { FocusRequester() }
  val password = remember { FocusRequester() }
  val settled = settled(question)
  val signIn = { settled { browser.signIns.answer(question, signIn = true) } }
  val cancel = { settled { browser.signIns.answer(question, signIn = false) } }
  AlertDialog(
    onDismissRequest = cancel,
    // A touch beside the question would lose what was typed.
    properties = DialogProperties(dismissOnClickOutside = false),
    title = { Text(question.heading) },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        for (line in question.lines) Text(line, Modifier.padding(bottom = 8.dp))
        OutlinedTextField(question.user, { question.user = it }, Modifier.fillMaxWidth().focusRequester(name),
          label = { Text("Name") }, singleLine = true,
          keyboardOptions = KeyboardOptions(KeyboardCapitalization.None, autoCorrectEnabled = false, imeAction = ImeAction.Next))
        OutlinedTextField(question.password, { question.password = it },
          Modifier.fillMaxWidth().padding(top = 8.dp).focusRequester(password),
          label = { Text("Password") }, singleLine = true, visualTransformation = PasswordVisualTransformation(),
          keyboardOptions = KeyboardOptions(KeyboardCapitalization.None, autoCorrectEnabled = false,
            keyboardType = KeyboardType.Password, imeAction = ImeAction.Done),
          keyboardActions = KeyboardActions(onDone = { signIn() }))
      }
      LaunchedEffect(question) { (if (question.user.isEmpty()) name else password).requestFocus() }
    },
    confirmButton = { TextButton(onClick = signIn) { Text("Sign in") } },
    dismissButton = { TextButton(onClick = cancel) { Text("Cancel") } },
  )
}
