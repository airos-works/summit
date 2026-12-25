package works.airos.summit.ui

import android.content.Context
import android.content.Intent
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Badge
import androidx.compose.material3.BadgedBox
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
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
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

/** Whether the toolbar's Share can send the tab's address: a web page that is on screen (not behind the private lock). */
internal fun canShare(browser: Browser, tab: Tab?) =
  tab != null && (tab.url.startsWith("https://") || tab.url.startsWith("http://")) && !(tab.private && browser.privateLocked)

/** The toolbar's Share: the tab's address, as every command gives it (#822), straight to Android's share sheet. */
internal fun sharePage(context: Context, browser: Browser, tab: Tab) {
  val send = Intent(Intent.ACTION_SEND).setType("text/plain")
    .putExtra(Intent.EXTRA_TEXT, browser.privacy.copiedAddress(tab, tab.url))
    .putExtra(Intent.EXTRA_SUBJECT, tab.title)
  runCatching { context.startActivity(Intent.createChooser(send, null)) }
}

private enum class MenuPage { Main, Extensions, Media }

/**
 * The ⋮ menu, laid out as Firefox's: the places a tap away (Bookmarks, History, Downloads, Sign-ins) as tiles, then
 * cards of grouped items with icons: this page, new tabs, extensions and settings, and closing. Rarer page tools wait
 * under More, and extensions' toolbar actions on a page of their own. Phones get it as a sheet from the bottom, by the
 * thumb; tablets (top = true) as a panel under the toolbar's ⋮.
 */
@Composable
internal fun MainMenu(
  browser: Browser,
  tab: Tab?,
  top: Boolean,
  onDismiss: () -> Unit,
  onSettings: () -> Unit,
  onExtensions: () -> Unit,
  onLibrary: (section: Int) -> Unit,
  onDownloads: () -> Unit,
  onSignIns: () -> Unit,
) {
  val context = LocalContext.current
  var page by remember { mutableStateOf(MenuPage.Main) }
  var choosingContainer by remember { mutableStateOf(false) }
  var sending by remember { mutableStateOf(false) }
  if (sending && tab != null) {
    SendToDevice(browser, tab.url, tab.title, onDismiss)
    return
  }
  if (choosingContainer) {
    ContainerPicker(link = false, outside = false, dismiss = onDismiss) { container ->
      browser.newTab(container = container)
      onDismiss()
    }
    return
  }
  BackHandler(enabled = page != MenuPage.Main) { page = MenuPage.Main }
  fun run(action: () -> Unit): () -> Unit = {
    onDismiss()
    action()
  }
  MenuSheet(onDismiss, top) {
    if (page == MenuPage.Media) {
      MediaControls(browser, tab, onBack = { page = MenuPage.Main }, onDismiss = onDismiss)
      return@MenuSheet
    }
    if (page == MenuPage.Extensions) {
      ExtensionActions(browser, onBack = { page = MenuPage.Main }, onDismiss = onDismiss, onExtensions = onExtensions)
      return@MenuSheet
    }
    browser.updateOffer?.let { offer ->
      val updates = browser.updateCheck
      MenuCard(color = MaterialTheme.colorScheme.primaryContainer) {
        when {
          updates.downloading -> MenuRow(SummitIcons.Update, "Cancel Summit update download", onClick = run { updates.cancelDownload() })
          updates.ready -> MenuRow(SummitIcons.Update, "Install Summit ${offer.version}", onClick = run { updates.install() })
          else -> MenuRow(SummitIcons.Update, "Update Summit to ${offer.version}", onClick = run { updates.download(offer) })
        }
      }
    }
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
      MenuTile(SummitIcons.Bookmarks, Accent.Amber, "Bookmarks", Modifier.weight(1f)) { onLibrary(0) }
      MenuTile(SummitIcons.History, Accent.Violet, "History", Modifier.weight(1f)) { onLibrary(2) }
      val active = browser.downloads.items.count {
        it.visibleIn(tab?.private == true, browser.privateLocked) && it.state == "active"
      }
      MenuTile(SummitIcons.Download, Accent.Blue, "Downloads", Modifier.weight(1f), badge = active, onClick = onDownloads)
      MenuTile(SummitIcons.Key, Accent.Teal, "Sign-ins", Modifier.weight(1f), onClick = onSignIns)
    }
    MenuCard { MenuRow(SummitIcons.Audio, "Media controls") { page = MenuPage.Media } }
    if (tab != null && !(tab.private && browser.privateLocked)) PageItems(browser, tab, context, onDismiss) { sending = true }
    MenuCard {
      MenuRow(SummitIcons.Add, "New Tab", onClick = run { browser.newTab() })
      MenuRow(SummitIcons.Private, "New Private Tab", onClick = run { browser.newTab(private = true) })
      MenuRow(SummitIcons.Layers, "New Container Tab…") { choosingContainer = true }
      if (browser.torAvailable) MenuRow(SummitIcons.Onion, "New Tor Tab", onClick = run { browser.newTorTab() })
    }
    MenuCard {
      val actions = browser.extensions.actions
      MenuRow(SummitIcons.Extension, "Extensions", trailing = {
        if (actions.isNotEmpty()) Icon(SummitIcons.ChevronRight, null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
      }) {
        // With toolbar actions to choose from, they come first (as on the desktop's toolbar); else the manager.
        if (actions.isEmpty()) onExtensions() else page = MenuPage.Extensions
      }
      MenuRow(SummitIcons.Settings, "Settings", onClick = onSettings)
    }
    val privacy = browser.privacy
    // Settings › When Summit quits, clear (#529): offered while something is to be cleared, as Firefox for Android's.
    val quit = privacy.quitChoices().isNotEmpty()
    if (tab != null || quit) MenuCard {
      if (tab != null) MenuRow(SummitIcons.Close, "Close Tab", onClick = run { browser.close(tab) })
      if (quit) MenuRow(SummitIcons.Quit, "Quit", destructive = true, onClick = run {
        (context as? android.app.Activity)?.let { privacy.quit(it) }
      })
    }
  }
}

/** This page's card: the everyday items, then More for the rest. */
@Composable
private fun PageItems(browser: Browser, tab: Tab, context: Context, onDismiss: () -> Unit, onSend: () -> Unit) {
  var more by remember(tab) { mutableStateOf(false) }
  val web = tab.url.startsWith("https://") || tab.url.startsWith("http://")
  val translations = translationMenuItems(browser, tab)
  fun run(action: () -> Unit): () -> Unit = {
    onDismiss()
    action()
  }
  MenuCard {
    if (web) {
      val bookmarked = remember(tab.url) { SummitCore.isBookmarked(tab.url) }
      MenuRow(if (bookmarked) SummitIcons.Star else SummitIcons.StarOutline, if (bookmarked) "Edit Bookmark…" else "Add Bookmark",
        onClick = run { browser.bookmarkEdit.star(tab) })
    }
    MenuRow(SummitIcons.Search, "Find on Page", onClick = run { browser.startFind() })
    translations.firstOrNull()?.let { (label, action) -> MenuRow(SummitIcons.Translate, label, onClick = run(action)) }
    MenuSwitchRow(SummitIcons.Desktop, "Desktop Site", tab.desktopSite) {
      tab.desktopSite = !tab.desktopSite
      browser.applySettings(tab)
      browser.reloadForLayout(tab)
      onDismiss()
    }
    if (tab.live && !tab.crashed) MenuRowLayout(SummitIcons.Search, "Zoom", false, {
      IconButton(onClick = { browser.stepZoom(tab, -1) }) { Icon(SummitIcons.Remove, "Zoom out") }
      TextButton(onClick = { browser.stepZoom(tab, 0) }) { Text(SummitCore.zoomLabel(tab.zoom)) }
      IconButton(onClick = { browser.stepZoom(tab, 1) }) { Icon(SummitIcons.Add, "Zoom in") }
    }, Modifier)
    val extra = buildList<Triple<ImageVector, String, () -> Unit>> {
      if (web) add(Triple(SummitIcons.ReadingList, "Add to Reading List") { SummitCore.addToReadingList(tab.url, tab.title); Unit })
      // Since Last Visit: the next visit shows what changed since now.
      if (web && works.airos.summit.browser.SinceLastVisit.canTrack(tab)) {
        val slv = works.airos.summit.browser.SinceLastVisit
        val tell: (String) -> Unit = { android.widget.Toast.makeText(context, it, android.widget.Toast.LENGTH_SHORT).show() }
        if (slv.isTracked(tab)) add(Triple(SummitIcons.History, "Stop Tracking Changes") { slv.untrack(tab, tell) })
        else add(Triple(SummitIcons.History, "Track Changes") { slv.track(tab, tell) })
      }
      // By the one rule of all copied addresses (#822), and the other one of the two where they differ.
      fun copyAddress(url: String) = context.getSystemService(android.content.ClipboardManager::class.java)
        ?.setPrimaryClip(android.content.ClipData.newPlainText("Link", url)) ?: Unit
      if (web) add(Triple(SummitIcons.Copy, "Copy Address") { copyAddress(browser.privacy.copiedAddress(tab, tab.url)) })
      if (web) browser.privacy.otherAddress(tab, tab.url)?.let { (original, url) ->
        add(Triple(SummitIcons.Copy, if (original) "Copy Original Address" else "Copy Clean Link") { copyAddress(url) })
      }
      if (web) add(Triple(SummitIcons.Copy, "Copy as Markdown") {
        val link = SummitCore.markdownLink(tab.title, browser.privacy.copiedAddress(tab, tab.url), tab.url)
        context.getSystemService(android.content.ClipboardManager::class.java)
          ?.setPrimaryClip(android.content.ClipData.newPlainText("Link", link))
      })
      if (web && !tab.private && browser.pictureInPicture.enabled) {
        val on = browser.pictureInPicture.allowedOn(tab)
        add(Triple(SummitIcons.Play, if (on) "No Automatic Picture in Picture Here" else "Automatic Picture in Picture Here") { browser.pictureInPicture.allow(tab, !on) })
      }
      if (works.airos.summit.browser.HomeScreen.offered(context, tab)) add(Triple(SummitIcons.Home, "Add to Home Screen…") { browser.homeScreenPage = tab })
      if (browser.darkPages.offered(tab)) {
        val dark = browser.darkPages.darkens(tab)
        add(Triple(SummitIcons.DarkMode, if (dark) "Don’t Darken This Site" else "Darken This Site") { browser.darkPages.setSite(tab, !dark) })
      }
      if (browser.capture.possible(tab)) {
        add(Triple(SummitIcons.Camera, "Capture Visible Page") { browser.capture.visible(tab) })
        add(Triple(SummitIcons.Camera, "Capture Full Page") { browser.capture.full(tab) })
      }
      if (web && tab.live && !tab.crashed) add(Triple(SummitIcons.Article, "View Page Source") { browser.viewSource(tab) })
      if (tab.visit != null) add(Triple(SummitIcons.Private, "End Off-the-Record Visit") { browser.leaveVisit(tab) })
      if (!tab.private && !tab.tor && !tab.extensionPage && tab.live && !tab.loading && web) {
        add(Triple(SummitIcons.Private, "Reload Off the Record") { browser.visitOffTheRecord(tab, tab.url) })
        if (browser.contentBlocker.canPick()) add(Triple(SummitIcons.Block, "Block Element…") {
          browser.endFind()
          browser.pickingElement = tab
        })
      }
      if (tab.tor && web) add(Triple(SummitIcons.Onion, "New Tor Connection for This Site") { browser.newTorConnection(tab) })
      translations.drop(1).forEach { (label, action) -> add(Triple(SummitIcons.Translate, label, action)) }
    }
    if (extra.isNotEmpty()) {
      MenuRow(null, if (more) "Less" else "More", trailing = {
        Icon(SummitIcons.ChevronDown, null, Modifier.rotate(if (more) 180f else 0f), tint = MaterialTheme.colorScheme.onSurfaceVariant)
      }) { more = !more }
      if (more) for ((icon, label, action) in extra) MenuRow(icon, label, onClick = run(action))
      if (more && web && browser.deviceTabs.offered(tab, tab.url)) MenuRow(SummitIcons.Send, "Send to Device…", onClick = onSend)
    }
  }
}

/** The extensions' toolbar actions (popups and badges), and the way to manage extensions. */
@Composable
private fun ExtensionActions(browser: Browser, onBack: () -> Unit, onDismiss: () -> Unit, onExtensions: () -> Unit) {
  Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
    IconButton(onClick = onBack) { Icon(SummitIcons.Back, "Back to the menu") }
    Text("Extensions", style = MaterialTheme.typography.titleMedium)
  }
  MenuCard {
    for (action in browser.extensions.actions) {
      MenuRow(SummitIcons.Extension, action.name, trailing = {
        if (action.badge.isNotEmpty()) {
          Text(action.badge, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onPrimary,
            modifier = Modifier.clip(RoundedCornerShape(8.dp)).background(MaterialTheme.colorScheme.primary)
              .padding(horizontal = 6.dp, vertical = 2.dp))
        }
      }) {
        onDismiss()
        browser.extensions.activate(action)
      }
    }
  }
  MenuCard { MenuRow(SummitIcons.Settings, "Manage Extensions", onClick = onExtensions) }
}

private val cardShape = RoundedCornerShape(16.dp)

/** Cards stand out from the sheet: lighter than it in both light and dark schemes, as Firefox's. */
@Composable
private fun cardColor(): Color {
  val scheme = MaterialTheme.colorScheme
  return if (scheme.surface.luminance() < 0.5f) scheme.surfaceContainerHighest else scheme.surfaceContainerLowest
}

@Composable
private fun MenuSheet(onDismiss: () -> Unit, top: Boolean, content: @Composable ColumnScope.() -> Unit) {
  val scheme = MaterialTheme.colorScheme
  val sheetColor = if (scheme.surface.luminance() < 0.5f) scheme.surfaceContainerLow else scheme.surfaceContainer
  Box(
    Modifier.fillMaxSize().background(scheme.scrim.copy(alpha = 0.32f))
      .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null, onClick = onDismiss)
      .statusBarsPadding().then(if (top) Modifier.navigationBarsPadding() else Modifier)
      .padding(top = if (top) 56.dp else 24.dp),
    contentAlignment = if (top) Alignment.TopEnd else Alignment.BottomCenter,
  ) {
    Surface(
      shape = if (top) RoundedCornerShape(20.dp) else RoundedCornerShape(topStart = 24.dp, topEnd = 24.dp),
      color = sheetColor,
      tonalElevation = 3.dp,
      shadowElevation = if (top) 8.dp else 0.dp,
      modifier = Modifier.widthIn(max = if (top) 380.dp else 560.dp).fillMaxWidth().panelEntrance()
        .then(if (top) Modifier.padding(end = 8.dp, bottom = 8.dp) else Modifier)
        .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null) {},
    ) {
      Column(
        Modifier.then(if (top) Modifier else Modifier.navigationBarsPadding()).verticalScroll(rememberScrollState())
          .padding(horizontal = 12.dp, vertical = 10.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
      ) {
        if (!top) {
          Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
            Box(Modifier.size(width = 32.dp, height = 4.dp).clip(RoundedCornerShape(2.dp)).background(scheme.onSurfaceVariant.copy(alpha = 0.4f)))
          }
        }
        content()
      }
    }
  }
}

@Composable
internal fun MenuCard(color: Color = cardColor(), content: @Composable ColumnScope.() -> Unit) {
  Surface(shape = cardShape, color = color, modifier = Modifier.fillMaxWidth()) {
    Column(Modifier.padding(vertical = 4.dp), content = content)
  }
}

@Composable
private fun MenuTile(icon: ImageVector, accent: Accent, label: String, modifier: Modifier, badge: Int = 0, onClick: () -> Unit) {
  Surface(onClick = onClick, shape = cardShape, color = cardColor(), modifier = modifier) {
    Column(Modifier.padding(horizontal = 4.dp, vertical = 8.dp), horizontalAlignment = Alignment.CenterHorizontally) {
      BadgedBox(badge = {
        if (badge > 0) Badge { Text(badge.toString()) }
      }) { PanelIcon(icon, accent) }
      Spacer(Modifier.height(6.dp))
      // The labels of the four tiles grow with the font size up to what fits a phone's quarter (14 dp), and shrink
      // further only on a narrow screen: "Bookmarks" was "Book…" at Android's largest font size.
      val density = LocalDensity.current
      val largest = with(density) { minOf(MaterialTheme.typography.labelMedium.fontSize.toDp(), 14.dp).toSp() }
      Text(label, style = MaterialTheme.typography.labelMedium.copy(fontSize = largest, lineHeight = TextUnit.Unspecified),
        maxLines = 1, overflow = TextOverflow.Ellipsis, textAlign = TextAlign.Center,
        autoSize = androidx.compose.foundation.text.TextAutoSize.StepBased(
          minFontSize = with(density) { 9.dp.toSp() }, maxFontSize = largest))
    }
  }
}

@Composable
private fun MenuRow(
  icon: ImageVector?,
  label: String,
  destructive: Boolean = false,
  trailing: (@Composable () -> Unit)? = null,
  onClick: () -> Unit,
) {
  MenuRowLayout(icon, label, destructive, trailing, Modifier.clickable(onClick = onClick, role = Role.Button))
}

@Composable
private fun MenuSwitchRow(icon: ImageVector, label: String, checked: Boolean, onToggle: () -> Unit) {
  MenuRowLayout(icon, label, false, { Switch(checked = checked, onCheckedChange = null) },
    Modifier.toggleable(value = checked, role = Role.Switch, onValueChange = { onToggle() }))
}

@Composable
private fun MenuRowLayout(icon: ImageVector?, label: String, destructive: Boolean, trailing: (@Composable () -> Unit)?, action: Modifier) {
  val scheme = MaterialTheme.colorScheme
  Row(
    Modifier.fillMaxWidth().heightIn(min = 48.dp).then(action).padding(horizontal = 16.dp),
    verticalAlignment = Alignment.CenterVertically,
  ) {
    if (icon != null) Icon(icon, null, Modifier.size(22.dp), tint = if (destructive) scheme.error else scheme.onSurfaceVariant)
    else Spacer(Modifier.width(22.dp))
    Spacer(Modifier.width(16.dp))
    Text(label, Modifier.weight(1f).padding(vertical = 10.dp), style = MaterialTheme.typography.bodyLarge, maxLines = 2,
      overflow = TextOverflow.Ellipsis, color = if (destructive) scheme.error else scheme.onSurface)
    if (trailing != null) {
      Spacer(Modifier.width(8.dp))
      trailing()
    }
  }
}
