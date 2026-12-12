package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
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
      contentDescription = if (up) "Shields: $count requests stopped" else "Shields are down",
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
  val protections = remember(tab.url, generation, tab.stoppedRequests) { blocker.protections(tab) }
  val site = choices.optString("site")
  val up = shieldsUp(browser, tab, choices)
  // Private and Tor tabs keep their protections up (#463) and save nothing about the sites they visit: the site's
  // choices are made in normal tabs.
  val forced = tab.private || tab.tor
  var advanced by remember { mutableStateOf(false) }

  // Every change applies from the next load, as on air/OS: the page loads again.
  fun change(permission: String, state: Int) {
    if (blocker.changeShield(tab.url, permission, state)) {
      generation++
      tab.page?.reload()
    }
  }

  ActionSheet(onDismiss) {
    Column(Modifier.heightIn(max = 560.dp).verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 8.dp)) {
      Text(site.ifEmpty { "This page" }, style = MaterialTheme.typography.titleMedium)
      Row(Modifier.fillMaxWidth().padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Text("Shields for this site", modifier = Modifier.weight(1f))
        Switch(checked = up, enabled = !forced && blocker.level() != "off" && site.isNotEmpty(), onCheckedChange = { on ->
          change("shields", if (on) -1 else 0)
        })
      }
      if (forced) Note("Private tabs always block trackers and keep this site's protections up. Choices for the site are made in normal tabs.")
      when {
        !forced && blocker.level() == "off" -> Note("Blocking trackers and ads is off in Settings.")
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
        TextButton(onClick = { change("forget", 0) }) { Text("Forget This Site's Choices") }
      }
      Box(Modifier.fillMaxWidth().padding(top = 4.dp)) {
        TextButton(onClick = onSettings) { Text("Trackers and Ads Settings") }
      }
    }
  }
}

@Composable
private fun Note(text: String) {
  Text(text, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(vertical = 4.dp).width(480.dp))
}
