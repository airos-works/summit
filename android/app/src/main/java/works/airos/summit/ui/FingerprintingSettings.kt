package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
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
  var automatic by remember { mutableStateOf(SummitCore.flag("autoTranslateBlendIn")) }
  fun translationExceptions(): List<String> {
    val sites = org.json.JSONArray(SummitCore.setting("translationNeverSites"))
    return List(sites.length()) { sites.getString(it) }
  }
  var excluded by remember { mutableStateOf(translationExceptions()) }
  var checkExit by remember { mutableStateOf(SummitCore.flag("vpnTimeZoneLookup")) }
  var sites by remember { mutableStateOf(fingerprinting.sitesOff()) }
  var adding by remember { mutableStateOf("") }
  fun protection(enabled: Boolean) {
    on = enabled
    fingerprinting.setEnabled(enabled)
    browser.extensions.reapplyNetwork()
  }
  fun change(setting: String, enabled: Boolean, apply: (Boolean) -> Unit) {
    if (!SummitCore.setSetting(setting, enabled.toString())) return
    SummitCore.save()
    apply(enabled)
    browser.extensions.reapplyNetwork()
  }
  Column {
    Text("Fingerprinting", style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
      modifier = Modifier.padding(start = 16.dp, top = 12.dp, bottom = 4.dp))
    Row(Modifier.fillMaxWidth().clickable { protection(!on) }.padding(horizontal = 16.dp, vertical = 6.dp),
      verticalAlignment = Alignment.CenterVertically) {
      Text("Protect against fingerprinting", modifier = Modifier.weight(1f).padding(end = 12.dp))
      Switch(checked = on, onCheckedChange = ::protection)
    }
    Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
      Column(Modifier.weight(1f).padding(end = 12.dp)) {
        Text("Blend in")
        Text("Report US English throughout protected sessions, including private tabs. Reload open pages to update their language.",
          style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
      }
      Switch(checked = blend, onCheckedChange = { value -> change("fingerprintingBlendIn", value) { blend = it } })
    }
    if (blend) {
      Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
          Text("Translate pages automatically")
          Text("Translate into your app language on this device. Summit asks before downloading language files. " +
            "Translations can contain mistakes and websites can see changes to their text.",
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Switch(checked = automatic, onCheckedChange = { value ->
          if (SummitCore.setSetting("autoTranslateBlendIn", value.toString())) {
            SummitCore.save()
            automatic = value
          }
        })
      }
    }
    if (excluded.isNotEmpty()) {
      Text("Never translate", style = MaterialTheme.typography.titleSmall, modifier = Modifier.padding(start = 16.dp))
      for (site in excluded) {
        Row(Modifier.fillMaxWidth().padding(start = 32.dp, end = 8.dp), verticalAlignment = Alignment.CenterVertically) {
          Text(site, modifier = Modifier.weight(1f))
          TextButton(onClick = {
            SummitCore.neverTranslate(site, false)
            SummitCore.save()
            excluded = translationExceptions()
          }) { Text("Remove") }
        }
      }
    }
    if (blend) {
      val exit = browser.extensions.vpnTimeZone
      Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
          Text("Match VPN time zone")
          Text("Ask Proton through the VPN for its exit location. Proton sees the VPN’s IP address. Pages may show different local times. Tor always uses UTC.",
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
          if (checkExit && exit.status.isNotEmpty()) Text(exit.status, style = MaterialTheme.typography.bodySmall)
        }
        Switch(checked = checkExit, onCheckedChange = { value -> change("vpnTimeZoneLookup", value) { checkExit = it } })
      }
      if (checkExit) TextButton(enabled = !exit.checking, onClick = {
        browser.extensions.reapplyNetwork(refreshExit = true)
      }, modifier = Modifier.padding(start = 8.dp)) { Text("Check VPN exit again") }
    }
    Text(
      "Sites read drawings and sounds with a little noise of their own, and see fewer details of this device. " +
        "Sites where it is off:",
      style = MaterialTheme.typography.bodySmall,
      color = MaterialTheme.colorScheme.onSurfaceVariant,
      modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
    )
    val refusal = remember { Refusal() }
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
      EntryField(adding, { adding = it }, refusal, placeholder = "example.com",
        modifier = Modifier.weight(1f))
      TextButton(onClick = {
        val taken = adding.isNotBlank() && fingerprinting.setSiteOff(adding, true)
        if (refusal.check(if (taken) "" else "This is not a site's name. Write it as in example.com.")) {
          adding = ""
          sites = fingerprinting.sitesOff()
        }
      }) { Text("Add") }
    }
  }
}

/** Settings › Privacy › Hardened mode (#519, #517). From each page's next load. */
@Composable
fun HardenedSettings(browser: Browser) {
  val hardened = browser.hardened
  var mode by remember { mutableStateOf(hardened.mode()) }
  Column(Modifier.fillMaxWidth().selectableGroup().padding(horizontal = 16.dp, vertical = 6.dp)) {
    Text("Hardened mode", style = MaterialTheme.typography.titleMedium)
    Text("Limits scripts, graphics and fonts. Bookmark a site or visit on two days to make it familiar. " +
      "Private tabs treat all sites as unfamiliar. Use the shield for individual sites.",
      style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    for ((key, label) in listOf("chosen" to "Only sites I choose", "unfamiliar" to "Unfamiliar sites", "everywhere" to "Every site")) {
      Row(Modifier.fillMaxWidth().selectable(mode == key, role = Role.RadioButton, onClick = {
        hardened.setMode(key)
        mode = hardened.mode()
      }), verticalAlignment = Alignment.CenterVertically) {
        RadioButton(selected = mode == key, onClick = null, modifier = Modifier.padding(12.dp))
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
    tab.reloadBySummit()
    onChanged()
  }
  Row(Modifier.fillMaxWidth().clickable { change(!on) }.padding(vertical = 4.dp),
    verticalAlignment = Alignment.CenterVertically) {
    Text("Fingerprinting Protection", modifier = Modifier.weight(1f).padding(end = 12.dp))
    Switch(checked = on, onCheckedChange = { change(it) })
  }
}
