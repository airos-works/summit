package works.airos.summit.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore
import kotlin.math.roundToInt

private fun time(seconds: Double): String {
  val total = seconds.toInt().coerceAtLeast(0)
  fun two(n: Int) = n.toString().padStart(2, '0')
  val minutes = if (total >= 3600) "${total / 3600}:${two(total / 60 % 60)}" else (total / 60).toString()
  return "$minutes:${two(total % 60)}"
}

@Composable
internal fun MediaControls(browser: Browser, selected: Tab?, onBack: () -> Unit, onDismiss: () -> Unit) {
  Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
    IconButton(onClick = onBack) { Icon(SummitIcons.Back, "Back to the menu") }
    Text("Media controls", style = MaterialTheme.typography.titleMedium)
  }
  val script = remember { SummitCore.mediaControls() }
  var any = false
  for (tab in browser.tabs) {
    if (tab.private != (selected?.private == true) || (tab.private && browser.privateLocked) || tab.crashed) continue
    val page = tab.page ?: continue
    val document = tab.mediaDocument
    key(tab.id, page, document) {
      var state by remember { mutableStateOf<JSONObject?>(null) }
      fun current() = tab.page === page && !page.isDestroyed && document == tab.mediaDocument &&
        tab in browser.tabs && !(tab.private && browser.privateLocked)
      fun read(command: String = "", value: Int = 0) {
        if (!current()) return
        page.evaluateJavascriptInWorld("summit-media", "$script('$command',$value)") { result ->
          if (current()) state = runCatching { JSONObject(result) }.getOrNull()?.takeIf { it.has("volume") }
        }
      }
      // Discover once, then follow only playing and paused tabs until dismissal.
      LaunchedEffect(tab.playingAudio, tab.loading) {
        do {
          read()
          delay(1000)
        } while (current() && (tab.playingAudio || state != null))
      }
      state?.let { media ->
        any = true
        MenuCard {
          Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 4.dp), verticalAlignment = Alignment.CenterVertically) {
            val title = media.optString("title").ifBlank { tab.displayTitle }
            val artist = media.optString("artist")
            Text(if (artist.isEmpty()) title else "$title — $artist", Modifier.weight(1f), maxLines = 2,
              overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.titleSmall)
            TextButton(onClick = {
              if (current()) {
                onDismiss()
                browser.select(tab)
              }
            }) { Text("Show tab") }
          }
          val duration = media.optDouble("duration")
          val position = media.optDouble("time")
          val seekable = media.optBoolean("seekable") && duration > 0
          if (seekable) {
            MediaSlider("Seek", (position / duration).toFloat().coerceIn(0f, 1f),
              { "${time(it * duration)} / ${time(duration)}" }) { read("seek", (it * 10000).roundToInt()) }
          } else {
            Text(if (duration < 0) "Live" else time(position), Modifier.padding(horizontal = 16.dp))
          }
          Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly, verticalAlignment = Alignment.CenterVertically) {
            TextButton(enabled = seekable, onClick = { read("backward") }) { Text("−10 s") }
            val paused = media.optBoolean("paused")
            Button(onClick = { read(if (paused) "play" else "pause") }) { Text(if (paused) "Play" else "Pause") }
            TextButton(enabled = seekable, onClick = { read("forward") }) { Text("+10 s") }
          }
          MediaSlider("Volume", media.optInt("volume") / 100f, { "${(it * 100).roundToInt()}%" }) {
            read("volume", (it * 100).roundToInt())
          }
        }
      }
    }
  }
  if (!any) Text("No media playing", Modifier.padding(16.dp))
}

@Composable
private fun MediaSlider(label: String, value: Float, format: (Float) -> String, commit: (Float) -> Unit) {
  var drag by remember { mutableStateOf<Float?>(null) }
  Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically,
    horizontalArrangement = Arrangement.spacedBy(8.dp)) {
    if (label == "Volume") Icon(SummitIcons.Audio, null)
    Slider(value = drag ?: value, onValueChange = { drag = it }, onValueChangeFinished = {
      drag?.let(commit)
      drag = null
    }, modifier = Modifier.weight(1f).semantics { contentDescription = label })
    Text(format(drag ?: value), style = MaterialTheme.typography.labelMedium)
  }
}
