package works.airos.summit.ui

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.PageTranslation.Phase
import works.airos.summit.browser.Tab

@Composable
internal fun TranslationBar(browser: Browser, tab: Tab) {
  val state = tab.translation ?: return
  if (state.phase == Phase.Original || state.message.isEmpty()) return
  val translation = browser.translation
  if (state.phase == Phase.Offer && state.confirm) {
    AlertDialog(
      onDismissRequest = { state.confirm = false },
      title = { Text("Translate from ${state.source} to ${state.target}?") },
      text = {
        Column(Modifier.verticalScroll(rememberScrollState())) {
          Text("Download ${(state.bytes + 999999) / 1000000} MB of language files from Mozilla? " +
            "They stay on this device, even after private tabs close. Summit translates on this device without sending page text.")
          if (!state.never && state.site.isNotEmpty()) {
            TextButton(onClick = { translation.never(tab) }) { Text("Never translate ${state.site}") }
          }
        }
      },
      confirmButton = { TextButton(onClick = { translation.download(tab) }) { Text("Download and translate") } },
      dismissButton = { TextButton(onClick = { state.confirm = false; state.dismissed = true }) { Text("Not now") } },
    )
  }
  if (state.dismissed) return
  Surface(color = MaterialTheme.colorScheme.surfaceContainer) {
    Row(Modifier.fillMaxWidth().padding(start = 12.dp), verticalAlignment = Alignment.CenterVertically) {
      Text(state.message, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium)
      when (state.phase) {
        Phase.Offer -> TextButton(onClick = { state.confirm = true }) { Text("Review") }
        Phase.Translated -> TextButton(onClick = { translation.restore(tab) }) { Text("Show original") }
        Phase.Checking, Phase.Working -> TextButton(onClick = { translation.restore(tab) }) { Text("Stop") }
        else -> Unit
      }
      ToolIcon(SummitIcons.Close, "Dismiss translation") { state.dismissed = true }
    }
  }
}

/** The main menu's translation items for the tab: label and action, none when the page can't be translated. */
internal fun translationMenuItems(browser: Browser, tab: Tab): List<Pair<String, () -> Unit>> {
  val translation = browser.translation
  if (!translation.eligible(tab)) return emptyList()
  val state = tab.translation
  return buildList {
    when (state?.phase) {
      Phase.Translated -> add("Show Original" to { translation.restore(tab) })
      Phase.Checking, Phase.Working -> add("Stop Translating" to { translation.restore(tab) })
      else -> add("Translate Page…" to {
        if (state?.phase == Phase.Offer) {
          state.dismissed = false
          state.confirm = true
        } else translation.probe(tab, true)
      })
    }
    if (state != null && !state.never && state.site.isNotEmpty() && state.phase in listOf(Phase.Offer, Phase.Translated)) {
      add("Never Translate ${state.site}" to { translation.never(tab) })
    }
  }
}
