package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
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
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import works.airos.summit.browser.Browser
import works.airos.summit.browser.PermissionsNative
import works.airos.summit.browser.PrivacyReport
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

// The privacy statistics' card on a new tab and the Privacy Report (#342), with air/OS's words; Settings › Privacy's
// preloading switch (#416).

private fun plural(count: Long, one: String, many: String) = if (count == 1L) "1 $one" else "%,d $many".format(count)

/** On a normal tab's new page: what the protections did in the last 30 days, with the Privacy Report and Hide. */
@Composable
fun PrivacyStatsCard(browser: Browser, tab: Tab?) {
  if (tab == null || tab.private || tab.tor || (tab.url.isNotEmpty() && tab.url != "about:blank")) return
  val context = LocalContext.current
  val stats = remember { PrivacyReport.get(context) }
  val card = remember(stats.changes) { stats.card() }
  if (!card.optBoolean("shown", true)) return
  val totals = card
  Surface(color = MaterialTheme.colorScheme.surfaceVariant, shape = RoundedCornerShape(16.dp),
    modifier = Modifier.fillMaxWidth().padding(16.dp)) {
    Column(Modifier.padding(16.dp)) {
      Row(verticalAlignment = Alignment.CenterVertically) {
        Icon(SummitIcons.Shield, contentDescription = null, tint = MaterialTheme.colorScheme.primary,
          modifier = Modifier.size(28.dp).padding(end = 8.dp))
        val days = totals.optInt("days", 30)
        Text(if (totals.optLong("blocked") > 0)
          "In the last $days days Summit blocked ${plural(totals.optLong("trackers"), "tracker", "trackers")} and " +
            "${plural(totals.optLong("ads"), "ad", "ads")}, saving about ${totals.optString("savedText")}."
        else "Summit blocks trackers and ads as you browse; how many it blocked in the last $days days will show here.",
          style = MaterialTheme.typography.bodyMedium)
      }
      Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
        TextButton(onClick = { stats.setCardShown(false) }) { Text("Hide") }
        TextButton(onClick = { stats.reportShown = true }) { Text("Privacy Report") }
      }
    }
  }
}

/** The Privacy Report, over everything while it is open. */
@Composable
fun PrivacyReportHost(browser: Browser) {
  val context = LocalContext.current
  val stats = remember { PrivacyReport.get(context) }
  if (!stats.reportShown) return
  Dialog(onDismissRequest = { stats.reportShown = false }, properties = DialogProperties(usePlatformDefaultWidth = false)) {
    Surface(Modifier.fillMaxSize()) { PrivacyReportScreen(stats, onDone = { stats.reportShown = false }) }
  }
}

@Composable
private fun PrivacyReportScreen(stats: PrivacyReport, onDone: () -> Unit) {
  val report = remember(stats.changes) { stats.report() }
  val totals = report.getJSONObject("totals")
  val days = report.optInt("days", 30)
  Column(Modifier.fillMaxSize()) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      Text("Privacy Report", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f).padding(12.dp))
      TextButton(onClick = onDone) { Text("Done") }
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
      val first = report.optLong("firstDay")
      val since = if (first > 0 && first > System.currentTimeMillis() / 1000 - (days - 1) * 86400L)
        " Counted since " + java.text.DateFormat.getDateInstance(java.text.DateFormat.MEDIUM).format(java.util.Date(first * 1000)) + "."
      else ""
      Text("What Summit's protections did in the last $days days.$since", color = MaterialTheme.colorScheme.onSurfaceVariant)
      val tiles = buildList {
        add(totals.optString("trackersText") to "Trackers blocked")
        add(totals.optString("adsText") to "Ads blocked")
        add(totals.optString("savedText") to "Data saved (estimate)")
        add(totals.optString("cookiesText") to "Cross-site cookies refused")
        if (totals.optLong("dangerousBlocked") > 0) add(totals.optString("dangerousText") to "Dangerous sites and downloads stopped")
        if (totals.optLong("parametersStripped") > 0) add(totals.optString("parametersText") to "Tracking parameters removed")
        if (totals.optLong("fingerprinting") > 0) add(totals.optString("fingerprintingText") to "Fingerprinting attempts seen")
        add(totals.optString("httpsText") to "Pages upgraded to HTTPS")
      }
      for (row in tiles.chunked(2)) {
        Row(Modifier.fillMaxWidth().padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
          for ((value, label) in row) {
            Surface(color = MaterialTheme.colorScheme.surfaceVariant, shape = RoundedCornerShape(12.dp), modifier = Modifier.weight(1f)) {
              Column(Modifier.padding(12.dp)) {
                Text(value, style = MaterialTheme.typography.titleLarge, fontWeight = FontWeight.Bold)
                Text(label, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
              }
            }
          }
          if (row.size == 1) Column(Modifier.weight(1f)) {}
        }
      }
      val trackers = report.getJSONArray("trackers")
      val sites = report.getJSONArray("sites")
      if (trackers.length() == 0 && sites.length() == 0) {
        Text("Nothing was blocked in the last $days days. Trackers and ads Summit blocks will be listed here.",
          modifier = Modifier.padding(vertical = 16.dp))
      }
      if (trackers.length() > 0) {
        ReportHeading("Most-seen trackers")
        for (i in 0 until trackers.length()) {
          val t = trackers.getJSONObject(i)
          val tag = when {
            t.optLong("trackers") > 0 && t.optLong("ads") > 0 -> "Tracking, ads"
            t.optLong("trackers") > 0 -> "Tracking"
            else -> "Ads"
          }
          ReportRow(t.optString("domain"), "$tag · on ${plural(t.optLong("sites"), "site", "sites")}", "${t.optString("blockedText")} blocked")
        }
        report.optLong("moreTrackers").takeIf { it > 0 }?.let { ReportMore("and ${plural(it, "other", "others")}") }
      }
      if (sites.length() > 0) {
        ReportHeading("Sites with the most trackers")
        for (i in 0 until sites.length()) {
          val s = sites.getJSONObject(i)
          ReportRow(s.optString("site"), plural(s.optLong("trackers"), "tracker", "trackers"), "${s.optString("blockedText")} blocked")
        }
        report.optLong("moreSites").takeIf { it > 0 }?.let { ReportMore("and ${plural(it, "other site", "other sites")}") }
      }
      Text("Summit keeps these counts only on this device, by site name (never page addresses), and not for private or " +
        "Tor tabs. Clear Browsing Data with history removes them for the time range you choose. Trackers and ads are told " +
        "apart by the filter list that blocked them; the data saved is estimated from typical sizes of what was blocked.",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(vertical = 16.dp))
    }
  }
}

@Composable
private fun ReportHeading(text: String) {
  Text(text, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
    modifier = Modifier.padding(top = 16.dp, bottom = 4.dp))
}

@Composable
private fun ReportRow(name: String, detail: String, count: String) {
  Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f)) {
      Text(name)
      Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Text(count, style = MaterialTheme.typography.bodyMedium)
  }
}

@Composable
private fun ReportMore(text: String) {
  Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

@Composable
private fun SettingSwitch(label: String, detail: String, initial: Boolean, onChange: (Boolean) -> Unit) {
  var on by remember { mutableStateOf(initial) }
  Row(Modifier.fillMaxWidth().clickable {
    on = !on
    onChange(on)
  }.padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f).padding(end = 12.dp)) {
      Text(label)
      Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Switch(checked = on, onCheckedChange = {
      on = it
      onChange(it)
    })
  }
}

/** Settings › Privacy: preloading (#416), and the privacy statistics' card and report (#342). */
@Composable
fun PreloadAndReportSettings(browser: Browser) {
  val context = LocalContext.current
  SettingSwitch("Preload pages and connect to sites ahead of time",
    "Pages may fetch what you are likely to open next and look up and connect to sites first. Faster, but those sites " +
      "learn of you before you go there. Always off in private and Tor tabs and with aggressive blocking.",
    remember { PermissionsNative.preloadPages() }) {
    PermissionsNative.setPreloadPages(it)
    SummitCore.save()
  }
  val stats = remember { PrivacyReport.get(context) }
  SettingSwitch("Show privacy statistics on new tabs", "Trackers and ads blocked in the last 30 days, kept on this device only.",
    remember(stats.changes) { stats.card().optBoolean("shown", true) }) {
    stats.setCardShown(it)
    SummitCore.save()
  }
  TextButton(onClick = { stats.reportShown = true }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Privacy Report") }
}
