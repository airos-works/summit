package works.airos.summit.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextField
import androidx.compose.material3.TextFieldDefaults
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser

private val wordBreak = Regex("\\s+")

internal enum class SettingsPage(val title: String, val icon: ImageVector, val accent: Accent, val keywords: String) {
  Sync("Sync", SummitIcons.Sync, Accent.Blue, "pair devices"),
  SignIns("Saved sign-ins", SummitIcons.Key, Accent.Teal, "passwords passkeys autofill"),
  Tabs("Tabs and appearance", SummitIcons.Layers, Accent.Violet, "vertical bookmarks bar reopen restore start recent memory saver unload reduce motion archive archived close unused old already open switch duplicate energy saver battery power dark pages night websites smallest minimum text font size reader sepia article pull down reload refresh"),
  Links("Links", SummitIcons.Link, Accent.Teal, "rules routing open in container private tab other apps rewrite redirect host site test"),
  Search("Search engine and home page", SummitIcons.Search, Accent.Blue, "url default private own custom add keyword opensearch never suggest suggestions hide site open tab first address field bangs kagi ai chatgpt"),
  Downloads("Downloads", SummitIcons.Download, Accent.Teal, "record where downloads came from origin files"),
  Media("Autoplay and video", SummitIcons.Audio, Accent.Amber, "media sound video block audio autoplay picture in picture pip floating"),
  Changes("Since Last Visit", SummitIcons.History, Accent.Rose, "track changes pages watch notify price monitor"),
  Blocking("Trackers and ads", SummitIcons.Shield, Accent.Teal, "privacy blocking filter lists cookies notices social chat embeds pop-ups web fonts"),
  Privacy("Tracking protection", SummitIcons.ShieldOutline, Accent.Blue, "privacy cross-site global sell share tracking links redirects bounce preload report"),
  History("History and data", SummitIcons.History, Accent.Rose, "privacy clear delete quit cookies cache downloads browsing data containers own history"),
  Permissions("Site permissions", SummitIcons.Settings, Accent.Amber, "privacy camera microphone location notifications block requests defaults mute muted sites sound autoplay"),
  Security("Security", SummitIcons.Lock, Accent.Violet, "safe browsing malicious updates certificates private lock space spaces screenshots https secure connections"),
  Fingerprinting("Fingerprinting and language", SummitIcons.Translate, Accent.Blue, "privacy translation translate VPN time zone blend in hardened mode"),
  Network("Network", SummitIcons.Desktop, Accent.Blue, "secure DNS proxy WebRTC IP address"),
  Tor("Tor", SummitIcons.Onion, Accent.Violet, "bridges onion"),
  Connections("Summit’s own connections", SummitIcons.Update, Accent.Teal, "privacy requests updates"),
  Developer("Developer", SummitIcons.Extension, Accent.Amber, "extensions unsigned mode");

  fun matches(query: String): Boolean = matchesSettings(query, "$title $keywords")
}

private fun matchesSettings(query: String, text: String): Boolean {
  if (query.isBlank()) return true
  return query.trim().split(wordBreak).all { text.contains(it, ignoreCase = true) }
}

@Composable
internal fun SettingsHome(browser: Browser, query: String, onQuery: (String) -> Unit, current: SettingsPage?, open: (SettingsPage) -> Unit) {
  val private = browser.selected?.private == true || browser.showingPrivate
  val groups = listOf(
    "Account" to if (private) emptyList() else listOf(SettingsPage.Sync, SettingsPage.SignIns),
    "Browsing" to listOf(SettingsPage.Tabs, SettingsPage.Links, SettingsPage.Search, SettingsPage.Downloads, SettingsPage.Media, SettingsPage.Changes),
    "Privacy and security" to listOf(SettingsPage.Blocking, SettingsPage.Privacy, SettingsPage.History,
      SettingsPage.Permissions, SettingsPage.Security, SettingsPage.Fingerprinting),
    "Advanced" to listOfNotNull(SettingsPage.Network, SettingsPage.Tor.takeIf { browser.torAvailable },
      SettingsPage.Connections, SettingsPage.Developer),
  )
  TextField(query, onValueChange = onQuery, singleLine = true, placeholder = { Text("Search settings") },
    leadingIcon = { Icon(SummitIcons.Search, null) },
    trailingIcon = if (query.isNotEmpty()) {
      { IconButton(onClick = { onQuery("") }) { Icon(SummitIcons.Close, "Clear search") } }
    } else null,
    shape = RoundedCornerShape(18.dp), modifier = Modifier.fillMaxWidth(),
    colors = TextFieldDefaults.colors(focusedIndicatorColor = Color.Transparent, unfocusedIndicatorColor = Color.Transparent,
      focusedContainerColor = MaterialTheme.colorScheme.surfaceContainerHigh,
      unfocusedContainerColor = MaterialTheme.colorScheme.surfaceContainerHigh))
  var found = false
  for ((title, pages) in groups) {
    val matches = pages.filter { it.matches(query) }
    val profile = title == "Account" && matchesSettings(query, "profiles manage create switch")
    if (!profile && matches.isEmpty()) continue
    found = true
    Text(title, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
      modifier = Modifier.padding(start = 6.dp, top = 20.dp, bottom = 8.dp).semantics { heading() })
    Surface(shape = RoundedCornerShape(20.dp), color = MaterialTheme.colorScheme.surfaceContainer,
      modifier = Modifier.fillMaxWidth()) {
      Column {
        if (profile) ProfileSettings(browser)
        for ((index, page) in matches.withIndex()) {
          if (index > 0 || profile) HorizontalDivider(Modifier.padding(start = 64.dp))
          val active = page == current
          Row(Modifier.fillMaxWidth().heightIn(min = 60.dp)
            .background(if (active) MaterialTheme.colorScheme.secondaryContainer else Color.Transparent)
            .semantics { selected = active }.clickable(role = Role.Button) { open(page) }
            .padding(horizontal = 14.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            PanelIcon(page.icon, page.accent)
            Column(Modifier.weight(1f).padding(horizontal = 12.dp)) {
              Text(page.title, style = MaterialTheme.typography.bodyLarge)
              val detail = when (page) {
                SettingsPage.Network -> "Proxy, Secure DNS, WebRTC"
                SettingsPage.Links -> "Where links open, site rewrites"
                SettingsPage.Security -> "HTTPS, private tab lock, certificates"
                SettingsPage.Privacy -> "Links, redirects, privacy report"
                SettingsPage.Fingerprinting -> "Translation, VPN time zone, hardened mode"
                else -> null
              }
              if (detail != null) Text(detail, style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            Icon(SummitIcons.ChevronRight, null, Modifier.size(20.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
          }
        }
      }
    }
  }
  if (!found) Text("No matching settings", modifier = Modifier.padding(16.dp), color = MaterialTheme.colorScheme.onSurfaceVariant)
}
