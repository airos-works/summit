package works.airos.summit.ui

import android.widget.Toast
import androidx.compose.foundation.Image
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser

/** Capture Visible Page and Capture Full Page (#711): while it works, its question, and the picture. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun CaptureDialogs(browser: Browser) {
  val capture = browser.capture
  val context = LocalContext.current
  // The person went to another tab.
  LaunchedEffect(browser.visibleTab) { if (capture.working) capture.cancel() }
  capture.question?.let { question ->
    AlertDialog(onDismissRequest = { question.answer(false) },
      title = { Text("Capture full page") },
      text = { Text(question.message) },
      confirmButton = { TextButton(onClick = { question.answer(true) }) { Text("Capture first part") } },
      dismissButton = { TextButton(onClick = { question.answer(false) }) { Text("Cancel") } })
    return
  }
  if (capture.working) AlertDialog(onDismissRequest = {},
    text = {
      Row(verticalAlignment = Alignment.CenterVertically) {
        CircularProgressIndicator(Modifier.padding(end = 16.dp).size(28.dp))
        Text("Capturing page…")
      }
    },
    confirmButton = { TextButton(onClick = { capture.cancel() }) { Text("Cancel") } })
  if (capture.error.isNotEmpty()) AlertDialog(onDismissRequest = { capture.dismiss() },
    text = { Text(capture.error) },
    confirmButton = { TextButton(onClick = { capture.dismiss() }) { Text("OK") } })
  capture.picture?.let { picture ->
    val image = remember(picture) { picture.bitmap.asImageBitmap() }
    fun done(message: String) {
      capture.dismiss()
      Toast.makeText(context, message, Toast.LENGTH_SHORT).show()
    }
    AlertDialog(onDismissRequest = { capture.dismiss() },
      title = { Text("Captured page") },
      text = {
        Column {
          Column(Modifier.weight(1f, fill = false).heightIn(max = 420.dp).verticalScroll(rememberScrollState())) {
            Image(image, "Picture of the page, ${image.width} by ${image.height} pixels", contentScale = ContentScale.FillWidth,
              modifier = Modifier.fillMaxWidth().border(1.dp, MaterialTheme.colorScheme.outlineVariant))
          }
          FlowRow(Modifier.fillMaxWidth().padding(top = 8.dp), horizontalArrangement = Arrangement.End) {
            TextButton(onClick = { capture.dismiss() }) { Text("Cancel") }
            TextButton(onClick = {
              capture.copy(picture)
              done("Copied")
            }) { Text("Copy") }
            TextButton(onClick = {
              capture.save(picture) { saved -> Toast.makeText(context, if (saved) "Saved in Pictures" else "Couldn’t save the picture", Toast.LENGTH_SHORT).show() }
              capture.dismiss()
            }) { Text("Save") }
            TextButton(onClick = {
              capture.share(picture, context)
              capture.dismiss()
            }) { Text("Share") }
          }
        }
      },
      confirmButton = {})
  }
}
