package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

/**
 * Settings › Privacy › Fingerprinting (#350), as air/OS's Preferences › Privacy: the switch, and the sites where it is
 * off with Add and Remove. Changes apply to a page when it loads again.
 */
@Composable
fun FingerprintingSettings(browser: Browser) {
  val fingerprinting = browser.fingerprinting
  var on by remember { mutableStateOf(fingerprinting.enabled()) }
  var blend by remember { mutableStateOf(SummitCore.flag("fingerprintingBlendIn")) }
  var sites by remember { mutableStateOf(fingerprinting.sitesOff()) }
  var adding by remember { mutableStateOf("") }
  Column {
    Text("Fingerprinting", style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
      modifier = Modifier.padding(start = 16.dp, top = 12.dp, bottom = 4.dp))
    Row(Modifier.fillMaxWidth().clickable {
      on = !on
      fingerprinting.setEnabled(on)
      browser.extensions.reapplyNetwork()
    }.padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
      Text("Protect against fingerprinting", modifier = Modifier.weight(1f))
      Switch(checked = on, onCheckedChange = {
        on = it
        fingerprinting.setEnabled(it)
        browser.extensions.reapplyNetwork()
      })
    }
    Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
      Column(Modifier.weight(1f)) {
        Text("Blend in")
        Text("Report US English for the session while protection is on. Sites may show English content.",
          style = MaterialTheme.typography.bodySmall)
      }
      Switch(checked = blend, onCheckedChange = {
        if (SummitCore.setSetting("fingerprintingBlendIn", it.toString())) {
          SummitCore.save()
          blend = it
          browser.extensions.reapplyNetwork()
        }
      })
    }
    Text(
      "Sites read drawings and sounds with a little noise of their own, and see fewer details of this device. " +
        "Sites where it is off:",
      style = MaterialTheme.typography.bodySmall,
      color = MaterialTheme.colorScheme.onSurfaceVariant,
      modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
    )
    for (site in sites) {
      Row(Modifier.fillMaxWidth().padding(start = 32.dp, end = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(site, modifier = Modifier.weight(1f))
        TextButton(onClick = {
          fingerprinting.setSiteOff(site, false)
          sites = fingerprinting.sitesOff()
        }) { Text("Remove") }
      }
    }
    Row(Modifier.fillMaxWidth().padding(start = 32.dp, end = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      OutlinedTextField(adding, onValueChange = { adding = it }, singleLine = true, placeholder = { Text("example.com") },
        modifier = Modifier.weight(1f))
      TextButton(onClick = {
        if (adding.isNotBlank() && fingerprinting.setSiteOff(adding, true)) {
          adding = ""
          sites = fingerprinting.sitesOff()
        }
      }) { Text("Add") }
    }
  }
}

/**
 * Settings › Privacy › Hardened mode (#519), as air/OS's and Linux's: on every site, or (the shield's switch) on the
 * sites chosen there. From each page's next load.
 */
@Composable
fun HardenedSettings(browser: Browser) {
  val hardened = browser.hardened
  var mode by remember { mutableIntStateOf(hardened.mode()) }
  Column(Modifier.padding(horizontal = 16.dp, vertical = 6.dp)) {
    Text("Hardened mode", style = MaterialTheme.typography.titleMedium)
    Text("Limits scripts, graphics and fonts. A site becomes familiar after visits on two days or when you bookmark it. " +
      "Use the shield to trust a site.", style = MaterialTheme.typography.bodySmall)
    for ((index, label) in listOf("Only sites I choose", "Unfamiliar sites", "Every site").withIndex()) {
      Row(Modifier.fillMaxWidth().clickable {
        mode = index
        hardened.setMode(index)
      }, verticalAlignment = Alignment.CenterVertically) {
        RadioButton(selected = mode == index, onClick = null, modifier = Modifier.padding(10.dp))
        Text(label)
      }
    }
  }
}

/**
 * The shield sheet's switch for the shown page's site (as air/OS's shield panel and Linux's offer it): protection off or
 * on again, from a reload. A private tab's choice lasts as long as its private session.
 */
@Composable
fun FingerprintingSiteSwitch(browser: Browser, tab: Tab, onChanged: () -> Unit) {
  val fingerprinting = browser.fingerprinting
  if (!fingerprinting.applies(tab)) return
  var on by remember(tab.url) { mutableStateOf(fingerprinting.protects(tab)) }
  fun change(protect: Boolean) {
    fingerprinting.setSiteProtected(tab, protect)
    on = fingerprinting.protects(tab)
    tab.page?.reload()
    onChanged()
  }
  Row(Modifier.fillMaxWidth().clickable { change(!on) }.padding(vertical = 4.dp),
    verticalAlignment = Alignment.CenterVertically) {
    Text("Fingerprinting Protection", modifier = Modifier.weight(1f))
    Switch(checked = on, onCheckedChange = { change(it) })
  }
}
