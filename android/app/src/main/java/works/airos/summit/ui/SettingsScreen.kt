package works.airos.summit.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import org.json.JSONArray
import works.airos.summit.browser.AndroidSettings
import works.airos.summit.browser.Browser
import works.airos.summit.browser.EnergyNative
import works.airos.summit.browser.PullToReloadNative
import works.airos.summit.browser.UpdateCheck
import works.airos.summit.browser.CertificatesNative
import works.airos.summit.browser.UserCertificates
import works.airos.summit.core.SummitCore

@Composable
internal fun SettingsScreen(browser: Browser, initial: SettingsPage?, onDone: () -> Unit) {
  var page by remember(initial) { mutableStateOf(initial) }
  var query by remember { mutableStateOf("") }
  val homeScroll = rememberScrollState()
  val detailScroll = androidx.compose.runtime.key(page) { rememberScrollState() }
  var filterLists by remember { mutableStateOf(false) }
  fun finish() {
    browser.saveSession()
    browser.selected?.let { browser.applySettings(it) }
    onDone()
  }
  fun back() {
    when {
      filterLists -> filterLists = false
      page != null -> page = null
      query.isNotEmpty() -> query = ""
      else -> finish()
    }
  }
  val current = page
  BoxWithConstraints(Modifier.fillMaxSize().panelBack(onBack = ::back), contentAlignment = Alignment.TopCenter) {
    val expanded = maxWidth >= 840.dp
    val listWidth = (maxWidth * 0.38f).coerceIn(320.dp, 400.dp)
    Row(Modifier.widthIn(max = if (expanded) 1080.dp else 680.dp).fillMaxSize()) {
      if (expanded || current == null) {
        Column(if (expanded) Modifier.width(listWidth) else Modifier.fillMaxSize().panelEntrance()) {
          PanelTitle("Settings", if (expanded) ::finish else ::back, close = expanded)
          Column(Modifier.weight(1f).verticalScroll(homeScroll).padding(horizontal = 16.dp, vertical = 8.dp)) {
            SettingsHome(browser, query, { query = it }, current) {
              filterLists = false
              page = it
            }
          }
        }
      }
      if (expanded) androidx.compose.material3.VerticalDivider()
      if (current == null && expanded) {
        Box(Modifier.weight(1f).fillMaxSize(), contentAlignment = Alignment.Center) {
          Text("Select a setting", style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
      }
      if (current != null) Column(Modifier.weight(1f).fillMaxSize().panelEntrance(current)) {
        when {
          filterLists -> FilterListsScreen(browser.contentBlocker, ::back)
          current == SettingsPage.Connections -> OwnConnectionsScreen(::back)
          current == SettingsPage.SignIns -> SavedSignInsScreen(browser, ::back)
          current == SettingsPage.Sync -> SyncScreen(browser, ::back)
          current == SettingsPage.Permissions -> SitePermissionsScreen(browser, ::back)
          else -> {
            PanelTitle(current.title, ::back)
            Column(Modifier.weight(1f).verticalScroll(detailScroll).padding(horizontal = 12.dp, vertical = 8.dp)) {
              Surface(shape = RoundedCornerShape(20.dp), color = MaterialTheme.colorScheme.surfaceContainer) {
                Column(Modifier.fillMaxWidth().padding(vertical = 8.dp)) {
                  SettingsContent(browser, current) { filterLists = true }
                }
              }
            }
          }
        }
      }
    }
  }
}

@Composable
private fun SettingsContent(browser: Browser, page: SettingsPage, onFilterLists: () -> Unit) {
  when (page) {
    SettingsPage.Tabs -> {
      Toggle("Vertical tabs", "verticalTabs", "Show tabs on the left on tablets and unfolded screens.")
      Toggle("Bookmarks bar", "showBookmarksBar", "Show the Bookmarks Bar folder above the vertical tabs.")
      Toggle("Dark pages", "darkPages", "With Android’s dark theme, show sites without a dark version dark. A site can be left alone in the menu under More.") {
        browser.darkPages.changed()
      }
      // The desktops' Preferences have the same sizes (#950).
      val sizes = listOf(0, 9, 10, 11, 12, 14, 16, 18, 20, 24)
      var smallest by remember { mutableIntStateOf(SummitCore.number("minimumFontSize")) }
      ChoiceRow("Smallest text size", sizes.map { if (it == 0) "None" else "$it pixels" }, sizes.indexOf(smallest).coerceAtLeast(0),
        Modifier.padding(horizontal = 16.dp)) {
        smallest = sizes[it]
        SummitCore.setSetting("minimumFontSize", smallest.toString())
        SummitCore.save()
        for (tab in browser.tabs) browser.applySettings(tab)
      }
      SettingsLink("Reader appearance", "Colors, font, text size and width of articles in Reader view") { browser.reader.choosing = true }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Heading("Tab behavior")
      Toggle("Reopen tabs at start", "restoreSession")
      Toggle("Cycle through recently used tabs with Ctrl+Tab", "recentTabOrder")
      if (PullToReloadNative.supported()) Toggle("Pull down to reload", "pullToReload", "Pulling a page down at its top loads it again.") {
        browser.tabs.forEach(browser.pullToReload::attach)
      }
      Toggle("Go to a page that is already open", "switchToOpen", "Links from pages and other apps show the tab that has the page. Open in new tab still opens a copy.")
      ArchiveSettings(browser)
      Toggle("Reduce motion", "reduceMotion")
      Toggle("Unload tabs when memory is low", "unloadWhenMemoryIsLow")
      Toggle("Freeze tabs left in the background for 5 minutes", "freezeHiddenTabs") { browser.hiddenPages.schedule() }
      MemorySaverSettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      EnergySettings(browser)
    }
    SettingsPage.Search -> {
      Heading("Search Engine")
      val engines = remember(browser.engines.version) { SummitCore.engines() }
      var chosen by remember { mutableStateOf(0) }
      androidx.compose.runtime.key(browser.engines.version) { EngineChoices("searchEngine", engines) { chosen++ } }
      Toggle("Show suggestions from the search engine", "searchSuggestions",
        remember(chosen, browser.engines.version) { browser.searchSuggestions.note() }) { on ->
        if (!on) browser.searchSuggestions.stop(forget = true)
      }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      // Extensions' engines are not used in private tabs, nor any of these in Tor tabs (#624).
      Heading("Search Engine in Private Tabs")
      EngineChoices("privateSearchEngine",
        listOf(SummitCore.Choice("", "Same as above")) + engines.filter { !it.id.startsWith("extension:") })
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Heading("Your Search Engines")
      OwnEngineSettings(browser)
      Toggle("Go to an open tab first", "openTabFirst",
        "Enter in the address field shows the tab that has the page, instead of loading it again.")
      NeverSuggestedSettings()
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Heading("Bangs")
      var bangs by remember { mutableStateOf(SummitCore.flag("bangs")) }
      Toggle("Go straight to sites with !bangs", "bangs",
        "Such as !w or !gh. Kagi's list comes with Summit: no search engine sees them.") { bangs = it }
      Toggle("Include AI answer services, such as !\u2060chatgpt", "bangsAI", enabled = bangs)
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
    }
    SettingsPage.Blocking -> TrackersAndAds(browser, onFilterLists)
    SettingsPage.Privacy -> {
      Toggle("Prevent cross-site tracking", "preventCrossSiteTracking")
      Toggle("Tell websites not to sell or share my data", "globalPrivacyControl",
        "Global Privacy Control, for the pages loaded from now on. Always on in private and Tor tabs.")
      LinkPrivacySettings(browser)
      // #416 preloading, #342 privacy statistics (PrivacyReportScreen.kt).
      PreloadAndReportSettings(browser)
    }
    SettingsPage.Security -> {
      Toggle("Secure connections first (HTTPS)", "httpsFirst")
      HttpsOnlySetting(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      SecuritySettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      Heading("Locked spaces")
      Text("A space gets its lock in the tab screen: Space options › Lock this space.", style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 16.dp))
      SpaceLockChoices(browser, Modifier.padding(horizontal = 16.dp))
    }
    SettingsPage.Downloads -> {
      DownloadPlaceSettings(browser)
      Toggle("Record where downloads came from", "recordDownloadOrigin",
        "Apps that list your Downloads can show the address of each file (never for private tabs).")
    }
    SettingsPage.Changes -> SinceLastVisitSettings(browser)
    SettingsPage.Links -> LinkRulesSettings(browser)
    SettingsPage.History -> HistoryAndDataSettings(browser)
    SettingsPage.Network -> {
      ProxySettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      SecureDnsSettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      WebRTCSettings(browser)
    }
    SettingsPage.Fingerprinting -> {
      FingerprintingSettings(browser)
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      HardenedSettings(browser)
    }
    SettingsPage.Tor -> TorSettings(browser)
    SettingsPage.Media -> {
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
      Heading("Picture in Picture")
      Toggle("Automatic Picture in Picture", "autoPictureInPicture",
        "A playing video with sound, or a call, goes on in a small window when you leave its tab or Summit. A site can be left out in the menu under More.") {
        browser.pictureInPicture.changed()
      }
      var offSites by remember { mutableStateOf(browser.pictureInPicture.offSites()) }
      if (offSites.isNotEmpty()) Text("Off for these sites", style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(start = 16.dp, top = 12.dp))
      for (site in offSites) Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 4.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(site, Modifier.weight(1f))
        androidx.compose.material3.TextButton(onClick = {
          browser.pictureInPicture.allow("https://$site/", true)
          offSites = browser.pictureInPicture.offSites()
        }) { Text("Remove") }
      }
    }
    SettingsPage.Developer -> {
      Toggle("Extension developer mode", "extensionDeveloperMode",
        "Lets you add extensions that neither the Chrome Web Store nor Mozilla signed (a folder, a ZIP file, a package " +
          "you were sent). Such a package can claim another extension's identity: turn this on only for your own.")
    }
    // These have their own navigation bars and scrolling.
    SettingsPage.Sync, SettingsPage.SignIns, SettingsPage.Connections, SettingsPage.Permissions -> Unit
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
      Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).selectable(selected = value == id, enabled = active, role = Role.RadioButton) {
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

/** The pages that are checked out of sight (#1376). */
@Composable
private fun WatchedPages(browser: Browser) {
  val watch = browser.pageWatch
  var rows by remember { mutableStateOf<List<works.airos.summit.browser.PageWatch.Row>>(emptyList()) }
  var hidden by remember { mutableIntStateOf(0) }
  fun read() = watch.list { list, more -> rows = list; hidden = more }
  LaunchedEffect(Unit) { read() }
  Text("Pages you hear about when they change", style = MaterialTheme.typography.labelLarge, modifier = Modifier.padding(start = 16.dp, top = 8.dp))
  Text("Choose Notify Me When This Page Changes in the menu on a page. Android decides when Summit may check while it is closed: the chosen time " +
    "is the earliest, not a promise. Not on a metered connection or with Battery Saver on.", style = MaterialTheme.typography.bodySmall,
    color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  if ((rows.isNotEmpty() || hidden > 0) && !watch.mayTell()) Text(works.airos.summit.browser.PageWatch.NO_NOTICES,
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  if (rows.isEmpty() && hidden == 0) Text("None yet", style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  for (row in rows) Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp, top = 4.dp, bottom = 4.dp), verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f)) {
      Text(row.address, maxLines = 2, overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis)
      val checked = java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.MEDIUM, java.text.DateFormat.SHORT).format(java.util.Date(row.checked * 1000))
      Text(listOfNotNull(row.often, row.condition, works.airos.summit.browser.Container.find(row.container)?.title).joinToString(" · "),
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
      Text("Last check: $checked" + if (row.result.isEmpty()) "" else " · " + row.result, style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    TextButton(onClick = { watch.stop(row.key) { read() } }, modifier = Modifier.semantics { contentDescription = "Stop checking " + row.address }) { Text("Stop") }
  }
  if (hidden > 0) Text("Pages of locked spaces are not listed.", style = MaterialTheme.typography.bodySmall,
    color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
}

/** Preferences › Since Last Visit on air/OS (docs/since-last-visit.md): the same choices, and the tracked pages. */
@Composable
private fun SinceLastVisitSettings(browser: Browser) {
  Text("Choose Track Changes in the menu on a page. When you come back to it, what is new or changed is marked, and " +
    "you keep tracking it from there or stop. Not in private or Tor tabs.",
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp))
  var enabled by remember { mutableStateOf(SummitCore.flag("sinceLastVisit")) }
  Row(Modifier.fillMaxWidth().clickable {
    enabled = !enabled
    SummitCore.setSetting("sinceLastVisit", enabled.toString())
    SummitCore.save()
  }.padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
    Text("Offer Track Changes in the menu", modifier = Modifier.weight(1f).padding(end = 12.dp))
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
  // The tracked pages, each of which can stop being tracked.
  val slv = works.airos.summit.browser.SinceLastVisit
  var pages by remember { mutableStateOf<List<works.airos.summit.browser.SinceLastVisit.TrackedPage>?>(null) }
  LaunchedEffect(Unit) { slv.pages { pages = it } }
  Text("Tracked pages", style = MaterialTheme.typography.labelLarge, modifier = Modifier.padding(start = 16.dp, top = 8.dp))
  Text("Only fingerprints of each page’s paragraphs are kept, on this device; never the text. Clearing history or a " +
    "site’s cookies and data also stops tracking its pages.",
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  val tracked = pages
  if (tracked != null && tracked.isEmpty()) {
    Text("None yet", style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  }
  for (page in tracked.orEmpty()) {
    Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      Column(Modifier.weight(1f)) {
        Text(page.address, maxLines = 2, overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis)
        if (page.container != 0) Text("In a container", style = MaterialTheme.typography.bodySmall,
          color = MaterialTheme.colorScheme.onSurfaceVariant)
      }
      TextButton(onClick = { slv.untrackKey(page.key) { slv.pages { pages = it } } }) { Text("Stop") }
    }
  }
  WatchedPages(browser)
  SinceLastVisitChoices("Stop tracking pages not visited for", "sinceLastVisitKeep",
    listOf(30 to "1 month", 90 to "3 months", 365 to "1 year", 0 to "Never").map { it.first.toString() to it.second },
    true) { days -> if (days.toInt() > 0) slv.prune(days.toInt()) { slv.pages { pages = it } } }
  var confirm by remember { mutableStateOf(false) }
  if (!tracked.isNullOrEmpty()) {
    if (confirm) {
      Row(Modifier.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Text("Stop tracking every page?", modifier = Modifier.weight(1f).padding(start = 8.dp))
        TextButton(onClick = { confirm = false }) { Text("Cancel") }
        TextButton(onClick = {
          confirm = false
          slv.forgetAll { slv.pages { pages = it } }
        }) { Text("Stop All") }
      }
    } else {
      TextButton(onClick = { confirm = true }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Stop Tracking All…") }
    }
  }
}

@Composable
private fun Heading(text: String) {
  Text(text, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary,
    modifier = Modifier.padding(start = 16.dp, top = 12.dp, bottom = 4.dp))
}

@Composable
internal fun Toggle(label: String, key: String, detail: String? = null, enabled: Boolean = true, changed: (Boolean) -> Unit = {}) {
  var on by remember { mutableStateOf(SummitCore.flag(key)) }
  fun set(value: Boolean) {
    on = value
    SummitCore.setSetting(key, value.toString())
    changed(value)
  }
  Row(Modifier.fillMaxWidth().clickable(enabled = enabled) { set(!on) }.padding(horizontal = 16.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
    Column(Modifier.weight(1f).padding(end = 12.dp)) {
      Text(label)
      if (detail != null) Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Switch(checked = on, enabled = enabled, onCheckedChange = { set(it) })
  }
}

/** The search engine in normal tabs (searchEngine) or private ones (privateSearchEngine). */
@Composable
private fun EngineChoices(key: String, choices: List<SummitCore.Choice>, changed: () -> Unit = {}) {
  var engine by remember { mutableStateOf(SummitCore.setting(key)) }
  Column(Modifier.selectableGroup()) {
    for (choice in choices) {
      Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).selectable(selected = engine == choice.id, role = Role.RadioButton) {
        if (SummitCore.setSetting(key, choice.id)) engine = choice.id
        changed()
      }.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        RadioButton(selected = engine == choice.id, onClick = null, modifier = Modifier.padding(8.dp))
        Text(choice.name)
      }
    }
  }
}

/** Energy Saver (#626): when it saves, the tabs it unloads and the sites it leaves alone. */
@Composable
private fun EnergySettings(browser: Browser) {
  Heading("Energy Saver")
  var mode by remember { mutableStateOf(SummitCore.setting("energySaver")) }
  Text("Animations run at 30 frames a second, unused tabs are unloaded, and Summit checks for updates less often.",
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  val modes = listOf("battery" to "With Android's Battery Saver", "always" to "Always", "off" to "Off")
  ChoiceRow("Save energy", modes.map { it.second }, modes.indexOfFirst { it.first == mode }, Modifier.padding(horizontal = 16.dp)) {
    mode = modes[it].first
    SummitCore.setSetting("energySaver", mode)
    browser.energySaver.update()
  }
  if (mode == "off") return
  var minutes by remember { mutableStateOf(SummitCore.setting("unloadUnusedMinutes")) }
  val choices = remember {
    val list = JSONArray(EnergyNative.unloadChoices())
    List(list.length()) { i -> list.getJSONObject(i).let { it.getString("minutes") to it.getString("label") } }
  }
  ChoiceRow("Unload tabs not used for", choices.map { it.second }, choices.indexOfFirst { it.first == minutes }, Modifier.padding(horizontal = 16.dp)) {
    minutes = choices[it].first
    SummitCore.setSetting("unloadUnusedMinutes", minutes)
    browser.energySaver.update()
  }
  Text("While Energy Saver is on. A tab that plays sound, is in a call or has a form you changed stays loaded.",
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  var sites by remember { mutableStateOf(SummitCore.setting("keepAwakeSites")) }
  val refusal = remember { Refusal() }
  var typing by remember { mutableStateOf(false) }
  EntryField(sites, {
    sites = it
    SummitCore.setSetting("keepAwakeSites", it)
  }, refusal, label = "Keep these sites awake", placeholder = "mail.example.com, example.org",
    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
    modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp).onFocusChanged {
      // Saved as it is typed, so a word is wrong only once the field is left.
      if (typing && !it.isFocused) refusal.check(SummitCore.siteListProblem(sites), stay = false)
      typing = it.isFocused
    })
}

/** Preferences › Privacy › Trackers and ads on air/OS (#318, #320, #337): the same choices, the same lists. */
@Composable
private fun TrackersAndAds(browser: Browser, onFilterLists: () -> Unit) {
  val blocker = browser.contentBlocker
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
  // Web fonts (#639); each site can have its own choice in the shield's panel.
  val fonts = remember { org.json.JSONObject(SummitCore.siteChoices()) }
  val fontIds = fonts.getJSONArray("webFontIds")
  var font by remember { mutableStateOf(SummitCore.setting("webFonts")) }
  val fontLabels = fonts.getJSONArray("webFonts")
  ChoiceRow("Web fonts", (0 until fontLabels.length()).map { fontLabels.getString(it) },
    (0 until fontIds.length()).firstOrNull { fontIds.getString(it) == font } ?: 0, Modifier.padding(horizontal = 16.dp)) {
    font = fontIds.getString(it)
    blocker.setWebFonts(font)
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
    PanelTitle("Filter Lists", onDone)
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
              if (list.leftOut.isNotEmpty()) Text(list.leftOut, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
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
      val refusal = remember { Refusal() }
      EntryField(address, { address = it }, refusal, placeholder = "https://example.com/list.txt",
        modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp))
      TextButton(onClick = {
        if (refusal.check(blocker.addList(address))) address = ""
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
      val view = LocalView.current
      TextButton(onClick = {
        blocker.setMyFilters(filters)
        problems.firstOrNull()?.let { (line, reason) -> say(view, "Line $line: $reason") }
      }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Apply My Filters") }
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
    val view = LocalView.current
    TextButton(onClick = {
      change("customBridges", lines)
      if (errors != null && errors.length() > 0) say(view, summary)
    }, enabled = lines != settings.optString("customBridges"),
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
  var applied by remember { mutableStateOf(false) }
  val refusals = remember { listOf("http", "https", "socks", "bypass").associateWith { Refusal() } }
  // The proxy to use for https too, while only the HTTP field is filled in (#875).
  var offer by remember { mutableStateOf(SummitCore.proxyToOfferForHttps()) }
  val httpsFocus = remember { FocusRequester() }
  val view = LocalView.current
  val directly = "Only the HTTP proxy is filled in: pages with https, nearly all, go directly."
  fun apply() {
    val problems = org.json.JSONObject(SummitCore.setProxySettings(org.json.JSONObject().put("mode", mode).put("http", http).put("https", https)
      .put("socks", socks).put("bypass", bypass).toString()))
    applied = problems.length() == 0
    // The last one refused has the focus: the first of them.
    for ((field, refusal) in refusals.entries.reversed()) refusal.check(problems.optString(field), stay = problems.keys().asSequence().firstOrNull() == field)
    if (!applied) return
    SummitCore.save()
    browser.extensions.reapplyProxy()
    val before = offer
    offer = SummitCore.proxyToOfferForHttps()
    if (before.isEmpty() && offer.isNotEmpty()) say(view, directly)
  }
  if (mode == "pac") Text("A proxy script is set. Summit for Android can’t use one, and pages don’t load until you choose another proxy, or none.",
    style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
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
    val place = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 2.dp)
    fun typed(set: (String) -> Unit): (String) -> Unit = {
      applied = false
      set(it)
    }
    EntryField(http, typed { http = it }, refusals.getValue("http"), place, "HTTP proxy (host:port)")
    EntryField(https, typed { https = it }, refusals.getValue("https"), place, "HTTPS proxy (host:port)", focus = httpsFocus)
    if (offer.isNotEmpty()) {
      Text(directly, style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(horizontal = 16.dp))
      TextButton(onClick = {
        https = offer
        apply()
        httpsFocus.requestFocus()
      }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Use It for https Too") }
    }
    EntryField(socks, typed { socks = it }, refusals.getValue("socks"), place, "SOCKS 5 proxy (host:port)")
    EntryField(bypass, typed { bypass = it }, refusals.getValue("bypass"), place, "No proxy for")
    TextButton(onClick = { apply() }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Apply") }
  }
  if (applied && mode == "manual") Text("Applied.", style = MaterialTheme.typography.bodySmall,
    color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp).semantics { liveRegion = LiveRegionMode.Polite })
  var privateServer by remember { mutableStateOf(saved.optString("private")) }
  var privateApplied by remember { mutableStateOf(false) }
  val privateRefusal = remember { Refusal() }
  Text("Another proxy for private windows", modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  EntryField(privateServer, { privateServer = it; privateApplied = false }, privateRefusal,
    Modifier.fillMaxWidth().padding(horizontal = 16.dp), "proxy.example:8080 or socks5://proxy.example:1080")
  TextButton(onClick = {
    if (privateRefusal.check(SummitCore.setPrivateProxy(privateServer))) {
      SummitCore.save()
      browser.extensions.reapplyProxy()
      privateApplied = true
    }
  }, modifier = Modifier.padding(horizontal = 8.dp)) { Text(if (privateApplied) "Applied" else "Apply private proxy") }
  Text("Leave blank to follow the usual proxy. A private proxy takes precedence over extensions in private tabs. Tor tabs always use Tor.", style = MaterialTheme.typography.bodySmall,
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
  val refusal = remember { Refusal() }
  fun apply() {
    val error = SummitCore.setSecureDnsSettings(org.json.JSONObject().put("mode", mode).put("provider", provider)
      .put("nextDNSId", nextDns).put("customURL", custom).toString())
    if (refusal.check(error)) {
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
      refusal.clear()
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
    EntryField(if (nextDnsField) nextDns else custom, { if (nextDnsField) nextDns = it else custom = it }, refusal,
      label = if (nextDnsField) "NextDNS configuration ID" else "DNS over HTTPS address (https://…)",
      modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 2.dp))
    TextButton(onClick = { apply() }, modifier = Modifier.padding(horizontal = 8.dp)) { Text("Apply") }
  }
  Text("In use: " + saved.optString("inUse"), style = MaterialTheme.typography.bodySmall,
    color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
  Text("A provider is always used, and a page it cannot look up does not load. Tor tabs never use it: Tor looks their " +
    "names up.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
}

/** Preferences › Privacy › Summit's own connections on the desktops (#417, #625): the same list and the same switches. */
@Composable
private fun OwnConnectionsScreen(onDone: () -> Unit) {
  val context = LocalContext.current
  fun read() = org.json.JSONObject(SummitCore.ownConnections(UpdateCheck.supported(context)))
  var state by remember { mutableStateOf(read()) }
  fun change(action: () -> Unit) {
    action()
    SummitCore.save()
    state = read()
  }
  val enabled = state.getBoolean("enabled")
  val note = @Composable { text: String ->
    Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
  }
  Column(Modifier.fillMaxSize()) {
    PanelTitle("Summit’s own connections", onDone)
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(bottom = 16.dp)) {
      ConnectionSwitch("Let Summit make its own connections", enabled, onChange = { change { SummitCore.setOwnConnection("", it) } }) {
        note("Requests Summit makes by itself, not for a page you opened. None carries an install ID or usage data. " +
          "Off: Summit contacts only the sites you open and what you set up (secure DNS, Sync, Tor).")
      }
      state.getString("notice").takeIf { it.isNotEmpty() }?.let { notice ->
        Surface(shape = RoundedCornerShape(16.dp), color = MaterialTheme.colorScheme.secondaryContainer,
          modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp)) {
          Column(Modifier.padding(16.dp)) {
            Text(notice)
            Row(Modifier.align(Alignment.End)) {
              TextButton(onClick = { change { SummitCore.answerOwnConnections(false) } }) { Text("Keep Off") }
              TextButton(onClick = { change { SummitCore.answerOwnConnections(true) } }) { Text("Allow") }
            }
          }
        }
      }
      HorizontalDivider(Modifier.padding(vertical = 8.dp))
      val list = state.getJSONArray("list")
      for (i in 0 until list.length()) {
        val connection = list.getJSONObject(i)
        val id = connection.getString("id")
        val control = connection.getString("control")
        val details = @Composable {
          note("To: " + connection.getString("destination"))
          note("When: " + connection.getString("when"))
        }
        if (connection.getBoolean("switchable")) {
          // One that waits for the answer above has no switch of its own yet.
          ConnectionSwitch(connection.getString("name"), enabled && connection.getBoolean("on"),
            available = enabled && state.getString("notice").isEmpty(), onChange = { change { SummitCore.setOwnConnection(id, it) } }) {
            details()
            note("Off: " + connection.getString("whenOff"))
            if (control.isNotEmpty()) note("Also turned off by: $control")
          }
        } else {
          Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 10.dp)) {
            Text(connection.getString("name"))
            details()
            if (control.isNotEmpty()) note("Turned off by: $control")
          }
        }
      }
    }
  }
}

@Composable
private fun ConnectionSwitch(name: String, on: Boolean, available: Boolean = true, onChange: (Boolean) -> Unit,
  details: @Composable () -> Unit) {
  Column(Modifier.fillMaxWidth().toggleable(on, enabled = available, role = Role.Switch, onValueChange = onChange)
    .padding(horizontal = 16.dp, vertical = 10.dp)) {
    Row(verticalAlignment = Alignment.CenterVertically) {
      Text(name, modifier = Modifier.weight(1f).padding(end = 12.dp))
      Switch(checked = on, enabled = available, onCheckedChange = null)
    }
    details()
  }
}

/** Private tabs' lock and screenshots (#479), and the certificate authorities pages trust (#480). */
@Composable
private fun SecuritySettings(browser: Browser) {
  val context = LocalContext.current
  val safe = browser.safeBrowsing
  AndroidToggle("Warn about fraudulent and malicious websites", AndroidSettings.SAFE_BROWSING,
    "Checks pages, frames and downloads against lists stored on this device. Summit checks for new lists hourly.",
    default = true, onChange = safe::setActive)
  if (safe.enabled) {
    val status = when {
      safe.updating -> "Updating lists…"
      safe.off.isNotEmpty() -> safe.off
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
  Toggle("Ask to send a report after a crash", "askAfterCrash",
    "The next start shows the report and asks. Nothing is sent without you.")
  val installed = remember { UserCertificates.count() }
  AndroidToggle("Trust certificate authorities you installed", AndroidSettings.TRUST_USER_CAS,
    "For networks that inspect encrypted traffic, such as a company's. " +
      (if (installed == 0) "None are installed." else "$installed installed.") + " Applies when Summit starts again.",
    onChange = { UserCertificates.update(context) })
  AcceptedCertificates(browser)
}

/** The certificates that could not be verified and were accepted (#938), to take back. */
@Composable
private fun AcceptedCertificates(browser: Browser) {
  var list by remember { mutableStateOf(JSONArray(CertificatesNative.accepted())) }
  Text("Accepted certificates", modifier = Modifier.padding(start = 16.dp, end = 16.dp, top = 16.dp).semantics { heading() },
    style = MaterialTheme.typography.titleSmall)
  Text(if (list.length() == 0) "None. When a site’s certificate can’t be verified, such as a router’s, you can accept it on the page that says so."
    else "They could not be verified, and you chose to go on. Each counts for a week. One you remove is refused again once Summit restarts.",
    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp), style = MaterialTheme.typography.bodySmall)
  for (i in 0 until list.length()) {
    val one = list.getJSONObject(i)
    val host = one.getString("host")
    Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      Column(Modifier.weight(1f)) {
        Text(host)
        Text("Accepted " + java.text.DateFormat.getDateInstance(java.text.DateFormat.MEDIUM).format(java.util.Date(one.getLong("added") * 1000)) +
          one.getString("subject").let { if (it.isEmpty()) "" else " · $it" }, style = MaterialTheme.typography.bodySmall)
      }
      TextButton(onClick = {
        browser.privacy.removeCertificate(host, one.getString("sha256"))
        list = JSONArray(CertificatesNative.accepted())
      }, modifier = Modifier.semantics { contentDescription = "Remove $host" }) { Text("Remove") }
    }
  }
}
