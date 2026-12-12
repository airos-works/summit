package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.AndroidSettings
import works.airos.summit.browser.PrivateTabLock

private fun delayLabel(minutes: Long) = when (minutes) {
  0L -> "As soon as you leave Summit"
  1L -> "After 1 minute away"
  else -> "After $minutes minutes away"
}

/** Settings › Security › when private tabs lock (#345's idle lock; the lock itself is #479's). */
@Composable
fun PrivateLockDelaySetting() {
  val context = LocalContext.current
  var minutes by remember { mutableLongStateOf(PrivateTabLock.delayMinutes(context)) }
  var menu by remember { mutableStateOf(false) }
  Box(Modifier.padding(start = 16.dp, end = 16.dp, bottom = 6.dp)) {
    Row(Modifier.fillMaxWidth().clickable { menu = true }.padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      Text("Lock: ", color = MaterialTheme.colorScheme.onSurfaceVariant)
      Text("${delayLabel(minutes)} \u25BE", color = MaterialTheme.colorScheme.primary)
    }
    DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
      for (choice in PrivateTabLock.CHOICES) DropdownMenuItem(text = { Text(delayLabel(choice)) }, onClick = {
        minutes = choice
        AndroidSettings.setLong(context, PrivateTabLock.DELAY_MINUTES, choice)
        menu = false
      })
    }
  }
}
