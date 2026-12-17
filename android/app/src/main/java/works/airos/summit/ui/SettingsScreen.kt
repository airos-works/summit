package works.airos.summit.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import works.airos.summit.browser.AndroidSettings
import works.airos.summit.browser.Browser
import works.airos.summit.browser.UpdateCheck
import works.airos.summit.browser.UserCertificates
import works.airos.summit.core.SummitCore

/** The settings air/OS Mobile's Settings page has; the values are the shared profile's. */
@Composable
fun SettingsScreen(browser: Browser, onDone: () -> Unit) {
  var connections by remember { mutableStateOf(false) }
  if (connections) {
    OwnConnectionsScreen { connections = false }
    return
  }
  var signIns by remember { mutableStateOf(false) }
  if (signIns) {
    SavedSignInsScreen(browser) { signIns = false }
    return
  }
  var sync by remember { mutableStateOf(false) }
  if (sync) {
    SyncScreen(browser) { sync = false }
    return
  }
  var filterLists by remember { mutableStateOf(false) }
  if (filterLists) {
    FilterListsScreen(browser.contentBlocker, onDone = { filterLists = false })
    return
  }
  var sitePermissions by remember { mutableStateOf(false) }
  if (sitePermissions) {
    SitePermissionsScreen(browser, onDone = { sitePermissions = false })
    return
  }
  Column(Modifier.fillMaxSize()) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      Text("Settings", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f).padding(12.dp))
      TextButton(onClick = {
        browser.saveSession()
        browser.selected?.let { browser.applySettings(it) }
        onDone()
      }) { Text("Done") }
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
      ProfileSettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      if (browser.selected?.private != true && browser.selected?.tor != true && !browser.showingPrivate) {
        Row(Modifier.padding(horizontal = 8.dp)) {
          TextButton(onClick = { sync = true }) { Text("Sync") }
          TextButton(onClick = { signIns = true }) { Text("Saved sign-ins") }
        }
        HorizontalDivider(Modifier.padding(vertical = 8.dp))
      }
      Heading("Appearance")
      Toggle("Vertical tabs", "verticalTabs", "Show tabs on the left on tablets and unfolded screens.")
      Toggle("Bookmarks bar", "showBookmarksBar", "Show the Bookmarks Bar folder above the vertical tabs.")
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Heading("Search Engine")
      var engine by remember { mutableStateOf(SummitCore.setting("searchEngine")) }
      for (choice in SummitCore.engines()) {
        Row(Modifier.fillMaxWidth().clickable {
          SummitCore.setSetting("searchEngine", choice.id)
          engine = choice.id
        }.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
          RadioButton(selected = engine == choice.id, onClick = null, modifier = Modifier.padding(8.dp))
          Text(choice.name)
        }
      }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Heading("Home Page")
      var home by remember { mutableStateOf(SummitCore.setting("homeURL")) }
      OutlinedTextField(home, onValueChange = {
        home = it
        SummitCore.setSetting("homeURL", it)
      }, singleLine = true, placeholder = { Text("about:blank") }, modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp))
      TextButton(onClick = {
        browser.selected?.url?.let {
          home = it
          SummitCore.setSetting("homeURL", it)
        }
      }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Use This Page as Home Page") }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Toggle("Reopen tabs at start", "restoreSession")
      Toggle("Cycle through recently used tabs with Ctrl+Tab", "recentTabOrder")
      TrackersAndAds(browser, onFilterLists = { filterLists = true })
      TextButton(onClick = { connections = true }, modifier = Modifier.padding(horizontal = 8.dp)) {
        Text("Summit’s own connections")
      }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Toggle("Prevent cross-site tracking", "preventCrossSiteTracking")
      Toggle("Tell websites not to sell or share my data", "globalPrivacyControl",
        "Global Privacy Control, for the pages loaded from now on. Always on in private and Tor tabs.")
      Toggle("Secure connections first (HTTPS)", "httpsFirst")
      // #529: HTTPS-Only, link tracking protection and bounce tracking (PrivacySettings.kt).
      HttpsOnlySetting(browser)
      LinkPrivacySettings(browser)
      // #416 preloading, #342 privacy statistics (PrivacyReportScreen.kt).
      PreloadAndReportSettings(browser)
      Toggle("Reduce motion", "reduceMotion")
      Toggle("Unload tabs when memory is low", "unloadWhenMemoryIsLow")
      Toggle("Record where downloads came from", "recordDownloadOrigin",
        "Apps that list your Downloads can show the address of each file (never for private tabs).")
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      SinceLastVisitSettings()
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      TextButton(onClick = { sitePermissions = true }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Site Permissions") }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      HistoryAndDataSettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      SecuritySettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      ProxySettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      SecureDnsSettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      FingerprintingSettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      WebRTCSettings(browser)
      HardenedSettings(browser)
      if (browser.torAvailable) {
        HorizontalDivider(Modifier.padding(vertical = 8.dp))
        TorSettings(browser)
      }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Heading("Autoplay")
      var autoplay by remember { mutableStateOf(SummitCore.setting("autoplay")) }
      for ((id, label) in listOf("allow" to "Allow", "block-audio" to "Block audio", "block" to "Block all")) {
        Row(Modifier.fillMaxWidth().clickable {
          SummitCore.setSetting("autoplay", id)
          autoplay = id
        }.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
          RadioButton(selected = autoplay == id, onClick = null, modifier = Modifier.padding(8.dp))
          Text(label)
        }
      }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      // The same switch as air/OS's Preferences › Developer (#443).
      Heading("Developer")
      Toggle("Extension developer mode", "extensionDeveloperMode",
        "Lets you add extensions that neither the Chrome Web Store nor Mozilla signed (a folder, a ZIP file, a package " +
          "you were sent). Such a package can claim another extension's identity: turn this on only for your own.")
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Text(
        "Summit keeps up to ${browser.maxLivePages} pages loaded on this device; other tabs keep their place " +
          "and load again when you go back to them.",
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(16.dp),
      )
    }
  }
}

@Composable
private fun WebRTCSettings(browser: Browser) {
  Heading("WebRTC may use")
  var policy by remember { mutableStateOf(SummitCore.setting("webrtcIPPolicy")) }
  val controller = browser.extensions.webRTCController
  val detail = if (controller.isEmpty())
    "Choose which addresses sites and other callers can see on new calls. A manual proxy requires relays."
  else
    "$controller controls this setting in normal tabs. Your choice applies when the extension stops controlling it."
  Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp))
  Column(Modifier.selectableGroup()) {
    for ((id, label) in listOf(
      "default" to "Every network connection",
      "default_public_and_private_interfaces" to "The main connection (recommended)",
      "default_public_interface_only" to "Only the public address",
      "disable_non_proxied_udp" to "Only through relay servers",
    )) {
      Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).selectable(selected = policy == id, role = Role.RadioButton) {
        if (policy != id && SummitCore.setSetting("webrtcIPPolicy", id)) {
          policy = id
          browser.extensions.updateWebRTCPolicy()
          SummitCore.save()
        }
      }.padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
        RadioButton(selected = policy == id, onClick = null, modifier = Modifier.padding(end = 12.dp))
        Text(label)
      }
    }
  }
}

@Composable
private fun SinceLastVisitChoices(title: String, key: String, choices: List<Pair<String, String>>, active: Boolean, chosen: (String) -> Unit = {}) {
  Text(title, style = MaterialTheme.typography.labelLarge, modifier = Modifier.padding(start = 16.dp, top = 8.dp))
  var value by remember { mutableStateOf(SummitCore.setting(key)) }
  Column(Modifier.selectableGroup()) {
    for ((id, label) in choices) {
      Row(Modifier.fillMaxWidth().heightIn(min = 40.dp).selectable(selected = value == id, enabled = active, role = Role.RadioButton) {
        if (value != id && SummitCore.setSetting(key, id)) {
          value = id
          SummitCore.save()
          chosen(id)
        }
      }.padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
        RadioButton(selected = value == id, onClick = null, enabled = active, modifier = Modifier.padding(end = 12.dp))
        Text(label)
      }
    }
  }
}

/** Preferences › Since Last Visit on air/OS (docs/since-last-visit.md): the same choices. */
@Composable
private fun SinceLastVisitSettings() {
  Heading("Since Last Visit")
  Text("When you come back to a page, what is new or changed since you last read it is marked, and a counter at " +
    "the bottom steps through it. Not in private or Tor tabs.",
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp))
  var enabled by remember { mutableStateOf(SummitCore.flag("sinceLastVisit")) }
  Row(Modifier.fillMaxWidth().clickable {
    enabled = !enabled
    SummitCore.setSetting("sinceLastVisit", enabled.toString())
    SummitCore.save()
  }.padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
    Text("Show what changed since my last visit", modifier = Modifier.weight(1f).padding(end = 12.dp))
    Switch(checked = enabled, onCheckedChange = {
      enabled = it
      SummitCore.setSetting("sinceLastVisit", it.toString())
      SummitCore.save()
    })
  }
  SinceLastVisitChoices("Show changes", "sinceLastVisitStyle", listOf(
    "tint" to "Tint new text and mark it beside the scroll bar",
    "marks" to "Only mark it beside the scroll bar",
    "count" to "Only show the counter",
  ), enabled)
  SinceLastVisitChoices("A new visit after", "sinceLastVisitGap",
    listOf(5 to "5 minutes", 30 to "30 minutes", 120 to "2 hours", 720 to "12 hours", 1440 to "1 day").map { it.first.toString() to it.second },
    enabled)
  SinceLastVisitChoices("Remember pages for", "sinceLastVisitKeep",
    listOf(7 to "1 week", 30 to "1 month", 90 to "3 months", 365 to "1 year").map { it.first.toString() to it.second },
    true) { works.airos.summit.browser.SinceLastVisit.prune(it.toInt()) }
  // The sites where it is off, set from the counter's ⋯ menu.
  var offSites by remember {
    mutableStateOf(try {
      val list = org.json.JSONArray(SummitCore.setting("sinceLastVisitOffSites"))
      List(list.length()) { list.optString(it) }
    } catch (e: org.json.JSONException) { emptyList() })
  }
  if (offSites.isNotEmpty()) {
    Text("Off for these sites (and their subdomains)", style = MaterialTheme.typography.labelLarge,
      modifier = Modifier.padding(start = 16.dp, top = 8.dp))
    for (site in offSites) {
      Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(site, modifier = Modifier.weight(1f))
        TextButton(onClick = {
          SummitCore.setSetting("sinceLastVisitAllowSite", site)
          SummitCore.save()
          offSites = offSites - site
        }) { Text("Turn On") }
      }
    }
  }
  var remembered by remember { mutableStateOf("") }
  var confirm by remember { mutableStateOf(false) }
  LaunchedEffect(Unit) {
    works.airos.summit.browser.SinceLastVisit.count { pages ->
      android.os.Handler(android.os.Looper.getMainLooper()).post {
        remembered = "$pages ${if (pages == 1L) "page" else "pages"} remembered, as fingerprints of their paragraphs, never the text. " +
          "They are also forgotten with history and with cookies and site data."
      }
    }
  }
  if (remembered.isNotEmpty()) {
    Text(remembered, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
      modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  }
  if (confirm) {
    Row(Modifier.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      Text("Forget every remembered page?", modifier = Modifier.weight(1f).padding(start = 8.dp))
      TextButton(onClick = { confirm = false }) { Text("Cancel") }
      TextButton(onClick = {
        confirm = false
        works.airos.summit.browser.SinceLastVisit.forgetAll {
          android.os.Handler(android.os.Looper.getMainLooper()).post { remembered = "Remembered pages forgotten." }
        }
      }) { Text("Forget") }
    }
  } else {
    TextButton(onClick = { confirm = true }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Forget Remembered Pages…") }
  }
}

@Composable
private fun Heading(text: String) {
  Text(text, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
    modifier = Modifier.padding(start = 16.dp, top = 12.dp, bottom = 4.dp))
}

@Composable
private fun Toggle(label: String, key: String, detail: String? = null) {
  var on by remember { mutableStateOf(SummitCore.flag(key)) }
  Row(Modifier.fillMaxWidth().clickable {
    on = !on
    SummitCore.setSetting(key, on.toString())
  }.padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f).padding(end = 12.dp)) {
      Text(label)
      if (detail != null) Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Switch(checked = on, onCheckedChange = {
      on = it
      SummitCore.setSetting(key, it.toString())
    })
  }
}

/** Preferences › Privacy › Trackers and ads on air/OS (#318, #320, #337): the same choices, the same lists. */
@Composable
private fun TrackersAndAds(browser: Browser, onFilterLists: () -> Unit) {
  val blocker = browser.contentBlocker
  Heading("Trackers and Ads")
  var level by remember { mutableStateOf(blocker.level()) }
  for ((id, label, detail) in listOf(
    Triple("off", "Off", "Nothing is blocked."),
    Triple("standard", "Standard", "Other sites' trackers and ads are blocked; a site's own content is not."),
    Triple("aggressive", "Aggressive", "A site's own trackers and ads are blocked too; some sites may break."),
  )) {
    Row(Modifier.fillMaxWidth().clickable {
      blocker.setLevel(id)
      level = id
    }.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      RadioButton(selected = level == id, onClick = null, modifier = Modifier.padding(8.dp))
      Column {
        Text(label)
        Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
      }
    }
  }
  for ((name, label) in listOf(
    "cookie-notices" to "Hide cookie notices",
    "social" to "Hide social media buttons and sign-in prompts",
    "notices" to "Hide newsletter and open-in-app pop-ups",
    "chat" to "Hide chat widgets",
    // Click to load (#469): placeholders in place of YouTube, Vimeo, X, Facebook, Instagram and TikTok embeds.
    "embeds" to "Click to load embedded videos and posts",
  )) {
    var on by remember { mutableStateOf(blocker.switchOn(name)) }
    Row(Modifier.fillMaxWidth().clickable {
      on = !on
      blocker.setSwitch(name, on)
    }.padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
      Text(label, modifier = Modifier.weight(1f).padding(end = 12.dp))
      Switch(checked = on, onCheckedChange = {
        on = it
        blocker.setSwitch(name, it)
      })
    }
  }
  // What the blocker is doing: rules in use, the last check, a download or compile under way.
  var status by remember { mutableStateOf(blocker.status()) }
  LaunchedEffect(Unit) {
    while (true) {
      status = blocker.status()
      kotlinx.coroutines.delay(1000)
    }
  }
  val rules = status.optLong("networkRules") + status.optLong("hidingRules")
  val checked = status.optLong("lastCheck")
  val line = listOfNotNull(
    if (status.optBoolean("active")) "%,d rules in use".format(rules) else if (level == "off") null else "No lists in use yet",
    if (checked > 0) "lists checked " + java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.MEDIUM, java.text.DateFormat.SHORT)
      .format(java.util.Date(checked * 1000)) else null,
    status.optString("activity").ifEmpty { null },
  ).joinToString(" · ")
  if (line.isNotEmpty()) Text(line, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  status.optString("error").takeIf { it.isNotEmpty() }?.let {
    Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error, modifier = Modifier.padding(horizontal = 16.dp))
  }
  Row(Modifier.padding(horizontal = 8.dp)) {
    TextButton(onClick = onFilterLists) { Text("Filter Lists…") }
    TextButton(onClick = { blocker.updateNow() }) { Text("Update Now") }
  }
  // Sites with shields of their own (the shield's panel), with Remove.
  var sites by remember { mutableStateOf(org.json.JSONArray(SummitCore.shieldSites()).let { a -> (0 until a.length()).map { a.getString(it) } }) }
  if (sites.isNotEmpty()) {
    Text("Sites with their own choices", style = MaterialTheme.typography.labelLarge, modifier = Modifier.padding(start = 16.dp, top = 8.dp))
    for (site in sites) {
      Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(site, modifier = Modifier.weight(1f))
        TextButton(onClick = {
          blocker.changeShield("https://$site/", "forget", 0)
          sites = sites - site
        }) { Text("Remove") }
      }
    }
  }
}

/** Filter Lists… (#320): the catalogue with a switch each, lists added by address, and My filters. */
@Composable
private fun FilterListsScreen(blocker: works.airos.summit.browser.ContentBlocker, onDone: () -> Unit) {
  var lists by remember { mutableStateOf(blocker.lists()) }
  LaunchedEffect(Unit) {
    while (true) {
      kotlinx.coroutines.delay(2000)
      lists = blocker.lists()
    }
  }
  Column(Modifier.fillMaxSize()) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      Text("Filter Lists", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f).padding(12.dp))
      TextButton(onClick = onDone) { Text("Done") }
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
      for ((category, inCategory) in lists.groupBy { it.category }) {
        Heading(category)
        for (list in inCategory) {
          Row(Modifier.fillMaxWidth().clickable {
            blocker.setListEnabled(list.name, !list.enabled)
            lists = blocker.lists()
          }.padding(horizontal = 16.dp, vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
              Text(list.title.ifEmpty { list.name })
              val detail = listOfNotNull(
                if (list.rules > 0) "%,d rules".format(list.rules) else null,
                list.version.ifEmpty { null },
                when (list.source) { "built-in" -> "built in"; "none" -> "not downloaded yet"; else -> null },
              ).joinToString(" · ")
              if (detail.isNotEmpty()) Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
              if (list.error.isNotEmpty()) Text(list.error, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
            if (list.custom) TextButton(onClick = {
              blocker.removeList(list.name)
              lists = blocker.lists()
            }) { Text("Remove") }
            Switch(checked = list.enabled, onCheckedChange = {
              blocker.setListEnabled(list.name, it)
              lists = blocker.lists()
            })
          }
        }
      }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Heading("Add a List")
      var address by remember { mutableStateOf("") }
      var addError by remember { mutableStateOf("") }
      OutlinedTextField(address, onValueChange = { address = it; addError = "" }, singleLine = true,
        placeholder = { Text("https://example.com/list.txt") }, modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp))
      if (addError.isNotEmpty()) Text(addError, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall,
        modifier = Modifier.padding(horizontal = 16.dp))
      TextButton(onClick = {
        addError = blocker.addList(address)
        if (addError.isEmpty()) address = ""
        lists = blocker.lists()
      }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Add") }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Heading("My Filters")
      var filters by remember { mutableStateOf(blocker.myFilters()) }
      val problems = remember(filters) { blocker.problems(filters) }
      OutlinedTextField(filters, onValueChange = { filters = it }, minLines = 4,
        placeholder = { Text("||ads.example.com^\nexample.com##.banner") },
        modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp))
      for ((line, reason) in problems.take(10)) {
        Text("Line $line: $reason", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error,
          modifier = Modifier.padding(horizontal = 16.dp))
      }
      TextButton(onClick = { blocker.setMyFilters(filters) }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Apply My Filters") }
      Text(
        "The lists are those of uBlock Origin and Brave (EasyList, EasyPrivacy, uBlock Origin's lists, Brave's list of cloaked " +
          "trackers), under their own licences (GPL-3.0, CC BY-SA 3.0, MPL-2.0).",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(16.dp),
      )
    }
  }
}

/** Settings › Tor (#357, air/OS's Preferences › Privacy › Tor): bridges, onion addresses, tor's state. */
@Composable
private fun TorSettings(browser: Browser) {
  Heading("Tor")
  var settings by remember { mutableStateOf(org.json.JSONObject(browser.torSettings)) }
  fun change(key: String, value: Any) {
    browser.torSettings = org.json.JSONObject(settings.toString()).put(key, value).toString()
    settings = org.json.JSONObject(browser.torSettings)
  }
  val state = browser.torState
  val stateText = when (state.phase) {
    "ready" -> "Connected" + if (state.connection.isNotEmpty()) " through ${state.connection}" else ""
    "connecting", "starting" -> "Connecting… ${state.progress}%" + if (state.summary.isNotEmpty()) " (${state.summary})" else ""
    "failed" -> state.error.lineSequence().firstOrNull().orEmpty().ifEmpty { "tor could not connect" }
    else -> "Not running: tor starts with the first Tor tab"
  }
  Text(stateText, style = MaterialTheme.typography.bodySmall, color = if (state.phase == "failed") MaterialTheme.colorScheme.error
    else MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  Text("Bridges", style = MaterialTheme.typography.labelLarge, modifier = Modifier.padding(start = 16.dp, top = 8.dp))
  val choices = remember {
    org.json.JSONArray(works.airos.summit.browser.TorNative.bridgeChoices()).let { a ->
      (0 until a.length()).map { a.getJSONObject(it).let { c -> c.getString("id") to c.getString("label") } }
    }
  }
  val bridges = settings.optString("bridges", "none")
  for ((id, label) in choices) {
    Row(Modifier.fillMaxWidth().clickable { change("bridges", id) }.padding(horizontal = 8.dp),
      verticalAlignment = Alignment.CenterVertically) {
      RadioButton(selected = bridges == id, onClick = null, modifier = Modifier.padding(8.dp))
      Text(label)
    }
  }
  if (bridges == "custom") {
    var lines by remember { mutableStateOf(settings.optString("customBridges")) }
    val check = remember(lines) { org.json.JSONObject(works.airos.summit.browser.TorNative.checkBridges(lines)) }
    OutlinedTextField(lines, onValueChange = { lines = it },
      label = { Text("Bridge lines from bridges.torproject.org") },
      modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp), minLines = 3)
    val errors = check.optJSONArray("errors")
    val summary = if (errors != null && errors.length() > 0) errors.getString(0)
      else "${check.optInt("count")} bridges"
    Text(summary, style = MaterialTheme.typography.bodySmall,
      color = if (errors != null && errors.length() > 0) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant,
      modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
    TextButton(onClick = { change("customBridges", lines) }, enabled = lines != settings.optString("customBridges"),
      modifier = Modifier.padding(horizontal = 8.dp)) { Text("Use These Bridges") }
  }
  val automatic = settings.optBoolean("openOnionAutomatically")
  Row(Modifier.fillMaxWidth().clickable { change("openOnionAutomatically", !automatic) }
    .padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
    Text("Open sites' .onion addresses automatically in Tor tabs", modifier = Modifier.weight(1f).padding(end = 12.dp))
    Switch(checked = automatic, onCheckedChange = { change("openOnionAutomatically", it) })
  }
  Text(
    "Tor tabs hide the sites you visit from your network and your address from the sites. Summit is not Tor " +
      "Browser: it is easier to fingerprint. If you need strong anonymity, use Tor Browser.",
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
  )
}

/** A switch for one of Summit for Android's own settings (AndroidSettings). */
@Composable
private fun AndroidToggle(label: String, key: String, detail: String? = null, default: Boolean = false,
  enabled: Boolean = true, onChange: (Boolean) -> Unit = {}) {
  val context = LocalContext.current
  var on by remember { mutableStateOf(AndroidSettings.flag(context, key, default)) }
  fun set(value: Boolean) {
    on = value
    AndroidSettings.setFlag(context, key, value)
    onChange(value)
  }
  Row(Modifier.fillMaxWidth().clickable(enabled = enabled) { set(!on) }.padding(horizontal = 16.dp, vertical = 6.dp),
    verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f).padding(end = 12.dp)) {
      Text(label)
      if (detail != null) Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Switch(checked = on && enabled, onCheckedChange = { set(it) }, enabled = enabled)
  }
}

/**
 * Settings › Proxy (#484), as air/OS's and Linux's: the network's proxy (Android's Wi-Fi settings), none, or manual
 * HTTP, HTTPS and SOCKS 5 servers with exceptions. An extension's proxy.settings takes precedence. Tor tabs keep Tor.
 */
@Composable
private fun ProxySettings(browser: Browser) {
  Heading("Proxy")
  val saved = remember { org.json.JSONObject(SummitCore.proxySettings()) }
  var mode by remember { mutableStateOf(saved.optString("mode", "system")) }
  var http by remember { mutableStateOf(saved.optString("http")) }
  var https by remember { mutableStateOf(saved.optString("https")) }
  var socks by remember { mutableStateOf(saved.optString("socks")) }
  var bypass by remember { mutableStateOf(saved.optString("bypass")) }
  var message by remember { mutableStateOf("") }
  fun apply() {
    val error = SummitCore.setProxySettings(org.json.JSONObject().put("mode", mode).put("http", http).put("https", https)
      .put("socks", socks).put("bypass", bypass).toString())
    message = error.ifEmpty { if (mode == "manual") "Applied." else "" }
    if (error.isEmpty()) {
      SummitCore.save()
      browser.extensions.reapplyProxy()
    }
  }
  for ((id, label) in listOf("system" to "The network's proxy (Android's Wi-Fi settings)", "none" to "No proxy",
    "manual" to "Manual")) {
    Row(Modifier.fillMaxWidth().clickable {
      mode = id
      apply()
    }.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      RadioButton(selected = mode == id, onClick = null, modifier = Modifier.padding(8.dp))
      Text(label)
    }
  }
  if (mode == "manual") {
    for ((label, value, set) in listOf<Triple<String, String, (String) -> Unit>>(
      Triple("HTTP proxy (host:port)", http) { http = it },
      Triple("HTTPS proxy (host:port)", https) { https = it },
      Triple("SOCKS 5 proxy (host:port)", socks) { socks = it },
      Triple("No proxy for", bypass) { bypass = it },
    )) {
      OutlinedTextField(value, onValueChange = set, singleLine = true, label = { Text(label) },
        modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 2.dp))
    }
    TextButton(onClick = { apply() }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Apply") }
  }
  if (message.isNotEmpty()) Text(message, style = MaterialTheme.typography.bodySmall,
    color = if (message == "Applied.") MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.error,
    modifier = Modifier.padding(horizontal = 16.dp))
  Text("An extension that sets a proxy takes precedence. Tor tabs always use Tor.", style = MaterialTheme.typography.bodySmall,
    color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
}

/**
 * Settings › Secure DNS (#484), as air/OS's and Linux's: off, Automatic (DNS over HTTPS when the network's name server
 * offers it, else and on failure the network's), a provider (always, no fallback) or a custom DoH address.
 */
@Composable
private fun SecureDnsSettings(browser: Browser) {
  Heading("Secure DNS")
  var saved by remember { mutableStateOf(org.json.JSONObject(SummitCore.secureDnsSettings(browser.extensions.nameServers()))) }
  var mode by remember { mutableStateOf(saved.optString("mode", "automatic")) }
  var provider by remember { mutableStateOf(saved.optString("provider", "cloudflare")) }
  var nextDns by remember { mutableStateOf(saved.optString("nextDNSId")) }
  var custom by remember { mutableStateOf(saved.optString("customURL")) }
  var message by remember { mutableStateOf("") }
  fun apply() {
    val error = SummitCore.setSecureDnsSettings(org.json.JSONObject().put("mode", mode).put("provider", provider)
      .put("nextDNSId", nextDns).put("customURL", custom).toString())
    message = error
    if (error.isEmpty()) {
      SummitCore.save()
      browser.extensions.reapplyNetwork()
      saved = org.json.JSONObject(SummitCore.secureDnsSettings(browser.extensions.nameServers()))
    }
  }
  val choices = mutableListOf(Triple("off", "", "Off"), Triple("automatic", "", "Automatic"))
  val providers = saved.optJSONArray("providers") ?: org.json.JSONArray()
  for (index in 0 until providers.length()) {
    val item = providers.getJSONObject(index)
    choices.add(Triple("provider", item.optString("id"), item.optString("name")))
  }
  choices.add(Triple("custom", "", "Custom"))
  for ((id, providerId, label) in choices) {
    val selected = mode == id && (id != "provider" || provider == providerId)
    Row(Modifier.fillMaxWidth().clickable {
      mode = id
      if (providerId.isNotEmpty()) provider = providerId
      // NextDNS and Custom wait for their field.
      if (!(id == "provider" && providerId == "nextdns" && nextDns.isBlank()) && !(id == "custom" && custom.isBlank())) apply()
    }.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      RadioButton(selected = selected, onClick = null, modifier = Modifier.padding(8.dp))
      Text(label)
    }
  }
  if ((mode == "provider" && provider == "nextdns") || mode == "custom") {
    val nextDnsField = mode == "provider"
    OutlinedTextField(if (nextDnsField) nextDns else custom, onValueChange = { if (nextDnsField) nextDns = it else custom = it },
      singleLine = true, label = { Text(if (nextDnsField) "NextDNS configuration ID" else "DNS over HTTPS address (https://…)") },
      modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 2.dp))
    TextButton(onClick = { apply() }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Apply") }
  }
  if (message.isNotEmpty()) Text(message, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error,
    modifier = Modifier.padding(horizontal = 16.dp))
  Text("In use: " + saved.optString("inUse"), style = MaterialTheme.typography.bodySmall,
    color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  Text("A provider is always used, and a page it cannot look up does not load. Tor tabs never use it: Tor looks their " +
    "names up.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
}

/** The services this Android build contacts independently of an open site (#417). */
@Composable
private fun OwnConnectionsScreen(onDone: () -> Unit) {
  BackHandler(onBack = onDone)
  Column(Modifier.fillMaxSize()) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      Text("Summit’s own connections", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f).padding(12.dp))
      TextButton(onClick = onDone) { Text("Done") }
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
      if (UpdateCheck.supported(LocalContext.current))
        Connection("Summit updates", "Summit checks github.com for a signed release once a day while the app is open. " +
          "Turn this off in Security › Check for updates. Downloading a build takes a separate tap.")
      Connection("Extension updates", "Once a day Summit sends each enabled store extension’s ID to clients2.google.com " +
        "or addons.mozilla.org and compares versions on this device. In Extensions, tap the extension and turn off Update automatically.")
      Connection("Filter lists", "Summit gets signed lists from github.com on each list’s schedule. Publishers supply custom " +
        "lists, lists without a hosted copy and fallback downloads. Choose Off under Trackers and Ads or change Filter Lists.")
      Connection("Link privacy lists", "Summit refreshes these rules weekly from github.com, with raw.githubusercontent.com " +
        "as a fallback. There’s no separate download switch.")
      Connection("Translation models", "When you approve a language download, Summit gets the files from " +
        "firefox-settings-attachments.cdn.mozilla.net. Translation runs on this device.")
      Connection("Sync", "If you connect a vault, Summit checks the storage provider you chose for encrypted changes. " +
        "Disconnect the vault in Sync to stop.")
      Connection("VPN time zone", "When Match VPN time zone is on, Summit asks vpn-api.proton.me for the VPN exit location " +
        "through the VPN. Turn it off under fingerprinting protection.")
      Connection("Secure DNS", "The provider you select looks up site names. Choose Off in Secure DNS to use system DNS.")
      Connection("Tor", "Summit connects to the Tor network when you open a Tor tab. Close all Tor tabs to stop.")
      Connection("Preloading", "Pages can ask Summit to contact sites ahead of time. Turn off Preload pages and connect to sites ahead of time.")
    }
  }
}

@Composable
private fun Connection(name: String, description: String) {
  Text(name, style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 12.dp))
  Text(description, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(top = 4.dp, bottom = 12.dp))
  HorizontalDivider()
}

/** Private tabs' lock and screenshots (#479), and the certificate authorities pages trust (#480). */
@Composable
private fun SecuritySettings(browser: Browser) {
  val context = LocalContext.current
  Heading("Security")
  val safe = browser.safeBrowsing
  AndroidToggle("Warn about fraudulent and malicious websites", AndroidSettings.SAFE_BROWSING,
    "Checks pages, frames and downloads against lists stored on this device. Summit checks for new lists hourly.",
    default = true, onChange = safe::setActive)
  if (safe.enabled) {
    val status = when {
      safe.updating -> "Updating lists…"
      safe.failed -> "Could not update all lists. Summit will try again."
      safe.updated > 0 -> "Lists updated " + java.text.DateFormat.getDateTimeInstance(
        java.text.DateFormat.MEDIUM, java.text.DateFormat.SHORT).format(java.util.Date(safe.updated))
      else -> "Waiting for the first update"
    }
    Text(status, modifier = Modifier.padding(horizontal = 16.dp), style = MaterialTheme.typography.bodySmall)
    TextButton(onClick = safe::updateNow, enabled = !safe.updating, modifier = Modifier.padding(horizontal = 8.dp)) {
      Text("Update lists now")
    }
  }
  val screenLock = remember { browser.deviceSecure() }
  AndroidToggle("Lock private tabs when you leave Summit", AndroidSettings.LOCK_PRIVATE_TABS,
    if (screenLock) "They open again with your fingerprint, face or screen lock."
    else "Needs a screen lock (Android's Settings › Security).", enabled = screenLock)
  if (screenLock) PrivateLockDelaySetting()
  AndroidToggle("Allow screenshots of private tabs", AndroidSettings.PRIVATE_SCREENSHOTS,
    "Off: private tabs cannot be captured and are blank in Recents.")
  if (UpdateCheck.supported(context)) {
    var enabled by remember { mutableStateOf(UpdateCheck.enabled(context)) }
    val updates = browser.updateCheck
    AndroidToggle("Check for updates", AndroidSettings.CHECK_FOR_UPDATES,
      "Once a day Summit checks the signed release on GitHub and offers newer builds in the menu.", default = true,
      onChange = {
        enabled = it
        if (it) updates.checkIfDue() else {
          updates.pause()
          updates.cancelDownload()
          browser.updateOffer = null
        }
      })
    if (enabled) TextButton(onClick = updates::checkNow, enabled = !updates.running && !updates.downloading && !updates.ready,
      modifier = Modifier.padding(horizontal = 8.dp)) { Text(if (updates.running) "Checking…" else "Check now") }
  }
  val installed = remember { UserCertificates.count() }
  AndroidToggle("Trust certificate authorities you installed", AndroidSettings.TRUST_USER_CAS,
    "For networks that inspect encrypted traffic, such as a company's. " +
      (if (installed == 0) "None are installed." else "$installed installed.") + " Applies when Summit starts again.",
    onChange = { UserCertificates.update(context) })
}
