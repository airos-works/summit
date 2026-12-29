package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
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
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.json.JSONObject
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

/**
 * Whether the content blocker is at work on the page's site: the level is on and the site's shields are up. Always in
 * private and Tor tabs (#463): the engine blocks at least at Standard there, whatever Settings or the site's choices say.
 */
private fun shieldsUp(browser: Browser, tab: Tab, choices: JSONObject): Boolean =
  tab.private || tab.tor ||
    (browser.contentBlocker.level() != "off" && !choices.optBoolean("off") && !choices.optBoolean("blockerOff"))

/** The shield in the address field (#319, #346): how many of the page's requests were stopped; hollow when the site's shields are down. */
@Composable
fun ShieldButton(browser: Browser, tab: Tab) {
  val choices = remember(tab.url, browser.shieldPanel) { browser.contentBlocker.shieldChoices(tab.url) }
  val up = shieldsUp(browser, tab, choices)
  val count = tab.stoppedRequests
  Row(
    Modifier.clickable { browser.shieldPanel = true }.padding(start = 6.dp, top = 4.dp, bottom = 4.dp),
    verticalAlignment = Alignment.CenterVertically,
  ) {
    Icon(
      if (up) SummitIcons.Shield else SummitIcons.ShieldOutline,
      contentDescription = if (up) "Shields: $count ${if (count == 1) "request" else "requests"} stopped" else "Shields are down",
      modifier = Modifier.size(18.dp),
      tint = if (up) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
    )
    if (up && count > 0) {
      Text(if (count > 99) "99+" else count.toString(), fontSize = 12.sp, color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(start = 2.dp))
    }
  }
}

/** What the shield's panel shows on air/OS: the site, its shields, what was stopped and why, its own choices. */
@Composable
fun ShieldSheet(browser: Browser, tab: Tab, onDismiss: () -> Unit, onSettings: () -> Unit) {
  val blocker = browser.contentBlocker
  var generation by remember { mutableIntStateOf(0) }
  val choices = remember(tab.url, generation) { blocker.shieldChoices(tab.url) }
  val protections = remember(tab, tab.url, generation, tab.protectionsVersion) { blocker.protections(tab) }
  val site = choices.optString("site")
  val up = shieldsUp(browser, tab, choices)
  // Private and Tor tabs keep their protections up (#463) and save nothing about the sites they visit: the site's
  // choices are made in normal tabs.
  val forced = tab.private || tab.tor
  // Only a site in Compatibility mode (#628) has it: its shields are down with it, and stay so for its switch.
  val compatibility = !forced && choices.optBoolean("compatibility")
  var advanced by remember { mutableStateOf(false) }
  var forgetting by remember { mutableStateOf(false) }

  // Every change applies from the next load, as on air/OS: the page loads again.
  fun change(permission: String, state: Int) {
    if (blocker.changeShield(tab.url, permission, state)) {
      generation++
      tab.reloadBySummit()
    }
  }

  BottomSheet(onDismiss) {
    Column(Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 8.dp)) {
      Text(site.ifEmpty { "This page" }, style = MaterialTheme.typography.titleMedium)
      Row(Modifier.fillMaxWidth().padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Text("Shields for this site", modifier = Modifier.weight(1f).padding(end = 12.dp))
        Switch(checked = up, enabled = !forced && !compatibility && blocker.level() != "off" && site.isNotEmpty(), onCheckedChange = { on ->
          change("shields", if (on) -1 else 0)
        })
      }
      if (!forced && site.isNotEmpty()) SiteSwitch("Compatibility mode for this site",
        if (compatibility) "Cookie and fingerprinting protection and the site's user agent and font choices are off too."
        else "For a site that does not work.", compatibility) { change("compatibility", if (it) 1 else -1) }
      if (forced) Note("Private tabs always block trackers and keep this site's protections up. Choices for the site are made in normal tabs.")
      when {
        !forced && blocker.level() == "off" -> Note("Blocking trackers and ads is off in Settings.")
        compatibility -> Note("Compatibility mode: nothing is blocked and no extension runs on this site.")
        !up -> Note("Shields are down: this site loads everything.")
        else -> {
          val stopped = protections.optInt("stopped")
          Text(
            when (stopped) {
              0 -> "Nothing stopped on this page"
              1 -> "1 request stopped"
              else -> "$stopped requests stopped"
            },
            style = MaterialTheme.typography.bodyLarge,
          )
          val sites = protections.optJSONArray("sites")
          if (sites != null) {
            for (i in 0 until minOf(sites.length(), 20)) {
              val entry = sites.getJSONObject(i)
              val reasons = entry.optJSONArray("reasons")
              val why = (0 until (reasons?.length() ?: 0)).map { reasons!!.getJSONObject(it) }.mapNotNull { reason ->
                when (reason.optString("kind")) {
                  "blocked" -> reason.optString("title").ifEmpty { "Blocked" }.let { if (it.startsWith("Blocked")) it else "Blocked by $it" }
                  "redirected" -> "Stand-in served"
                  "cloaked" -> "Cloaked tracker (alias of ${reason.optString("cname")})"
                  "https" -> "Upgraded to HTTPS"
                  "page" -> "Page stopped (${reason.optString("title")})"
                  else -> null
                }
              }.distinct().joinToString(", ")
              Row(Modifier.fillMaxWidth().padding(top = 6.dp)) {
                Column(Modifier.weight(1f)) {
                  Text(entry.optString("site"), maxLines = 1, overflow = TextOverflow.Ellipsis)
                  if (why.isNotEmpty()) Text(why, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                Text(entry.optInt("count").toString(), modifier = Modifier.padding(start = 8.dp))
              }
            }
          }
          if (!forced && (protections.optBoolean("cookieNoticeHidden") || choices.optBoolean("cookieNoticesShown"))) {
            HorizontalDivider(Modifier.padding(vertical = 8.dp))
            val shown = choices.optBoolean("cookieNoticesShown")
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
              Text(if (shown) "Cookie notices are shown on this site" else "Cookie notice hidden", modifier = Modifier.weight(1f))
              TextButton(onClick = { change("cookie-notices", if (shown) -1 else 0) }) {
                Text(if (shown) "Hide Them" else "Show It on This Site")
              }
            }
          }
        }
      }
      if (!tab.tor) browser.extensions.blockingFaultText(tab.private).takeIf { it.isNotEmpty() }?.let { Note(it) }
      protections.optJSONArray("readers")?.let { readers ->
        if (readers.length() > 0) {
          HorizontalDivider(Modifier.padding(vertical = 8.dp))
          Text("Read by scripts", style = MaterialTheme.typography.titleSmall)
          for (i in 0 until readers.length()) {
            val reader = readers.getJSONObject(i)
            Text(reader.getString("site"), modifier = Modifier.padding(top = 6.dp))
            Note(reader.getString("description"))
          }
        }
      }
      // The site's own protections (#529, as Linux's and air/OS's shield): normal tabs only; a private tab keeps the
      // choices that raise protection (Block scripts, Only HTTPS) without offering any.
      if (!forced && site.isNotEmpty()) {
        HorizontalDivider(Modifier.padding(vertical = 8.dp))
        SiteProtections(browser, tab, choices, generation, onChange = { p, v -> change(p, v) }, onForget = { forgetting = true })
      } else if (tab.private && !tab.tor && site.isNotEmpty()) {
        // As the page menu offered it (#463): the private session's own, saved nowhere. Tor tabs keep theirs.
        HorizontalDivider(Modifier.padding(vertical = 8.dp))
        FingerprintingSiteSwitch(browser, tab, onChanged = {})
      } else if (tab.tor && site.isNotEmpty()) {
        HorizontalDivider(Modifier.padding(vertical = 8.dp))
        Note("Hardened mode is always on in Tor tabs. It limits scripts, graphics and fonts, so some sites may not work.")
      }
      if (!forced) {
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Text("Advanced", color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.fillMaxWidth().clickable { advanced = !advanced }.padding(vertical = 6.dp))
      }
      if (!forced && advanced && site.isNotEmpty()) {
        Text("Blocking on this site", style = MaterialTheme.typography.labelLarge, modifier = Modifier.padding(top = 4.dp))
        val blocking = choices.optString("blocking")
        for ((value, label) in listOf("" to "Default (${blocker.level().replaceFirstChar { it.uppercase() }})", "standard" to "Standard",
            "aggressive" to "Aggressive")) {
          Row(Modifier.fillMaxWidth().clickable {
            change("content-blocker", when (value) { "standard" -> 1; "aggressive" -> 2; else -> -1 })
          }, verticalAlignment = Alignment.CenterVertically) {
            RadioButton(selected = blocking == value, onClick = null, modifier = Modifier.padding(6.dp))
            Text(label)
          }
        }
        // The site's own web fonts, user agent and Reader view (#639).
        val labels = remember { JSONObject(SummitCore.siteChoices()) }
        val fonts = labels.getJSONArray("webFonts").strings()
        val everywhere = labels.getJSONArray("webFontIds").strings().indexOf(SummitCore.setting("webFonts")).coerceAtLeast(0)
        ChoiceRow("Web fonts", listOf("Default (${fonts[everywhere]})") + fonts, choices.optInt("webFonts", -1) + 1) {
          change("web-fonts", it - 1)
        }
        ChoiceRow("User agent", labels.getJSONArray("userAgents").strings(), choices.optInt("userAgent")) { change("user-agent", it) }
        SiteSwitch("Always use Reader on this site", "Its articles open in Reader view.", choices.optBoolean("reader")) {
          // Also for the page shown now, had it been left before.
          tab.readerShown = ""
          change("reader", if (it) 1 else -1)
        }
        TextButton(onClick = { change("forget", 0) }) { Text("Forget This Site's Choices") }
      }
      Box(Modifier.fillMaxWidth().padding(top = 4.dp)) {
        TextButton(onClick = onSettings) { Text("Trackers and Ads Settings") }
      }
    }
  }
  if (forgetting) ForgetSiteDialog(browser, works.airos.summit.browser.PrivacyNative.domainOf(tab.url).ifEmpty { site }, onDismiss = { forgetting = false }, onForgotten = {
    generation++
    onDismiss()
  })
}

/**
 * The site's switches (#529): fingerprinting protection (moved here from the page menu, as in Linux's shield), tracking
 * parameters, Block scripts, Only HTTPS and Stay signed in, then Forget This Site. Each applies as the page loads again.
 */
@Composable
private fun SiteProtections(browser: Browser, tab: Tab, choices: JSONObject, generation: Int, onChange: (String, Int) -> Unit,
  onForget: () -> Unit) {
  val own = remember(tab.url, generation) { JSONObject(works.airos.summit.browser.PrivacyNative.siteChoices(tab.url, tab.kind)) }
  val everywhere = own.optBoolean("httpsOnlyEverywhere")
  FingerprintingSiteSwitch(browser, tab, onChanged = {})
  SiteSwitch("Remove tracking parameters from links", null, !own.optBoolean("linkTrackingKept")) {
    onChange("link-tracking", if (it) -1 else 0)
  }
  SiteSwitch("Block scripts", "The site's pages run no JavaScript; some may not work.", own.optBoolean("scriptsOff")) {
    onChange("javascript", if (it) 0 else -1)
  }
  // Hardened mode (#519, as Linux's shield): on or off here, back to Settings' choice where that is what was asked for.
  val hardened = browser.hardened
  if (hardened.applies(tab)) {
    val defaultOn = choices.optBoolean("hardenedDefault")
    val hint = if (choices.optBoolean("unfamiliar")) "This site is unfamiliar. Turn off hardened mode to trust it."
      else "Limits scripts, graphics and fonts. Some sites may not work."
    SiteSwitch("Hardened mode", hint, choices.optBoolean("hardenedOn")) {
      onChange("hardened", if (it == defaultOn) -1 else if (it) 1 else 0)
    }
  }
  val httpsState = when {
    own.optBoolean("httpAllowed") && tab.tor -> "Not secure: http allowed for this site until the Tor tabs close."
    own.optBoolean("httpAllowed") && tab.kind != 0 -> "Not secure: http allowed for this site until the private tabs close."
    own.optBoolean("httpAllowed") -> "Not secure: http allowed for this site until Summit closes."
    tab.url.startsWith("https://") -> "This page came over a secure connection (HTTPS)."
    else -> "Not secure: this page came over http."
  }
  // Tor tabs load over https whatever is chosen here.
  if (tab.tor) SiteSwitch("Only HTTPS", "$httpsState Always on in Tor tabs.", !own.optBoolean("httpAllowed")) {}
  else SiteSwitch("Only HTTPS", httpsState, own.optBoolean("httpsOnly") && !own.optBoolean("httpAllowed")) {
    // Back to Settings' choice where that is what was asked for.
    onChange("https-only", if (it) (if (everywhere) -1 else 1) else (if (everywhere) 0 else -1))
  }
  SiteSwitch("Stay signed in", "Keep its cookies when Summit clears data as it quits.", own.optBoolean("keepSignedIn")) {
    onChange("forget-on-close", if (it) 0 else -1)
  }
  TextButton(onClick = onForget) { Text("Forget This Site…", color = MaterialTheme.colorScheme.error) }
}

@Composable
private fun SiteSwitch(label: String, detail: String?, checked: Boolean, onChange: (Boolean) -> Unit) {
  Row(Modifier.fillMaxWidth().clickable { onChange(!checked) }.padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f).padding(end = 12.dp)) {
      Text(label)
      if (detail != null) Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Switch(checked = checked, onCheckedChange = onChange)
  }
}

private fun org.json.JSONArray.strings(): List<String> = (0 until length()).map { getString(it) }

@Composable
private fun Note(text: String) {
  Text(text, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(vertical = 4.dp).width(480.dp))
}
