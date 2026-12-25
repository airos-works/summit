package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Tab

private fun captureText(devices: Int) = when (devices) {
  1 -> "camera"
  2 -> "microphone"
  else -> "camera and microphone"
}

/** The mark of a tab whose page uses the camera or the microphone (#832), in the tab lists. */
@Composable
internal fun CaptureMark(tab: Tab, modifier: Modifier) {
  if (tab.capture == 0) return
  Icon(if (tab.capture and 1 != 0) SummitIcons.Camera else SummitIcons.Microphone,
    "Using your " + captureText(tab.capture), modifier, tint = MaterialTheme.colorScheme.error)
}

/** The same mark in the address field, which says what is in use and ends it. */
@Composable
internal fun CaptureButton(tab: Tab) {
  if (tab.capture == 0) return
  var open by remember(tab) { mutableStateOf(false) }
  Box(Modifier.clickable { open = true }.padding(6.dp)) {
    CaptureMark(tab, Modifier.size(18.dp))
    DropdownMenu(open, { open = false }) {
      Text("This page is using your " + captureText(tab.capture), Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
        style = MaterialTheme.typography.labelLarge)
      // One press ends all of it.
      DropdownMenuItem(text = { Text("Stop the " + captureText(tab.capture)) }, onClick = {
        open = false
        tab.page?.stopCapture(tab.capture)
      })
    }
  }
}
