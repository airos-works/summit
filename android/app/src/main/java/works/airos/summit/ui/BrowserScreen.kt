package works.airos.summit.ui

import android.content.Intent
import android.view.ViewGroup
import android.provider.DocumentsContract
import android.view.DragEvent
import android.widget.FrameLayout
import androidx.activity.compose.BackHandler
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.runtime.derivedStateOf
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.unit.IntOffset
import androidx.compose.runtime.key
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.semantics.onLongClick
import androidx.compose.ui.zIndex
import kotlin.math.roundToInt
import androidx.compose.foundation.layout.offset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.layout.Layout
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.text.contextmenu.builder.item
import androidx.compose.foundation.text.contextmenu.modifier.appendTextContextMenuComponents
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.ui.input.key.onPreviewKeyEvent
import org.json.JSONArray
import org.json.JSONObject
import androidx.compose.foundation.clickable
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import kotlinx.coroutines.delay
import androidx.compose.foundation.layout.ime
import androidx.compose.foundation.layout.isImeVisible
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import works.airos.summit.browser.askDevice
import works.airos.summit.browser.AddressNative
import org.wpewebkit.wpeview.WPEContextMenu
import works.airos.summit.browser.Browser
import kotlinx.coroutines.flow.first
import works.airos.summit.browser.Tab
import works.airos.summit.core.SummitCore

private enum class Panel { Page, Tabs, Library, Downloads, Settings, Extensions, SignIns, Archived, Devices, Closed }

/**
 * Summit's window. Phones get the address field at the top and the toolbar
 * at the bottom, in reach of a thumb (as on air/OS Mobile); tablets and
 * unfolded foldables (600 dp and wider) get one toolbar and a row of tabs at
 * the top, like the desktop; a phone on its side (wide but under 480 dp high)
 * gets the one toolbar without the row of tabs.
 */
@OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)
@Composable
fun BrowserScreen(browser: Browser, onExit: () -> Unit, onFullscreen: (Boolean) -> Unit, onPrivateShown: (private: Boolean, guarded: Boolean) -> Unit = { _, _ -> }) {
  val preview = browser.preview
  val tab = preview ?: browser.selected
  val fullscreen = browser.fullscreen
  LaunchedEffect(fullscreen) { onFullscreen(fullscreen) }
  // Private tabs on screen: no screenshots, screen recording or Recents picture (#479).
  val privateShown = browser.showingPrivate || tab?.private == true || browser.pictureInPicture.tab?.private == true
  // And no Recents picture of a space with a lock (#1377).
  val guarded = browser.spaceLocks.guards(tab) || browser.pictureInPicture.tab?.let(browser.spaceLocks::guards) == true
  LaunchedEffect(privateShown, guarded) { onPrivateShown(privateShown, guarded) }
  var panel by remember { mutableStateOf(Panel.Page) }
  var settingsPage by remember { mutableStateOf<SettingsPage?>(null) }
  fun settings(page: SettingsPage? = null) {
    settingsPage = page
    panel = Panel.Settings
  }
  // The stores' card's Manage Extension.
  LaunchedEffect(browser) {
    browser.extensions.showExtensions = { panel = Panel.Extensions }
    if (browser.extensions.options != null) panel = Panel.Extensions
    // The Tor page's Tor Settings.
    browser.showTorSettings = { settings(SettingsPage.Tor) }
    // The button of a page that a proxy script holds back.
    browser.showNetworkSettings = { settings(SettingsPage.Network) }
    browser.showDownloads = { panel = Panel.Downloads }
    browser.showSyncAuthorization = { panel = Panel.Page }
  }
  var menuOpen by remember { mutableStateOf(false) }
  // The Library's section to open with: the menu's Bookmarks and History tiles (0 and 2).
  var librarySection by remember { mutableIntStateOf(0) }
  var archivedFrom by remember { mutableStateOf(Panel.Page) }
  androidx.compose.runtime.DisposableEffect(browser) {
    browser.showArchivedTabs = {
      archivedFrom = panel
      // Back to where it was opened from: History, or this page of Settings.
      if (panel == Panel.Settings) settingsPage = SettingsPage.Tabs
      if (panel == Panel.Library) librarySection = 2
      panel = Panel.Archived
    }
    browser.showDeviceTabs = {
      archivedFrom = panel
      if (panel == Panel.Library) librarySection = 2
      panel = Panel.Devices
    }
    browser.showClosedTabs = {
      archivedFrom = panel
      if (panel == Panel.Library) librarySection = 2
      panel = Panel.Closed
    }
    onDispose {
      browser.showArchivedTabs = null
      browser.showDeviceTabs = null
      browser.showClosedTabs = null
    }
  }
  val shareContext = LocalContext.current
  androidx.compose.runtime.DisposableEffect(browser) {
    // Commands of the address field that open one of these screens (#631).
    browser.commands.screen = { id ->
      fun library(section: Int) {
        librarySection = section
        panel = Panel.Library
      }
      when (id) {
        "show-bookmarks" -> library(0)
        "show-reading-list" -> library(1)
        "show-history" -> library(2)
        "device-tabs" -> browser.showDeviceTabs?.invoke()
        "show-archive" -> browser.showArchivedTabs?.invoke()
        "downloads" -> panel = Panel.Downloads
        "extensions" -> panel = Panel.Extensions
        "privacy-report" -> works.airos.summit.browser.PrivacyReport.get(shareContext).reportShown = true
        "share" -> browser.selected?.takeIf { canShare(browser, it) }?.let { sharePage(shareContext, browser, it) }
        "clear-history", "settings:data" -> settings(SettingsPage.History)
        "settings:sync" -> settings(SettingsPage.Sync)
        "settings:browsing" -> settings(SettingsPage.Tabs)
        "settings:languages" -> settings(SettingsPage.Fingerprinting)
        "settings:since-last-visit" -> settings(SettingsPage.Changes)
        "settings:privacy" -> settings(SettingsPage.Privacy)
        "settings:security" -> settings(SettingsPage.Security)
        "settings:network" -> settings(SettingsPage.Network)
        "settings:sites" -> settings(SettingsPage.Permissions)
        "settings:developer" -> settings(SettingsPage.Developer)
        else -> settings()
      }
    }
    onDispose { browser.commands.screen = null }
  }
  var editing by remember { mutableStateOf(false) }
  LaunchedEffect(browser.showPageRequests) {
    if (browser.showPageRequests == 0) return@LaunchedEffect
    panel = Panel.Page
    menuOpen = false
  }
  // The toolbars slide away as the page scrolls down (Browser.toolbarsHidden), unless something needs them.
  val barsHidden = preview == null && browser.toolbarsHidden && panel == Panel.Page && !editing && !menuOpen && browser.findMatches == null && browser.pickingElement == null &&
    tab != null && !tab.crashed
  // What can cover the page in this composition; dialogs and the popup sheet are windows of their own. The sliding
  // toolbars are not in the way: touches on them miss the page's part of the window (Browser.pageTouchableHeight),
  // and a gesture that starts on the page while they move must reach it directly, with the page's place fixed for
  // the gesture (MainActivity.dispatchTouchEvent): through Compose it would see their movement as the finger's.
  val uncovered = panel == Panel.Page && !menuOpen && !editing && !browser.shieldPanel && tab != null && !tab.crashed &&
    browser.contextMenu == null && browser.permissionPrompt == null && browser.signIns.question == null && browser.externalLinks.question == null && browser.savedDetails.pending == null &&
    browser.textSelection == null && !showsStartPage(tab)
  SideEffect { browser.pageUncovered = uncovered }

  // Editing the address ends as in Chrome: when its keyboard is put away (Back) or with Back once it is away (a
  // hardware keyboard). It stayed on before, hiding every toolbar button but Reload, and the next Back left Summit.
  // Focus goes to the page: cleared, it would go straight back to the address field (see the field's onGo).
  val focusManager = LocalFocusManager.current
  fun endEditing() {
    if (!browser.focusPage()) focusManager.clearFocus()
  }
  // Another tab is shown while an address was typed, by a link from another app or in the row of tabs: what was typed
  // was the other tab's. A new blank tab asks for the field itself. Read before the field's effect takes the wish.
  val wantsAddress = remember(tab?.id, browser.showPageRequests) { tab?.focusAddress == true }
  // The effect first runs once the main thread has time. A tap on the field right after a start came before it, and
  // the field closed again at once: only what was typed for another tab, or before another request, ends.
  var editingFor by remember { mutableStateOf<Pair<Long?, Int>?>(null) }
  LaunchedEffect(tab?.id, browser.showPageRequests) {
    if (!editing || wantsAddress || editingFor == tab?.id to browser.showPageRequests) return@LaunchedEffect
    // The page's view is there a frame after the start page went.
    repeat(2) { withFrameNanos { } }
    endEditing()
  }
  val imeVisible = WindowInsets.isImeVisible
  // The keyboard that was up for the page's field can go and come again for the address: only one that has been up
  // for the address is put away.
  var addressKeyboard by remember { mutableStateOf(false) }
  LaunchedEffect(imeVisible, editing) {
    if (!editing) addressKeyboard = false
    else if (imeVisible) {
      delay(ADDRESS_KEYBOARD_MS)
      addressKeyboard = true
    } else if (addressKeyboard) endEditing()
  }
  // The page's field the keyboard came up for comes into view once the keyboard is up, as in Chrome: it stayed
  // under the keyboard until something was typed in it.
  val ime = WindowInsets.ime
  val imeDensity = LocalDensity.current
  LaunchedEffect(imeVisible) {
    if (!imeVisible || editing) return@LaunchedEffect
    // Settled: the same height some frames apart, at the end of the keyboard's animation.
    var last = -1
    while (true) {
      val bottom = ime.getBottom(imeDensity)
      if (bottom > 0 && bottom == last) break
      last = bottom
      delay(REVEAL_FIELD_DELAY_MS)
    }
    browser.revealFocusedField()
  }

  BackHandler(enabled = panel == Panel.Page && (menuOpen || editing || browser.shieldPanel || tab != null)) {
    when {
      fullscreen -> browser.exitFullscreen()
      menuOpen -> menuOpen = false
      editing && panel == Panel.Page -> endEditing()
      browser.textSelection != null && panel == Panel.Page -> browser.endTextSelection()
      browser.shieldPanel -> browser.shieldPanel = false
      browser.pickingElement != null -> browser.pickingElement = null
      browser.findMatches != null -> browser.endFind()
      preview != null -> browser.finishPreview(preview)
      tab != null && browser.hides(tab) -> onExit()
      tab != null && browser.canGoBack(tab) -> browser.goBack(tab)
      tab != null && browser.closeToOpener(tab) -> Unit
      else -> onExit()
    }
  }

  SummitTheme(private = tab?.private == true, tor = tab?.tor == true) { IncognitoKeyboard(privateShown) {
    Surface(color = MaterialTheme.colorScheme.surface, modifier = Modifier.fillMaxSize()) {
      BoxWithConstraints(Modifier.fillMaxSize()) {
        val wide = maxWidth >= 600.dp
        // A phone on its side is wide but short (compact height, under 480 dp): the row of tabs would take a fifth
        // of it besides the toolbar, so it has the toolbar's tabs button only, as Chrome there.
        val tabStrip = wide && maxHeight >= 480.dp
        // Settings detaches the page's SurfaceView. Reattach it at its previous size
        // before resizing it, so WPE updates the buffers as well as the page layout.
        var verticalTabs by remember { mutableStateOf(SummitCore.flag("verticalTabs")) }
        // The sidebar's state is the profile's, shared with air/OS and Linux: collapsed, its width, and whether
        // the Bookmarks Bar's bookmarks show in it.
        var collapsed by remember { mutableStateOf(SummitCore.flag("verticalTabsCollapsed")) }
        var savedWidth by remember { mutableIntStateOf(SummitCore.number("verticalTabsWidth")) }
        var sidebarBookmarks by remember { mutableStateOf(SummitCore.flag("showBookmarksBar")) }
        LaunchedEffect(panel, browser.syncedSettings) {
          if (panel == Panel.Page) {
            collapsed = SummitCore.flag("verticalTabsCollapsed")
            savedWidth = SummitCore.number("verticalTabsWidth")
            sidebarBookmarks = SummitCore.flag("showBookmarksBar")
            val preference = SummitCore.flag("verticalTabs")
            if (preference != verticalTabs) {
              withFrameNanos { }
              verticalTabs = preference
            }
          }
        }
        val vertical = wide && verticalTabs
        val windowWidth = maxWidth
        val windowShape = maxWidth / maxHeight
        // Fullscreen keeps this tree, with the toolbars out of the window and no room kept for the system bars: the
        // page's view must stay where it is, as moving it to another parent destroys its surface, and wpeview then
        // takes the page out of fullscreen (the page saw fullscreenchange twice and stayed inline).
        if (fullscreen) SideEffect {
          browser.setToolbarCover(0, now = true)
          browser.pageTouchableHeight = Int.MAX_VALUE
          browser.toolbarRevealHeight = 0
        }
        Column(Modifier.fillMaxSize().panelBack(enabled = panel != Panel.Page && panel != Panel.Settings) {
          panel = if (panel == Panel.Archived || panel == Panel.Closed || panel == Panel.Devices) archivedFrom else Panel.Page
        }.then(if (fullscreen) Modifier
          else Modifier.statusBarsPadding().navigationBarsPadding().imePadding())) {
          when (panel) {
            // The cards are the window's shape within limits: tall on a phone, wide on its side, where 0.8 would not
            // fit one row.
            Panel.Tabs -> TabSwitcher(browser, columns = if (wide) 4 else 2,
              cardAspect = windowShape.coerceIn(0.8f, 2f), onDone = { panel = Panel.Page })
            Panel.Library -> LibraryScreen(browser, librarySection, onOpen = { url ->
              browser.go(url)
              panel = Panel.Page
            }, onDone = { panel = Panel.Page })
            Panel.Downloads -> DownloadsScreen(browser, tab?.private == true) { panel = Panel.Page }
            Panel.Archived -> ArchivedTabsScreen(browser, onOpen = { panel = Panel.Page }) { panel = archivedFrom }
            Panel.Closed -> ClosedTabsScreen(browser, onOpen = { panel = Panel.Page }) { panel = archivedFrom }
            Panel.Devices -> DeviceTabsScreen(browser, onSync = { settings(SettingsPage.Sync) },
              onOpen = { panel = Panel.Page }) { panel = archivedFrom }
            Panel.SignIns -> SavedSignInsScreen(browser) { panel = Panel.Page }
            Panel.Settings -> SettingsScreen(browser, settingsPage, onDone = { panel = Panel.Page })
            Panel.Extensions -> {
              val context = LocalContext.current
              ExtensionsScreen(browser.extensions, onAddFromFile = {
                browser.filePicker?.pick(listOf("application/x-xpinstall", "application/x-chrome-extension", "application/zip", "*/*"), false) { uris ->
                  if (!uris.isNullOrEmpty()) works.airos.summit.browser.Uploads.copy(context, uris) { paths ->
                    paths?.firstOrNull()?.let { browser.extensions.install(java.io.File(it)) }
                  }
                }
              }, onDone = { panel = Panel.Page })
            }
            Panel.Page -> SlidingBars(
              hidden = barsHidden,
              fullscreen = fullscreen,
              fullHeightPage = browser.obscuredBottomSupported,
              onCover = { browser.setToolbarCover(it) },
              onSmallViewport = browser::setSmallViewport,
              onPageTouchable = { height, revealHeight ->
                browser.pageTouchableHeight = height
                browser.toolbarRevealHeight = revealHeight
              },
              top = {
                if (preview != null) {
                  if (!browser.hides(preview)) PreviewBar(browser, preview)
                } else if (tab?.app != null) AppBar(browser, tab)
                else ExtensionToolbarTheme(browser, tab, header = true) {
                  Column {
                    Toolbar(browser, tab, wide = wide, onEditing = {
                      if (it && !editing) editingFor = tab?.id to browser.showPageRequests
                      editing = it
                    },
                      onTabs = {
                        // The current tab's card shows its page as it is now, as from the phone's bottom bar.
                        tab?.let { browser.capturePicture(it) }
                        panel = Panel.Tabs
                      }, onLibrary = {
                        librarySection = 0
                        panel = Panel.Library
                      }, onMenu = { menuOpen = true })
                    if (tabStrip && !vertical) TabStrip(browser)
                    Progress(tab)
                    if (tab != null && !editing && browser.pickingElement !== tab) TranslationBar(browser, tab)
                  }
                }
              },
              bottom = {
                if (preview == null) ExtensionToolbarTheme(browser, tab) {
                  // Opaque: the page's view goes on under it.
                  Box(Modifier.background(MaterialTheme.colorScheme.surface)) {
                    if (tab != null && browser.pickingElement === tab) ElementPickerBar(browser, tab, wide)
                    else if (browser.findMatches != null) FindBar(browser)
                    else if (!wide && !editing && tab?.app == null) {
                      BottomBar(browser, tab, onTabs = {
                        tab?.let { browser.capturePicture(it) }
                        panel = Panel.Tabs
                      }, onLibrary = {
                        librarySection = 0
                        panel = Panel.Library
                      }, onMenu = { menuOpen = true })
                    }
                  }
                }
              },
              sidebar = {
                if (vertical && preview == null && tab?.app == null && (tab == null || !browser.hides(tab))) {
                  ExtensionToolbarTheme(browser, tab) {
                    VerticalTabs(browser, windowWidth, collapsed, savedWidth, sidebarBookmarks,
                      onCollapsed = {
                        collapsed = it
                        SummitCore.setSetting("verticalTabsCollapsed", it.toString())
                      },
                      onWidth = {
                        savedWidth = it
                        SummitCore.setSetting("verticalTabsWidth", it.toString())
                      })
                  }
                }
              },
              page = {
                Box(Modifier.fillMaxSize().textSelectionGestures(browser, browser.textSelection?.takeIf { it.tab === tab })) {
                  if (browser.privateLocked && tab?.private == true) PrivateLock(browser)
                  else if (tab != null && browser.hides(tab)) SpaceLock(browser, tab)
                  else {
                    PageHost(browser)
                    if (tab != null) PullSign(browser, tab)
                    if (tab != null) TextSelectionLayer(browser, tab)
                    if (tab?.crashed == true) Crashed(browser, tab)
                    else if (preview == null) StartPage(browser, tab)
                  }
                }
              },
            )
          }
        }
        if (panel == Panel.Page && tab != null) tab.safetyWarning?.let { warning ->
          val host = android.net.Uri.parse(warning.url).host.orEmpty().take(160)
          val dismiss = { browser.answerSafetyWarning(tab, warning, false) }
          val block = warning.block
          androidx.compose.material3.AlertDialog(
            onDismissRequest = dismiss,
            title = { Text(if (block?.dangerous ?: warning.malware) "Dangerous Website Warning"
                else if (block != null) "Blocked Page Warning" else "Deceptive Website Warning",
              color = MaterialTheme.colorScheme.error) },
            text = {
              Text(if (block != null) block.text + "\n\nSummit recommends that you go back. If you visit it anyway, Summit will not " +
                "stop this site's pages again" + when (tab.kind) { 0 -> "."; 2 -> " until your Tor tabs close."; else -> " until your private tabs close." }
                else if (warning.malware) "This address on $host may install software that steals your information."
                else "This page on $host may impersonate a trusted site to steal your passwords or payment details.")
            },
            confirmButton = { TextButton(onClick = dismiss) { Text("Go Back") } },
            dismissButton = {
              if (warning.canVisit) TextButton(onClick = { browser.answerSafetyWarning(tab, warning, true) }) {
                Text(if (block != null) "Visit This Site Anyway" else "Visit Anyway")
              }
            },
          )
        }
        browser.forms.question?.let { FormResendDialog(browser, it) }
        browser.permissionPrompt?.takeIf { panel == Panel.Page }?.let { PermissionPromptDialog(browser, it) }
          ?: browser.signIns.question?.takeIf { panel == Panel.Page && preview == null }?.let { HttpSignInDialog(browser, it) }
          ?: browser.externalLinks.question?.takeIf { panel == Panel.Page && preview == null }?.let { ExternalLinkDialog(browser, it) }
        works.airos.summit.core.SignIns.pending?.let {
          PasskeyDialog(browser, it, panel == Panel.Page && tab?.page?.engineHandle == it.view)
        }
        if (panel == Panel.Page && !editing && !menuOpen) {
          SavedDetailsPrompt(browser, Modifier.align(Alignment.BottomCenter).imePadding().navigationBarsPadding().padding(bottom = 64.dp))
        }
        if ((panel == Panel.Page || panel == Panel.Tabs || panel == Panel.Library) && (!editing || browser.barMessage?.typing == true) && !menuOpen) {
          MessageBar(browser, Modifier.align(Alignment.BottomCenter).imePadding().navigationBarsPadding().padding(bottom = 64.dp))
        }
        PrivacyReportHost(browser)
        browser.question?.let { question ->
          val settled = settled(question)
          androidx.compose.material3.AlertDialog(
            onDismissRequest = { settled { browser.answerQuestion(question, false) } },
            title = { Text(question.title) },
            text = { Text(question.text) },
            confirmButton = { TextButton(onClick = { settled { browser.answerQuestion(question, true) } }) { Text(question.yes) } },
            dismissButton = { TextButton(onClick = { settled { browser.answerQuestion(question, false) } }) { Text(question.no) } },
          )
        }
        CrashReportDialog(browser)
        browser.labelEdit?.let { TabLabelDialog(browser, it) }
        if (panel == Panel.Page) PageDialogs(browser)
        browser.bookmarkEdit.edit?.let { BookmarkDialog(browser.bookmarkEdit, it) }
        browser.connectionInfo?.let { ConnectionSheet(browser, it) }
        browser.contextMenu?.let { PageContextMenu(browser, it) }
        CaptureDialogs(browser)
        TabGroupDialogs(browser)
        EngineDialog(browser)
        SpaceLockDialog(browser)
        PageWatchDialog(browser)
        ReaderLookSheet(browser)
        browser.formPicker?.let { FormPickerDialog(browser, it) }
        ExtensionApprovalDialog(browser.extensions)
        ExtensionRemovalDialog(browser.extensions)
        ExtensionPopupSheet(browser.extensions)
        if (browser.shieldPanel && tab != null && panel == Panel.Page) ShieldSheet(browser, tab, onDismiss = { browser.shieldPanel = false },
          onSettings = {
            browser.shieldPanel = false
            settings(SettingsPage.Blocking)
          })
        if (menuOpen) {
          MainMenu(browser, tab, top = wide, onDismiss = { menuOpen = false }, onSettings = {
            menuOpen = false
            settings()
          }, onExtensions = {
            menuOpen = false
            panel = Panel.Extensions
          }, onLibrary = { section ->
            menuOpen = false
            librarySection = section
            panel = Panel.Library
          }, onDownloads = {
            menuOpen = false
            panel = Panel.Downloads
          }, onSignIns = {
            menuOpen = false
            panel = Panel.SignIns
          })
        }
      }
    }
  } }
}

@Composable
private fun ExtensionToolbarTheme(browser: Browser, tab: Tab?, header: Boolean = false, content: @Composable () -> Unit) {
  val theme = browser.extensions.themeFor(tab)
  val colors = theme.colors
  val frame = if (header) theme.frame?.asImageBitmap() else null
  if (colors.isEmpty() && frame == null) {
    content()
    return
  }
  val base = MaterialTheme.colorScheme
  fun color(key: String, fallback: Color) = colors[key]?.let { Color(it) } ?: fallback
  val scheme = base.copy(
    surface = color("toolbar", base.surface),
    onSurface = color("toolbar_text", base.onSurface),
    surfaceContainerHighest = color("toolbar_field", base.surfaceContainerHighest),
    surfaceContainer = color("frame", base.surfaceContainer),
    secondaryContainer = color("tab_selected", color("toolbar", base.secondaryContainer)),
  )
  MaterialTheme(colorScheme = scheme) {
    Surface(color = scheme.surface, contentColor = color("icons", scheme.onSurface)) {
      if (frame == null) content()
      else Box(Modifier.clipToBounds().drawBehind {
        val imageSize = IntSize(frame.width.dp.roundToPx(), frame.height.dp.roundToPx())
        drawImage(frame, dstOffset = IntOffset(size.width.toInt() - imageSize.width, 0), dstSize = imageSize)
      }) { content() }
    }
  }
}

/**
 * The page between the toolbars at the top and the bar at the bottom, which slide out of the way together as the page
 * scrolls down (hidden) and back as it scrolls up. While they slide the page moves with the top one; its view changes
 * size only once, when they start to hide (it grows to the whole height, the part not yet uncovered under the bottom
 * bar) or when they are back (it shrinks between them), so the page lays out again once rather than every frame.
 */
@Composable
private fun SlidingBars(
  hidden: Boolean,
  fullscreen: Boolean = false,
  fullHeightPage: Boolean,
  onCover: (Int) -> Unit,
  onSmallViewport: (Int, Int) -> Unit,
  onPageTouchable: (Int, Int) -> Unit,
  top: @Composable () -> Unit,
  bottom: @Composable () -> Unit,
  sidebar: @Composable () -> Unit,
  page: @Composable () -> Unit,
) {
  val fraction by animateFloatAsState(if (hidden) 1f else 0f, tween(200, easing = FastOutSlowInEasing), label = "toolbars")
  Layout(contents = listOf(top, bottom, sidebar, page), modifier = Modifier.fillMaxSize().clipToBounds()) { (tops, bottoms, sides, pages), constraints ->
    val width = constraints.maxWidth
    val height = constraints.maxHeight
    val loose = constraints.copy(minWidth = width, minHeight = 0)
    val topPlaceables = tops.map { it.measure(loose) }
    val bottomPlaceables = bottoms.map { it.measure(loose) }
    val topHeight = topPlaceables.sumOf { it.height }
    val bottomHeight = bottomPlaceables.sumOf { it.height }
    // Fullscreen: the toolbars and the sidebar are out of the window at once, the page has all of it.
    val f = if (fullscreen) 1f else fraction
    // With fullHeightPage the page's view never changes size for the toolbars: they slide over it, and the engine is
    // told what they cover once scrolling stops (Browser.setToolbarCover). Otherwise it is resized.
    val pageHeight = if (fullHeightPage || hidden || f > 0f) height else (height - topHeight - bottomHeight).coerceAtLeast(0)
    // Below the top toolbar, the page's view goes on under the bottom one and past the window's edge.
    if (!fullscreen) onCover(if (!fullHeightPage || hidden) 0 else topHeight + bottomHeight)
    // Only the web view can run underneath the toolbars. Keep every tab reachable.
    val sideHeight = (height - Math.round((topHeight + bottomHeight) * (1f - f))).coerceAtLeast(0)
    val side = sides.singleOrNull()?.takeUnless { fullscreen }
      ?.measure(constraints.copy(minWidth = 0, minHeight = sideHeight, maxHeight = sideHeight))
    val sideWidth = side?.width ?: 0
    val pageWidth = width - sideWidth
    if (!fullscreen) onSmallViewport(pageWidth, (height - topHeight - bottomHeight).coerceAtLeast(0))
    val pagePlaceables = pages.map {
      it.measure(constraints.copy(minWidth = pageWidth, maxWidth = pageWidth, minHeight = pageHeight, maxHeight = pageHeight))
    }
    layout(width, height) {
      val topY = -Math.round(topHeight * f)
      side?.placeRelative(0, topY + topHeight)
      pagePlaceables.forEach { it.placeRelative(sideWidth, topY + topHeight) }
      var y = topY
      topPlaceables.forEach {
        it.placeRelative(0, y)
        y += it.height
      }
      y = height - bottomHeight + Math.round(bottomHeight * f)
      // Touches below the bottom toolbar's top are the toolbar's, though the page's view goes on under it
      // (MainActivity.pageUnder).
      if (!fullscreen) onPageTouchable(y - (topY + topHeight), if (hidden && f == 1f) 24.dp.roundToPx() else 0)
      bottomPlaceables.forEach {
        it.placeRelative(0, y)
        y += it.height
      }
    }
  }
}

@Composable
private fun PreviewBar(browser: Browser, tab: Tab) {
  // The site, as in the address field: the end of a long host name stays in sight.
  val shown = browser.offTheRecord.shownAddress(tab)
  val address = remember(shown) {
    (if (shown.startsWith("http://")) "http://" else "") + SummitCore.shortAddress(shown).substringBefore('/')
  }
  Column(Modifier.fillMaxWidth().background(MaterialTheme.colorScheme.surface)) {
    Row(Modifier.fillMaxWidth().padding(end = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      ToolIcon(SummitIcons.Close, "Close preview") { browser.finishPreview(tab) }
      Column(Modifier.weight(1f)) {
        Text("Preview", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
        Text(address, style = MaterialTheme.typography.bodySmall, maxLines = 1, overflow = TextOverflow.StartEllipsis)
      }
      TextButton(onClick = { browser.finishPreview(tab, keep = true) }) { Text("Open as Tab") }
    }
    Progress(tab)
  }
}

/**
 * The toolbar of an app from the Home screen (#951): its name, and the site it shows, which need not be the app's own
 * (a sign-in page). It slides away as the page scrolls.
 */
@Composable
private fun AppBar(browser: Browser, tab: Tab) {
  val context = LocalContext.current
  var menu by remember { mutableStateOf(false) }
  // Among the recent apps it has the app's name and icon.
  val window = context as? android.app.Activity
  if (tab.openerId == 0L) LaunchedEffect(tab.app, tab.icon) {
    @Suppress("DEPRECATION")
    window?.setTaskDescription(android.app.ActivityManager.TaskDescription(tab.app?.name, tab.icon?.asAndroidBitmap()))
  }
  val address = remember(tab.url) { (if (tab.url.startsWith("http://")) "Not secure: " else "") + SummitCore.shortAddress(tab.url).substringBefore('/') }
  Column(Modifier.fillMaxWidth().background(MaterialTheme.colorScheme.surface)) {
    Row(Modifier.fillMaxWidth().padding(start = if (tab.openerId != 0L) 4.dp else 16.dp, end = 4.dp), verticalAlignment = Alignment.CenterVertically) {
      // A window the app's page opened.
      if (tab.openerId != 0L) ToolIcon(SummitIcons.Close, "Close") { if (!browser.closeToOpener(tab)) browser.close(tab) }
      Column(Modifier.weight(1f)) {
        Text(tab.app?.name.orEmpty(), style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
        Text(address, style = MaterialTheme.typography.bodySmall, maxLines = 1, overflow = TextOverflow.StartEllipsis,
          color = if (tab.url.startsWith("http://")) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
      }
      if (tab.loading) ToolIcon(SummitIcons.Close, "Stop") { browser.stop(tab) } else ToolIcon(SummitIcons.Reload, "Reload") { browser.reload(tab) }
      Box {
        ToolIcon(SummitIcons.More, "Menu") { menu = true }
        DropdownMenu(menu, onDismissRequest = { menu = false }) {
          @Composable fun entry(title: String, action: () -> Unit) = DropdownMenuItem(text = { Text(title) }, onClick = {
            menu = false
            action()
          })
          if (canShare(browser, tab)) entry("Share") { sharePage(context, browser, tab) }
          entry("Find on Page") { browser.startFind() }
          if (browser.printing.offered(tab)) entry("Print or Save as PDF…") { browser.printing.print(tab) }
          entry("Site Protections") { browser.shieldPanel = true }
          entry("Open in Summit") { browser.newTab(tab.url, container = tab.container) }
        }
      }
    }
    Progress(tab)
  }
}

/** Two of Summit's windows side by side: the page is in the one that was used last. A touch brings it here. */
@Composable
internal fun ElsewhereScreen() {
  Surface(color = MaterialTheme.colorScheme.surface, modifier = Modifier.fillMaxSize()) {
    Box(contentAlignment = Alignment.Center) {
      Text("Summit shows its page in the other window. Tap here to continue.", Modifier.padding(32.dp),
        color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
  }
}

/** The view that shows the selected tab's page. Only that page is in a window; the others are hidden to the engine. */
@Composable
private fun PageHost(browser: Browser) {
  val view = browser.view
  AndroidView(
    modifier = Modifier.fillMaxSize(),
    factory = { context ->
      FrameLayout(context).apply {
        setOnDragListener { _, event ->
          when (event.action) {
            DragEvent.ACTION_DRAG_STARTED -> event.clipDescription?.hasMimeType(DocumentsContract.Document.MIME_TYPE_DIR) == true
            DragEvent.ACTION_DROP -> {
              val clip = event.clipData
              val uri = if (clip != null && clip.itemCount == 1) clip.getItemAt(0).uri else null
              uri != null && uri.scheme == "content" && width > 0 && height > 0 &&
                browser.dropFolder(uri, event.x / width, event.y / height)
            }
            else -> true
          }
        }
      }
    },
    update = { container ->
      if (container.childCount == 1 && container.getChildAt(0) === view) return@AndroidView
      container.removeAllViews()
      if (view != null) {
        (view.parent as? ViewGroup)?.removeView(view)
        container.addView(view, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
      }
    },
    onRelease = { container -> container.removeAllViews() },
  )
}

/** The page's web process ended while it was shown. */
@Composable
private fun Crashed(browser: Browser, tab: Tab) {
  Column(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.surface).padding(32.dp),
    verticalArrangement = Arrangement.Center, horizontalAlignment = Alignment.CenterHorizontally) {
    Text("This page stopped", style = MaterialTheme.typography.titleLarge)
    Spacer(Modifier.height(8.dp))
    Text("Its web content ended unexpectedly. Reloading usually brings it back.",
      color = MaterialTheme.colorScheme.onSurfaceVariant)
    Spacer(Modifier.height(16.dp))
    androidx.compose.material3.Button(onClick = {
      tab.crashed = false
      browser.reload(tab)
    }) { Text("Reload") }
  }
}

@Composable
private fun Progress(tab: Tab?) {
  Box(Modifier.fillMaxWidth().height(2.dp)) {
    if (tab != null && tab.loading && tab.progress in 1..99) {
      LinearProgressIndicator(progress = { tab.progress / 100f }, modifier = Modifier.fillMaxWidth().height(2.dp))
    }
  }
}

@Composable
private fun Toolbar(
  browser: Browser,
  tab: Tab?,
  wide: Boolean,
  onEditing: (Boolean) -> Unit,
  onTabs: () -> Unit,
  onLibrary: () -> Unit,
  onMenu: () -> Unit,
) {
  val input = remember(tab?.id) { AddressInput() }
  var focused by remember { mutableStateOf(false) }
  Column {
    ToolbarSwipe(browser, tab, enabled = !focused) { Row(
      Modifier.fillMaxWidth().padding(horizontal = 6.dp, vertical = 6.dp),
      verticalAlignment = Alignment.CenterVertically,
    ) {
      if (wide && !focused) {
        HistoryButton(browser, tab, forward = false)
        HistoryButton(browser, tab, forward = true)
        ReloadStop(browser, tab)
      }
      AddressField(browser, tab, input, Modifier.weight(1f), onFocus = {
        focused = it
        onEditing(it)
        // A typed address is most often a new site, which needs a new web process: start it while the user types.
        if (it) tab?.page?.prewarmProcess()
      })
      if (!wide && !focused) ReloadStop(browser, tab)
      if (wide && !focused) {
        BookmarkStar(browser, tab)
        ShareButton(browser, tab)
        ToolIcon(SummitIcons.Bookmarks, "Bookmarks and history", onClick = onLibrary)
        TabCountButton(browser, tab, onTabs)
        ToolIcon(SummitIcons.Add, "New tab") { browser.newTab(private = tab?.private == true, tor = tab?.tor == true) }
        ToolIcon(SummitIcons.More, "Menu", onClick = onMenu)
      }
    } }
    if (focused) Suggestions(browser, tab, input)
  }
}

@Composable
private fun ReloadStop(browser: Browser, tab: Tab?) {
  if (tab?.loading == true) ToolIcon(SummitIcons.Close, "Stop") { browser.stop(tab) }
  else ToolIcon(SummitIcons.Reload, "Reload", enabled = tab != null && !browser.hides(tab)) { tab?.let(browser::reload) }
}

@Composable
private fun BookmarkStar(browser: Browser, tab: Tab?) {
  val url = tab?.takeUnless(browser::hides)?.url.orEmpty()
  val bookmarked = remember(url, browser.bookmarksVersion) { url.isNotEmpty() && SummitCore.isBookmarked(url) }
  ToolIcon(if (bookmarked) SummitIcons.Star else SummitIcons.StarOutline, if (bookmarked) "Edit bookmark" else "Bookmark", enabled = url.startsWith("http")) {
    tab?.let(browser.bookmarkEdit::star)
  }
}

/** The text being typed, shared with the suggestion list. */
private class AddressInput {
  var text by mutableStateOf("")
  var selected by mutableStateOf<SummitCore.Page?>(null)
  var rows by mutableStateOf<List<SummitCore.Page>>(emptyList())
  /** The text [rows] are for. */
  var rowsFor = ""
  /** The site searched instead of the web (#721): what the chip says, and its host. */
  var site by mutableStateOf<Pair<String, String>?>(null)
  /** Text a suggestion puts in the field to go on typing after (a !bang). */
  var completion by mutableStateOf<String?>(null)
  private var beforeSite = ""
  /** What names the site of the "Search …" row: the text, or the visited site it is the start of. */
  var hintFor = ""
  /** Counts what was taken out of the suggestions (#1365): they are looked up again. */
  var removed by mutableIntStateOf(0)

  /** Tab's work on a keyboard, and the row's: searches the site whose name is in the field. */
  fun enterSite(privateTab: Boolean): Boolean {
    if (site != null) return false
    val found = JSONArray(AddressNative.siteSearchEnter(hintFor.ifEmpty { text }, privateTab))
    if (found.length() == 0) return false
    beforeSite = text
    site = found.getString(0) to found.getString(1)
    completion = ""
    return true
  }

  /** [back] puts what named the site in the field again. */
  fun leaveSite(back: Boolean = false) {
    if (site == null) return
    AddressNative.siteSearchLeave()
    site = null
    if (back) completion = beforeSite
  }
}

/** A locked tab keeps its page: what was typed or chosen opens beside it, in a tab of the same kind. */
private fun besideLocked(browser: Browser, tab: Tab) = if (!browser.hides(tab)) tab
  else browser.newTab(private = tab.private, tor = tab.tor).also { it.focusAddress = false }

/** Return, and the list's first row: the site's search, or where the text goes. */
private fun submitAddress(browser: Browser, shown: Tab?, input: AddressInput, text: String) {
  val tab = shown?.let { besideLocked(browser, it) }
  if (input.site == null) return browser.go(text, tab, typed = true)
  val url = JSONArray(AddressNative.siteSearchURL(text)).getString(0)
  input.leaveSite()
  if (tab != null) browser.navigateResolved(tab, url)
}

/** Enter with Ctrl or Alt, or on a chosen row (#824). */
private fun enterAddress(browser: Browser, tab: Tab?, input: AddressInput, text: String, row: SummitCore.Page?, word: String, newTab: Boolean) {
  if (tab == null || browser.selected !== tab || browser.hides(tab)) return
  val search = if (row == null && input.site != null) JSONArray(AddressNative.siteSearchURL(text)).getString(0) else ""
  input.leaveSite()
  // A command, a result and an open tab are not opened anywhere.
  val opens = newTab && text.isNotBlank() && (row == null || (row.command.isEmpty() && row.tabID == 0L))
  when {
    opens && search.isNotEmpty() -> browser.openBeside(search, tab)
    opens -> browser.goBeside(row?.url ?: word.ifEmpty { text }, tab, typed = row == null)
    row != null -> choosePage(browser, tab, row, text)
    search.isNotEmpty() -> browser.navigateResolved(tab, search)
    else -> browser.go(word.ifEmpty { text }, tab, typed = true)
  }
}

@Composable
@OptIn(androidx.compose.foundation.ExperimentalFoundationApi::class)
private fun AddressField(browser: Browser, tab: Tab?, input: AddressInput, modifier: Modifier, onFocus: (Boolean) -> Unit) {
  var focused by remember { mutableStateOf(false) }
  var value by remember(tab?.id) { mutableStateOf(TextFieldValue("")) }
  LaunchedEffect(input.completion) {
    val text = input.completion ?: return@LaunchedEffect
    input.completion = null
    value = TextFieldValue(text, TextRange(text.length))
    input.text = text
    input.selected = null
  }
  val focusManager = LocalFocusManager.current
  val requester = remember { FocusRequester() }
  val context = LocalContext.current
  var pasteMenu by remember(tab?.id) { mutableStateOf(false) }
  fun pasteAndGo() {
    pasteMenu = false
    if (tab == null || browser.selected !== tab || browser.hides(tab)) return
    val clip = context.getSystemService(android.content.ClipboardManager::class.java).primaryClip ?: return
    if (clip.itemCount != 1) return
    val text = clip.getItemAt(0).text?.toString()?.trim().orEmpty()
    if (text.isEmpty() || text.length > 65536 || text.any { it == '\n' || it == '\r' || it == '\u0000' }) return
    val link = SummitCore.webActionURL(text)
    if (link.isNotEmpty()) {
      if (!browser.focusPage()) focusManager.clearFocus()
      browser.navigateResolved(tab, link)
    } else {
      requester.requestFocus()
      value = TextFieldValue(text, TextRange(text.length))
      input.text = text
      input.selected = null
    }
  }
  // A locked private tab (#479) shows nothing of its site.
  val url = tab?.let(browser.offTheRecord::shownAddress).orEmpty().let { if (it == Browser.TOR_PAGE || (tab != null && browser.hides(tab))) "" else it }
  val blank = url.isEmpty() || url == "about:blank"
  // The address the field was given. While nothing is typed it follows the page that is shown; typed words stay.
  var given by remember(tab?.id) { mutableStateOf("") }
  LaunchedEffect(url, focused) {
    val text = if (blank) "" else url
    if (!focused || input.site != null || value.text != given || text == given) return@LaunchedEffect
    given = text
    value = TextFieldValue(text, TextRange(0, text.length))
    input.text = text
    input.selected = null
  }
  // The lock is the connection's (#415), not the address's: an error page for an https address has none.
  val connection = if (url.isEmpty()) null else tab?.connection
  val secure = connection?.secure == true && url.startsWith("https://")
  val notSecure = connection?.secure == false || (url.startsWith("http://") && url == tab?.url &&
    // Not for an address whose page is not there yet.
    !(tab?.loading == true && connection == null && url != tab.committedUrl))
  // An onion site's connection is end-to-end encrypted by Tor, http:// too.
  val onion = tab?.tor == true && runCatching { works.airos.summit.browser.TorNative.isOnionHost(android.net.Uri.parse(url).host.orEmpty()) }
    .getOrDefault(false)

  DisposableEffect(browser) {
    val take = { runCatching { requester.requestFocus() }; Unit }
    browser.addressFocus.take = take
    onDispose { if (browser.addressFocus.take === take) browser.addressFocus.take = null }
  }
  // From the Home screen or a tile the window may not be in front yet: the page would take the focus back (#951).
  val inFront = LocalWindowInfo.current.isWindowFocused
  LaunchedEffect(tab?.id, tab?.focusAddress, focused, inFront) {
    // A blank tab the person opened starts with the keyboard up. Ctrl+L while editing selects the address again, as
    // in Chrome: typing replaces it (it was added to what had been typed).
    if (tab != null && tab.focusAddress) {
      if (!inFront) return@LaunchedEffect
      if (browser.addressFocus.testDelay > 0) delay(browser.addressFocus.testDelay)
      if (focused) value = value.copy(selection = TextRange(0, value.text.length))
      else runCatching { requester.requestFocus() }
      tab.focusAddress = false
    } else if (focused) {
      // The keys that were typed meanwhile, once the field shows the address that they replace.
      withFrameNanos { }
      browser.addressFocus.arrived()
    } else browser.addressFocus.left()
  }

  val fieldColors = browser.extensions.themeFor(tab).colors
  val shape = RoundedCornerShape(22.dp)
  Row(
    modifier.height(44.dp).clip(shape).background((if (focused) fieldColors["toolbar_field_focus"] else null)?.let { Color(it) } ?: MaterialTheme.colorScheme.surfaceContainerHighest)
      .padding(horizontal = 12.dp),
    verticalAlignment = Alignment.CenterVertically,
  ) {
    if (tab?.visit != null && !focused) {
      Text("Off the record", style = MaterialTheme.typography.labelSmall, maxLines = 1,
        color = MaterialTheme.colorScheme.onSecondaryContainer,
        modifier = Modifier.clip(RoundedCornerShape(8.dp)).background(MaterialTheme.colorScheme.secondaryContainer)
          .padding(horizontal = 6.dp, vertical = 2.dp))
      Spacer(Modifier.width(6.dp))
    }
    if (!focused) tab?.container?.let { ContainerBadge(it) }
    if (tab?.tor == true && !focused) {
      // The Tor badge, as air/OS's Tor windows have.
      Text("Tor", style = MaterialTheme.typography.labelMedium, color = Color.White,
        modifier = Modifier.clip(RoundedCornerShape(8.dp)).background(Color(0xFF7D4698)).padding(horizontal = 6.dp, vertical = 1.dp))
      Spacer(Modifier.width(6.dp))
    }
    val badConnection = connection?.secure == false
    Icon(
      when {
        focused || url.isEmpty() -> SummitIcons.Search
        secure || onion -> SummitIcons.Lock
        notSecure -> SummitIcons.Warning
        else -> SummitIcons.Search
      },
      contentDescription = when {
        focused || url.isEmpty() -> null
        onion -> "Onion site: the connection is end-to-end encrypted by Tor"
        secure -> "Secure connection"
        notSecure -> "Not secure"
        else -> null
      },
      modifier = Modifier.size(16.dp).then(
        if (!focused && tab != null && (secure || notSecure) && !onion) Modifier.clickable { browser.connectionInfo = tab }
        else Modifier
      ),
      tint = when {
        onion -> Color(0xFFC9A3E6)
        badConnection && !focused -> MaterialTheme.colorScheme.error
        else -> MaterialTheme.colorScheme.onSurfaceVariant
      },
    )
    Spacer(Modifier.width(8.dp))
    if (focused) input.site?.let { (label, _) ->
      Text(label, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.labelMedium,
        color = MaterialTheme.colorScheme.onSecondaryContainer,
        modifier = Modifier.widthIn(max = 160.dp).clip(RoundedCornerShape(8.dp)).background(MaterialTheme.colorScheme.secondaryContainer)
          .clickable(onClickLabel = "Leave the site’s search") { input.leaveSite(back = true) }.padding(horizontal = 8.dp, vertical = 4.dp))
      Spacer(Modifier.width(8.dp))
    }
    fun go() {
      // Focus goes to the page. Clearing it instead would hand it straight
      // back to this field, the window's first focusable view (and the
      // page's view is inside this Compose hierarchy, so clearing Compose's
      // focus clears the page's too).
      val text = value.text
      val preferred = input.rows.firstOrNull { it.preferred }?.takeIf { input.rowsFor == text && input.site == null }
      // Before the focus goes: the field leaves the site's search with it.
      if (preferred == null) submitAddress(browser, tab, input, text)
      if (!browser.focusPage()) focusManager.clearFocus()
      if (preferred != null) choosePage(browser, tab, preferred, text)
    }
    Box(Modifier.weight(1f), contentAlignment = Alignment.CenterStart) {
      BasicTextField(
        value = value,
        onValueChange = {
          value = it
          input.text = it.text
          input.selected = null
        },
        singleLine = true,
        textStyle = MaterialTheme.typography.bodyLarge.copy(color = fieldColors["toolbar_field_text"]?.let { Color(it) } ?: MaterialTheme.colorScheme.onSurface),
        cursorBrush = SolidColor(MaterialTheme.colorScheme.primary),
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, imeAction = ImeAction.Go, autoCorrectEnabled = false),
        keyboardActions = KeyboardActions(onGo = { go() }),
        modifier = Modifier.fillMaxWidth().focusRequester(requester)
          .appendTextContextMenuComponents {
            item("summit.pasteAndGo", "Paste and Go") { close(); pasteAndGo() }
          }.onPreviewKeyEvent { event ->
            val key = event.nativeKeyEvent
            if (key.action != android.view.KeyEvent.ACTION_DOWN) return@onPreviewKeyEvent false
            val rows = input.rows
            when (key.keyCode) {
              // Esc leaves the address as it was, as in Chrome (a hardware keyboard has no Back key to do it).
              android.view.KeyEvent.KEYCODE_ESCAPE -> {
                if (input.selected != null) input.selected = null
                else if (!browser.focusPage()) focusManager.clearFocus()
                true
              }
              // As on the desktops (#1365).
              android.view.KeyEvent.KEYCODE_FORWARD_DEL -> {
                val row = input.selected ?: return@onPreviewKeyEvent false
                if (!key.isShiftPressed || tab == null) return@onPreviewKeyEvent false
                if (suggestionChoices(tab, row)?.second == true) removeSuggestion(browser, tab, input, row)
                true
              }
              android.view.KeyEvent.KEYCODE_TAB -> !key.isShiftPressed && tab?.tor != true && input.enterSite(tab?.private == true)
              android.view.KeyEvent.KEYCODE_DEL -> {
                if (input.site == null || value.text.isNotEmpty()) return@onPreviewKeyEvent false
                input.leaveSite(back = true)
                true
              }
              android.view.KeyEvent.KEYCODE_DPAD_DOWN, android.view.KeyEvent.KEYCODE_DPAD_UP -> {
                if (rows.isEmpty()) return@onPreviewKeyEvent false
                val next = key.keyCode == android.view.KeyEvent.KEYCODE_DPAD_DOWN
                val position = input.selected?.let { rows.indexOf(it) } ?: -1
                val index = (position + (if (next) 2 else rows.size)) % (rows.size + 1) - 1
                input.selected = rows.getOrNull(index)
                true
              }
              // After the letters typed before it: they come from the input method, and the key can overtake them.
              android.view.KeyEvent.KEYCODE_ENTER, android.view.KeyEvent.KEYCODE_NUMPAD_ENTER -> browser.later {
                // Ctrl: www. and .com around one word; Alt: in a new tab (#824). The two go together.
                if (!focused) return@later
                val text = value.text
                val chosen = input.selected
                if (chosen == null && !key.isCtrlPressed && !key.isAltPressed) return@later go()
                val word = if (key.isCtrlPressed && chosen == null && input.site == null) JSONArray(AddressNative.wordAddress(text)).getString(0) else ""
                val row = chosen ?: input.rows.firstOrNull { it.preferred }
                  ?.takeIf { word.isEmpty() && input.rowsFor == text && input.site == null }
                // A command may open a panel, which then takes the focus. An address loads first: the page that goes
                // away would else get the focus, with the keyboard for its own field.
                val command = row?.command.orEmpty().isNotEmpty()
                if (!command) enterAddress(browser, tab, input, text, row, word, newTab = key.isAltPressed)
                if (!browser.focusPage()) focusManager.clearFocus()
                if (command) enterAddress(browser, tab, input, text, row, word, newTab = false)
              }.let { true }
              else -> false
            }
          }.onFocusChanged { state ->
            if (state.isFocused == focused) return@onFocusChanged
            focused = state.isFocused
            input.leaveSite()
            onFocus(focused)
            value = if (focused) {
              // The tab's address now (this handler can run before a recomposition).
              val current = if (tab != null && browser.hides(tab)) "" else tab?.url.orEmpty()
              val text = if (current == "about:blank") "" else current
              given = text
              TextFieldValue(text, TextRange(0, text.length))
            } else TextFieldValue("")
            input.rows = emptyList()
            input.selected = null
            input.text = value.text
          },
      )
      if (!focused) {
        // The site, as Safari and air/OS Mobile show it; the whole address while editing.
        // An extension's page has no site: its title, as Firefox for Android shows it.
        val field = Modifier.fillMaxWidth().combinedClickable(onClick = { requester.requestFocus() },
          onLongClick = { pasteMenu = true })
        val label = when {
          browser.privateLocked && tab?.private == true -> "Private tab"
          tab != null && browser.hides(tab) -> "Locked space"
          // A page that opened this tab can write into it before the next page arrives.
          blank && tab?.openerId != 0L && tab != null -> "about:blank"
          blank -> "Search or enter address"
          SummitCore.isExtensionPageURL(url) -> tab?.title.orEmpty().ifEmpty { "Extension" }
          else -> null
        }
        if (label != null) Text(label, maxLines = 1, overflow = TextOverflow.Ellipsis,
          color = if (blank) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.onSurface,
          style = MaterialTheme.typography.bodyLarge, modifier = field)
        else SiteAddress(url, field)
        DropdownMenu(expanded = pasteMenu, onDismissRequest = { pasteMenu = false }) {
          DropdownMenuItem(text = { Text("Paste and Go") }, onClick = { pasteAndGo() })
        }
      }
    }
    if (!focused && tab != null && tab.onionLocation.isNotEmpty()) {
      // Onion-Location: the site has a .onion address (in this Tor tab, or in a new one).
      Text(".onion", style = MaterialTheme.typography.labelMedium, color = Color.White,
        modifier = Modifier.clip(RoundedCornerShape(8.dp)).background(Color(0xFF7D4698))
          .clickable(onClickLabel = "This site has a .onion address") { browser.openOnionLocation(tab) }
          .padding(horizontal = 6.dp, vertical = 2.dp))
      Spacer(Modifier.width(4.dp))
    }
    if (!focused && tab != null && tab.readerAvailable) {
      // Reader view (#639), as the desktops' book button.
      IconButton(onClick = { browser.reader.toggle(tab) }, modifier = Modifier.size(44.dp)) {
        Icon(SummitIcons.Article, if (tab.readerActive) "Leave Reader view" else "Reader view", modifier = Modifier.size(18.dp),
          tint = if (tab.readerActive) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant)
      }
    }
    if (!focused && tab != null) CaptureButton(tab)
    if (!focused && tab != null && url.startsWith("http")) ShieldButton(browser, tab)
    if (focused && value.text.isNotEmpty()) {
      IconButton(onClick = {
        value = TextFieldValue("")
        input.text = ""
        input.selected = null
      }, modifier = Modifier.size(44.dp)) {
        Icon(SummitIcons.Close, "Clear", modifier = Modifier.size(16.dp))
      }
    }
  }
}

/** Keep a clipped site name from reading as another host (#1332). */
@Composable
private fun SiteAddress(url: String, modifier: Modifier) {
  val style = MaterialTheme.typography.bodyLarge
  val measure = rememberTextMeasurer()
  val address = remember(url) { SummitCore.displayAddress(url) }
  val authority = remember(url) { SummitCore.shortAddress(url).substringBefore('/').substringBefore('?').substringBefore('#') }
  BoxWithConstraints(modifier.clearAndSetSemantics { contentDescription = address }) {
    val width = constraints.maxWidth
    val shown = remember(authority, width, style, measure) {
      SummitCore.hostForRoom(authority) { measure.measure(it, style, softWrap = false, maxLines = 1).size.width <= width }
    }
    Text(shown, maxLines = 1, overflow = TextOverflow.MiddleEllipsis,
      color = MaterialTheme.colorScheme.onSurface, style = style)
  }
}

private fun choosePage(browser: Browser, tab: Tab?, page: SummitCore.Page, typed: String) {
  if (tab == null || browser.selected !== tab) return
  if (browser.hides(tab)) {
    if (page.command.isEmpty() && page.tabID == 0L) browser.go(page.url, besideLocked(browser, tab))
    return
  }
  if (page.command.isNotEmpty()) browser.commands.run(tab, page, typed)
  else if (page.tabID == 0L) browser.go(page.url, tab)
  else browser.peers(tab).firstOrNull { it.id == page.tabID }?.let { browser.select(it) }
}

@Composable
private fun Suggestions(browser: Browser, tab: Tab?, input: AddressInput) {
  val typed = input.text
  val focusManager = LocalFocusManager.current
  // Serialize only when the open tabs change, independently of each keystroke.
  val tabs by remember(tab, typed.isBlank()) {
    derivedStateOf {
      if (tab == null || typed.isBlank()) "[]" else JSONArray().apply {
        browser.peers(tab).forEachIndexed { index, other ->
          if (other !== tab && other.container == tab.container) put(JSONObject().put("id", other.id).put("url", other.url)
            // A tab's own name is found too (#712), and so is the page's title.
            .put("title", if (other.name.isEmpty()) other.title else listOf(other.name, other.title).filter { it.isNotBlank() }.joinToString(" · "))
            .put("label", "Tab ${index + 1}"))
        }
      }.toString()
    }
  }
  val page = tab != null && tab.live && (tab.url.startsWith("https://") || tab.url.startsWith("http://"))
  val matches = remember(typed, tabs, tab?.id, input.site, page, browser.ownHistories, input.removed) {
    if (typed.isBlank()) null
    else SummitCore.match(input.site?.let { it.second + " " + typed } ?: typed, 8, false, tabs, tab?.private == true, tab?.tor == true,
      browser.commands.supported, page, input.site != null, tab?.containerId ?: 0)
  }
  // Tab's work on a keyboard: search the site whose name is typed (#721).
  val hint = remember(typed, matches, input.site) {
    input.hintFor = ""
    if (matches == null || input.site != null || tab?.tor == true) return@remember ""
    // The desktops complete a visited site's address in the field; here it is only in the list.
    val visited = matches.pages.firstOrNull { it.tabID == 0L && !it.search && it.command.isEmpty() }?.let { android.net.Uri.parse(it.url).host }?.removePrefix("www.")?.removePrefix("m.")
      ?.takeIf { typed.length > 2 && it.startsWith(typed, ignoreCase = true) }
    listOfNotNull(typed, visited).firstNotNullOfOrNull { name ->
      JSONArray(AddressNative.siteSearchHint(name, tab?.private == true)).getString(0).ifEmpty { null }?.also { input.hintFor = name }
    }.orEmpty()
  }
  // Insert late searches after pages unless a selected row would move.
  val suggestions = browser.searchSuggestions
  LaunchedEffect(typed, tab?.id, input.site) { suggestions.typed(tab, typed, input.site != null) }
  DisposableEffect(suggestions) { onDispose { suggestions.stop() } }
  val own = matches?.pages.orEmpty()
  val late = matches?.late ?: own.size
  val insertAt = if (input.selected?.let { own.indexOf(it) >= late } == true) own.size else late
  val pages = own.toMutableList().apply {
    if (suggestions.rowsFor == typed) addAll(insertAt, suggestions.rows.filter { row ->
      !row.title.equals(typed, ignoreCase = true) && own.none { it.url == row.url }
    })
  }
  // Keep the selected identity until the next edit, even if a matching tab closes.
  SideEffect {
    input.rows = pages
    input.rowsFor = typed
  }
  Surface(tonalElevation = 2.dp, modifier = Modifier.fillMaxWidth()) {
    LazyColumn(Modifier.fillMaxWidth().heightIn(max = 360.dp)) {
      pages.firstOrNull { it.preferred }?.let { page -> item { PageSuggestion(browser, tab, input, page, typed) } }
      if (typed.isNotBlank()) {
        if (pages.none { it.preferred }) item {
          SuggestionRow(SummitIcons.Search, matches?.go?.first?.takeIf { input.site == null } ?: typed,
            input.site?.first ?: matches?.go?.second ?: "Search or go") {
            submitAddress(browser, tab, input, typed)
            focusManager.clearFocus()
          }
        }
        if (hint.isNotEmpty()) item {
          SuggestionRow(SummitIcons.Search, hint, "Type what to look for there") { input.enterSite(tab?.private == true) }
        }
        items(matches?.bangs.orEmpty().takeIf { input.site == null }.orEmpty(), key = { "!" + it.trigger }) { bang ->
          SuggestionRow(SummitIcons.Search, "!" + bang.trigger, bang.name + " · " + bang.host) { input.completion = bang.fill + " " }
        }
      }
      items(pages.filter { !it.preferred }, key = { if (it.tabID != 0L) it.tabID else it.command + " " + it.search + " " + it.url }) { page ->
        PageSuggestion(browser, tab, input, page, typed)
      }
      if (tab != null && input.site == null && !matches?.engines.isNullOrEmpty()) {
        item {
          Row(Modifier.horizontalScroll(rememberScrollState()), verticalAlignment = Alignment.CenterVertically) {
            Text("Search with", Modifier.padding(start = 16.dp), style = MaterialTheme.typography.labelMedium)
            matches?.engines?.forEach { engine ->
              TextButton(onClick = {
                if (browser.selected === tab && !tab.tor && !browser.hides(tab)) {
                  val url = SummitCore.searchOnce(engine.id, typed, tab.private)
                  if (url.isNotEmpty()) {
                    if (!browser.focusPage()) focusManager.clearFocus()
                    browser.navigateResolved(tab, url)
                  }
                }
              }) { Text(engine.name) }
            }
          }
        }
      }

    }
  }
}

/** What a row can lose (#1365): its site, "" when that cannot be left out, and whether the history has it; null for a row that is no page. */
private fun suggestionChoices(tab: Tab, page: SummitCore.Page): Pair<String, Boolean>? {
  // A private or Tor tab writes nothing down.
  if (tab.private || tab.tor || page.command.isNotEmpty() || page.search || page.site || page.tabID != 0L) return null
  val found = JSONArray(AddressNative.suggestionOf(page.url, tab.containerId))
  return (found.getString(0) to found.getBoolean(1)).takeIf { it.first.isNotEmpty() || it.second }
}

private fun removeSuggestion(browser: Browser, tab: Tab, input: AddressInput, page: SummitCore.Page) {
  browser.privacy.removeHistory(page.url, if (tab.container in browser.ownHistories) tab.containerId else 0)
  input.selected = null
  input.removed++
}

/** A page, an open tab, or a browser command that matches what is typed. */
@Composable
private fun PageSuggestion(browser: Browser, tab: Tab?, input: AddressInput, page: SummitCore.Page, typed: String) {
  val focusManager = LocalFocusManager.current
  val detail = when {
    page.command == "=" -> "Copy the result"
    page.command.startsWith("settings:") -> "Settings"
    page.command.isNotEmpty() -> "Command"
    page.site -> "Site of the e-mail address"
    page.search -> page.label
    page.tabID != 0L -> "Switch to " + page.label + " · " + SummitCore.shortAddress(page.url)
    else -> SummitCore.shortAddress(page.url)
  }
  var choices by remember(page.url) { mutableStateOf<Pair<String, Boolean>?>(null) }
  fun never() {
    val site = tab?.let { suggestionChoices(it, page) }?.first.orEmpty()
    if (site.isNotEmpty()) {
      AddressNative.neverSuggest(page.url, true)
      SummitCore.save()
      input.removed++
      browser.showBarMessage(Browser.BarMessage("$site is no longer suggested", "Undo", typing = true) {
        AddressNative.neverSuggest(site, false)
        SummitCore.save()
        input.removed++
      })
    }
  }
  Box(if (input.selected == page || input.selected == null && page.preferred) Modifier.background(MaterialTheme.colorScheme.secondaryContainer) else Modifier) {
    SuggestionRow(when {
      page.command.startsWith("settings:") -> SummitIcons.Settings
      page.command.isNotEmpty() -> SummitIcons.ChevronRight
      page.bookmark -> SummitIcons.Star
      page.site || page.search -> SummitIcons.Search
      else -> SummitIcons.Reload
    }, page.title.ifBlank { page.url }, detail,
      // A command has no text to go on with, an open tab is there already, and what is typed is in the field.
      onEdit = if (page.command.isNotEmpty() || page.tabID != 0L || page.title == typed) null else ({ input.completion = if (page.search) page.title else page.url }),
      onOptions = if (tab == null || page.command.isNotEmpty() || page.search || page.site || page.tabID != 0L) null else ({ choices = suggestionChoices(tab, page) }),
      onRemove = { if (tab != null && suggestionChoices(tab, page)?.second == true) removeSuggestion(browser, tab, input, page) },
      onNever = { if (tab != null) never() }) {
      if (!browser.focusPage()) focusManager.clearFocus()
      choosePage(browser, tab, page, typed)
    }
    val (site, visited) = choices ?: ("" to false)
    // The field keeps the focus and the keyboard.
    DropdownMenu(expanded = choices != null, onDismissRequest = { choices = null }, properties = androidx.compose.ui.window.PopupProperties(focusable = false)) {
      if (visited) DropdownMenuItem(text = { Text("Remove from history") }, onClick = {
        choices = null
        if (tab != null) removeSuggestion(browser, tab, input, page)
      })
      if (site.isNotEmpty()) DropdownMenuItem(text = { Text("Never suggest $site") }, onClick = {
        choices = null
        never()
      })
    }
  }
}

@OptIn(androidx.compose.foundation.ExperimentalFoundationApi::class)
@Composable
private fun SuggestionRow(icon: ImageVector, title: String, subtitle: String, onEdit: (() -> Unit)? = null,
  onOptions: (() -> Unit)? = null, onRemove: () -> Unit = {}, onNever: () -> Unit = {}, onClick: () -> Unit) {
  Row(Modifier.fillMaxWidth().combinedClickable(onClick = onClick, onLongClick = onOptions, onLongClickLabel = if (onOptions == null) null else "Options")
    // The menu keeps the keyboard's focus in the field, and a screen reader wouldn't go to it.
    .semantics { if (onOptions != null) customActions = listOf(CustomAccessibilityAction("Remove from history") { onRemove(); true },
      CustomAccessibilityAction("Never suggest this site") { onNever(); true }) }.padding(start = 16.dp, end = if (onEdit == null) 16.dp else 4.dp)
    .heightIn(min = 56.dp).padding(vertical = if (onEdit == null) 10.dp else 4.dp),
    verticalAlignment = Alignment.CenterVertically) {
    Icon(icon, null, Modifier.size(18.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
    Spacer(Modifier.width(14.dp))
    Column(Modifier.weight(1f)) {
      Text(title, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyLarge)
      Text(subtitle, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    // Puts the text in the field to go on typing after it (#1374).
    if (onEdit != null) ToolIcon(SummitIcons.Insert, "Edit $title", onClick = onEdit)
  }
}

@Composable
private fun BottomBar(browser: Browser, tab: Tab?, onTabs: () -> Unit, onLibrary: () -> Unit, onMenu: () -> Unit) {
  Column {
    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
    Row(Modifier.fillMaxWidth().height(52.dp), horizontalArrangement = Arrangement.SpaceEvenly,
      verticalAlignment = Alignment.CenterVertically) {
      HistoryButton(browser, tab, forward = false)
      HistoryButton(browser, tab, forward = true)
      ShareButton(browser, tab)
      ToolIcon(SummitIcons.Bookmarks, "Bookmarks and history", onClick = onLibrary)
      TabCountButton(browser, tab, onTabs)
      ToolIcon(SummitIcons.More, "Menu", onClick = onMenu)
    }
  }
}

/** Share goes straight to Android's share sheet; everything else is in the ⋮ menu (MainMenu). */
@Composable
private fun ShareButton(browser: Browser, tab: Tab?) {
  val context = LocalContext.current
  ToolIcon(SummitIcons.Share, "Share", enabled = canShare(browser, tab)) { tab?.let { sharePage(context, browser, it) } }
}

@Composable
fun ToolIcon(icon: ImageVector, description: String, enabled: Boolean = true, onClick: () -> Unit) {
  IconButton(onClick = onClick, enabled = enabled) {
    Icon(icon, contentDescription = description, modifier = Modifier.size(22.dp))
  }
}

@Composable
private fun TabCountButton(browser: Browser, tab: Tab?, onClick: () -> Unit) {
  val count = browser.windowTabs.count { it.private == (tab?.private == true) }
  val label = if (count == 1) "1 tab" else "$count tabs"
  // What a swipe over the toolbar does (ToolbarSwipe), for screen readers and switches.
  val steps = if (tab == null) emptyList() else listOf("Next tab" to 1, "Previous tab" to -1).mapNotNull { (name, step) ->
    neighbor(browser, tab, step)?.let { CustomAccessibilityAction(name) { browser.select(it); true } }
  }
  IconButton(onClick = onClick, modifier = Modifier.semantics {
    contentDescription = label
    customActions = steps
  }) {
    Box(
      Modifier.size(22.dp).border(1.8.dp, MaterialTheme.colorScheme.onSurface, RoundedCornerShape(5.dp)),
      contentAlignment = Alignment.Center,
    ) {
      // Part of the icon, so the size of the icon's box whatever the font size. With the theme's style its line
      // height grew with the font size, the number was drawn below the box and clipped: at Android's largest, an
      // empty box.
      Text(if (count > 99) ":D" else count.toString(), maxLines = 1, softWrap = false,
        style = androidx.compose.ui.text.TextStyle(fontSize = with(LocalDensity.current) { 11.dp.toSp() },
          fontWeight = FontWeight.Bold),
        modifier = Modifier.clearAndSetSemantics { })
    }
  }
}

@Composable
internal fun tabColor(tab: Tab, current: Boolean) = when {
  current -> MaterialTheme.colorScheme.secondaryContainer
  tab.highlighted -> MaterialTheme.colorScheme.surfaceContainerHighest
  else -> MaterialTheme.colorScheme.surfaceContainer
}

/** Tablets: the row of tabs under the toolbar. */
@OptIn(androidx.compose.foundation.ExperimentalFoundationApi::class)
@Composable
private fun TabStrip(browser: Browser) {
  val selected = browser.selected
  val tabs = browser.shownTabs.filter { it.private == (selected?.private == true) }
  val scroll = rememberScrollState()
  val density = LocalDensity.current
  BoxWithConstraints(Modifier.fillMaxWidth().height(44.dp)) {
    // The tabs share the width, between 120 and 220 dp each, as desktop
    // browsers' do; past that the strip scrolls, keeping the selected tab in view.
    val tabWidth = ((maxWidth - 12.dp) / tabs.size.coerceAtLeast(1)).coerceIn(120.dp, 220.dp)
    val selectedIndex = tabs.indexOf(selected)
    val reorder = rememberTabReorder(browser)
    LaunchedEffect(selectedIndex, tabWidth, tabs.size) {
      // Not while a tab is dragged past the selected one, which would pull the strip from under the finger.
      if (selectedIndex >= 0 && reorder.tab == null) {
        val start = with(density) { (tabWidth * selectedIndex).roundToPx() }
        val end = start + with(density) { tabWidth.roundToPx() }
        val visible = scroll.value..(scroll.value + scroll.viewportSize)
        if (start < visible.first) scroll.animateScrollTo(start)
        else if (end > visible.last) scroll.animateScrollTo(end - scroll.viewportSize)
      }
    }
    // A long press and drag moves a tab along the strip; without a drag it opens the tab's menu, as the tab switcher's
    // ⋮ and the vertical tabs' long press do.
    val tabWidthPx = with(density) { tabWidth.toPx() }
    val leading = with(density) { 6.dp.toPx() }
    reorder.tabs = { browser.shownTabs.filter { it.private == (browser.selected?.private == true) } }
    reorder.columns = Int.MAX_VALUE
    reorder.step = Offset(tabWidthPx, 1f)
    TabReorderScroll(reorder, scroll, vertical = false, extent = tabWidthPx, viewport = { scroll.viewportSize }) {
      reorder.tab?.let { leading + reorder.tabs().indexOf(it) * tabWidthPx + reorder.offset.x - scroll.value }
    }
    Row(
      Modifier.fillMaxWidth().fillMaxHeight().horizontalScroll(scroll).padding(horizontal = 6.dp),
      verticalAlignment = Alignment.CenterVertically,
    ) {
      for (tab in tabs) key(tab.id) {
        val current = tab === selected
        var menu by remember { mutableStateOf(false) }
        val lifted = reorder.tab === tab
        Box(if (lifted) Modifier.zIndex(1f) else Modifier) {
          Row(
            Modifier.width(tabWidth)
              .offset { IntOffset(if (lifted) reorder.offset.x.roundToInt() else 0, 0) }
              .padding(horizontal = 2.dp).height(40.dp)
              .then(if (lifted) Modifier.shadow(6.dp, RoundedCornerShape(8.dp)) else Modifier)
              .clip(RoundedCornerShape(8.dp))
              .background(tabColor(tab, current))
              .containerMark(tab.container)
              .groupLine(tab)
              .clickable(role = androidx.compose.ui.semantics.Role.Tab) { browser.select(tab) }
              .tabReorder(reorder, tab, back = "Move tab left", forward = "Move tab right") { menu = true }
              .padding(start = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
          ) {
            if (tab.pinned) PinnedIcon(browser, tab, androidx.compose.ui.unit.DpSize(32.dp, 40.dp)) {
              Icon(SummitIcons.Pin, "Pinned", Modifier.padding(end = 4.dp).size(14.dp))
            }
            GroupChip(browser, tab, Modifier.padding(end = 6.dp))
            if (tab.emblem.isNotEmpty()) TabEmblem(tab.emblem, 16.dp, Modifier.padding(end = 4.dp))
            Text(tab.displayTitle, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.labelLarge,
              modifier = Modifier.weight(1f))
            CaptureMark(tab, Modifier.size(14.dp))
            if (tab.playingAudio) Icon(SummitIcons.Audio, "Playing audio", Modifier.size(14.dp))
            IconButton(onClick = { browser.close(tab) }, modifier = Modifier.size(40.dp)) {
              Icon(SummitIcons.Close, "Close tab", Modifier.size(14.dp))
            }
          }
          DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
            TabMenuItems(browser, tab, dismiss = { menu = false }, onOpen = { browser.select(tab) })
          }
        }
      }
    }
  }
}

@Composable
fun SheetAction(label: String, destructive: Boolean = false, onClick: () -> Unit) {
  TextButton(onClick = onClick, modifier = Modifier.fillMaxWidth().padding(horizontal = 8.dp)) {
    Text(label, modifier = Modifier.fillMaxWidth(), style = MaterialTheme.typography.bodyLarge,
      color = if (destructive) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface)
  }
}

/**
 * A long press on a link, an image, a video or a field: what to do with it. Links open in a new tab behind this one (a private
 * tab's in a private tab), as in Safari and Chrome for Android.
 */
@Composable
private fun PageContextMenu(browser: Browser, request: Browser.ContextMenu) {
  val context = LocalContext.current
  val menu = request.menu
  val tab = request.tab
  val done = {
    browser.contextMenu = null
    browser.extensions.contextMenuClosed()
  }
  var choosingContainer by remember(request) { mutableStateOf(false) }
  if (choosingContainer) {
    ContainerPicker(link = true, outside = tab.container != null, dismiss = done) { container ->
      done()
      if (tab in browser.tabs) browser.newTab(menu.linkUrl, after = tab, container = container)
    }
    return
  }
  var sending by remember(request) { mutableStateOf(false) }
  if (sending) {
    SendToDevice(browser, menu.linkUrl, menu.linkText.trim(), done)
    return
  }
  fun copy(label: String, text: String) = works.airos.summit.browser.Clips.put(context, label, text)
  fun share(text: String) {
    val send = Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, text)
    context.startActivity(Intent.createChooser(send, null))
  }
  val subject = menu.linkUrl.ifEmpty { menu.imageUrl.ifEmpty { menu.mediaUrl.ifEmpty { tab.title } } }
  val title = menu.linkText.trim().takeIf { it.isNotEmpty() && it != subject }
  BottomSheet(done) {
    Column(Modifier.verticalScroll(androidx.compose.foundation.rememberScrollState())) {
      Column(Modifier.padding(horizontal = 16.dp, vertical = 8.dp).semantics(mergeDescendants = true) { heading() }) {
        if (title != null) Text(title, maxLines = 2, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.titleMedium)
        Text(subject, maxLines = 2, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyMedium,
          color = MaterialTheme.colorScheme.onSurfaceVariant)
      }
      if (menu.isEditable) {
        HorizontalDivider()
        for ((command, label, icon) in listOf(
          Triple(WPEContextMenu.Command.CUT, "Cut", SummitIcons.Remove),
          Triple(WPEContextMenu.Command.COPY, "Copy", SummitIcons.Copy),
          Triple(WPEContextMenu.Command.PASTE, "Paste", SummitIcons.Article),
          Triple(WPEContextMenu.Command.SELECT_ALL, "Select all", SummitIcons.Check),
        )) if (menu.has(command)) MenuRow(icon, label) { done(); tab.page?.runContextCommand(command) }
      }
      if (menu.linkUrl.isNotEmpty()) {
        val url = menu.linkUrl
        val page = !browser.externalLinks.isOne(url)
        HorizontalDivider()
        if (page) MenuRow(SummitIcons.Add, "Open in new tab") {
          done()
          browser.newTab(url, private = tab.private, select = false, after = tab, tor = tab.tor)
        } else MenuRow(SummitIcons.Forward, "Open in another app") { done(); browser.externalLinks.chosen(tab, url) }
        if (!tab.private && (url.startsWith("https://") || url.startsWith("http://")))
          MenuRow(SummitIcons.Layers, "Open in container…") { choosingContainer = true }
        if (browser.previewTarget(tab, url).isNotEmpty()) MenuRow(SummitIcons.Search, "Preview Link") { done(); browser.previewLink(tab, url) }
        if (page && !tab.private) MenuRow(SummitIcons.Private, "Open in private tab") { done(); browser.newTab(url, private = true, select = true) }
        if (page && !tab.tor && browser.torAvailable) MenuRow(SummitIcons.Onion, "Open in Tor tab") { done(); browser.newTorTab(url) }
        HorizontalDivider()
        val copied = browser.privacy.copiedAddress(tab, url)
        MenuRow(SummitIcons.Link, "Copy link") { done(); copy("Link", copied) }
        browser.privacy.otherAddress(tab, url)?.let { (original, other) ->
          MenuRow(SummitIcons.Copy, if (original) "Copy original link" else "Copy clean link") { done(); copy("Link", other) }
        }
        if (menu.linkText.isNotBlank()) MenuRow(SummitIcons.Article, "Copy link text") { done(); copy("Link text", menu.linkText.trim()) }
        MenuRow(SummitIcons.Share, "Share link") { done(); share(copied) }
        if (browser.deviceTabs.offered(tab, url)) MenuRow(SummitIcons.Send, "Send link to device…") { sending = true }
        if (page) MenuRow(SummitIcons.Download, "Download link") { done(); browser.downloadFromPage(tab, url) }
      }
      if (menu.imageUrl.isNotEmpty()) {
        val url = menu.imageUrl
        HorizontalDivider()
        MenuRow(SummitIcons.Add, "Open image in new tab") {
          done()
          browser.newTab(url, private = tab.private, select = false, after = tab, tor = tab.tor)
        }
        if (menu.has(WPEContextMenu.Command.COPY_IMAGE))
          MenuRow(SummitIcons.Copy, "Copy image") { done(); tab.page?.runContextCommand(WPEContextMenu.Command.COPY_IMAGE) }
        MenuRow(SummitIcons.Link, "Copy image address") { done(); copy("Image", url) }
        MenuRow(SummitIcons.Share, "Share image") { done(); share(url) }
        MenuRow(SummitIcons.Download, "Download image") { done(); browser.downloadFromPage(tab, url) }
      }
      if (menu.mediaUrl.isNotEmpty() && !menu.mediaUrl.startsWith("blob:")) {
        val url = menu.mediaUrl
        HorizontalDivider()
        MenuRow(SummitIcons.Link, "Copy video address") { done(); copy("Video", url) }
        MenuRow(SummitIcons.Download, "Download video") { done(); browser.downloadFromPage(tab, url) }
      }
      for (extensionMenu in request.extensionMenus) {
        HorizontalDivider()
        Column(Modifier.padding(horizontal = 16.dp)) {
          Text(extensionMenu.name, Modifier.padding(top = 8.dp).semantics { heading() },
            style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary)
          ExtensionMenuItems(extensionMenu.items, depth = 0) { token ->
            // Extensions receive menus.onClicked before menus.onHidden.
            browser.extensions.performContextMenuItem(token)
            done()
          }
        }
      }
      HorizontalDivider()
      MenuRow(SummitIcons.Close, "Cancel", onClick = done)
    }
  }
}

/** An extension's items of the long-press menu; a submenu's items follow its title, indented. */
@Composable
private fun ExtensionMenuItems(items: List<works.airos.summit.extensions.Extensions.MenuItem>, depth: Int,
  choose: (Long) -> Unit) {
  for (item in items) {
    val indent = Modifier.padding(start = (depth * 16).dp)
    if (item.separator) {
      HorizontalDivider(indent.padding(vertical = 4.dp), color = MaterialTheme.colorScheme.outlineVariant)
      continue
    }
    val submenu = item.items.isNotEmpty()
    val enabled = item.enabled
    val clickable = if (!submenu && enabled) Modifier.clickable { choose(item.token) } else Modifier
    Row(indent.fillMaxWidth().then(clickable).padding(vertical = if (submenu) 10.dp else 14.dp),
      horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
      item.icon?.let { Image(it.asImageBitmap(), contentDescription = null, modifier = Modifier.size(16.dp)) }
      val label = if (item.checkable && item.checked) "\u2713 ${item.title}" else item.title
      val color = if (submenu) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.onSurface
      Text(label, style = if (submenu) MaterialTheme.typography.bodyMedium else MaterialTheme.typography.bodyLarge,
        color = if (enabled) color else color.copy(alpha = 0.38f))
    }
    if (submenu) ExtensionMenuItems(item.items, depth + 1, choose)
  }
}

/** Find on Page: the text, how many matches, previous/next and Done (in place of the bottom bar). */
@Composable
private fun FindBar(browser: Browser) {
  var value by remember { mutableStateOf(TextFieldValue("")) }
  val text = value.text
  val requester = remember { FocusRequester() }
  LaunchedEffect(browser.findRequests) {
    value = value.copy(selection = TextRange(0, value.text.length))
    runCatching { requester.requestFocus() }
  }
  Column {
    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
    Row(Modifier.fillMaxWidth().height(56.dp).padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
      BasicTextField(
        value = value,
        onValueChange = {
          val changed = it.text != value.text
          value = it
          if (changed) browser.find(it.text)
        },
        singleLine = true,
        textStyle = MaterialTheme.typography.bodyLarge.copy(color = MaterialTheme.colorScheme.onSurface),
        cursorBrush = SolidColor(MaterialTheme.colorScheme.primary),
        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
        keyboardActions = KeyboardActions(onSearch = { browser.findNext(true) }),
        modifier = Modifier.weight(1f).clip(RoundedCornerShape(18.dp))
          .background(MaterialTheme.colorScheme.surfaceContainerHighest).padding(horizontal = 14.dp, vertical = 9.dp)
          .focusRequester(requester).onPreviewKeyEvent { event ->
            val key = event.nativeKeyEvent
            if (key.action != android.view.KeyEvent.ACTION_DOWN || key.keyCode != android.view.KeyEvent.KEYCODE_ESCAPE) return@onPreviewKeyEvent false
            browser.endFind()
            browser.focusPage()
            true
          },
      )
      val matches = browser.findMatches ?: 0
      Text(
        when {
          text.isEmpty() -> ""
          matches == 0 -> "No matches"
          browser.findIndex >= 0 -> "${browser.findIndex + 1} of $matches${if (browser.findMore) "+" else ""}"
          browser.findMore -> "$matches+ matches"
          matches == 1 -> "1 match"
          else -> "$matches matches"
        },
        style = MaterialTheme.typography.labelMedium,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(horizontal = 8.dp),
      )
      IconButton(onClick = { browser.findNext(false) }, enabled = matches > 0) {
        Icon(SummitIcons.Back, "Previous match", Modifier.size(20.dp).rotate(90f))
      }
      IconButton(onClick = { browser.findNext(true) }, enabled = matches > 0) {
        Icon(SummitIcons.Back, "Next match", Modifier.size(20.dp).rotate(-90f))
      }
      TextButton(onClick = { browser.endFind() }) { Text("Done") }
    }
  }
}

/**
 * Text fields in private tabs ask the keyboard not to learn what is typed (#479), as Chrome's and Firefox's incognito
 * keyboards: EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING, which Compose's keyboard options cannot set.
 */
@OptIn(androidx.compose.ui.ExperimentalComposeUiApi::class)
@Composable
internal fun IncognitoKeyboard(private: Boolean, content: @Composable () -> Unit) {
  // Always the same tree, so that switching between normal and private tabs keeps the fields and the page's view.
  val incognito by androidx.compose.runtime.rememberUpdatedState(private)
  androidx.compose.ui.platform.InterceptPlatformTextInput(
    interceptor = { request, next ->
      if (!incognito) next.startInputMethod(request)
      next.startInputMethod(object : androidx.compose.ui.platform.PlatformTextInputMethodRequest by request {
        override fun createInputConnection(outAttributes: android.view.inputmethod.EditorInfo): android.view.inputmethod.InputConnection {
          val connection = request.createInputConnection(outAttributes)
          outAttributes.imeOptions = outAttributes.imeOptions or android.view.inputmethod.EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING
          return connection
        }
      })
    },
    content = content,
  )
}

/** Private tabs after Summit was left, with Settings › Lock private tabs on (#479): the device's unlock opens them. */
@Composable
fun PrivateLock(browser: Browser) {
  val context = LocalContext.current
  fun unlock() {
    askDevice(context as? android.app.Activity ?: return, "Unlock private tabs") { browser.privateLocked = false }
  }
  // Once Summit is in front again (Compose also runs while the window is stopped); after a cancel, Unlock asks again.
  val lifecycle = androidx.lifecycle.compose.LocalLifecycleOwner.current.lifecycle
  LaunchedEffect(lifecycle) {
    lifecycle.currentStateFlow.first { it.isAtLeast(androidx.lifecycle.Lifecycle.State.RESUMED) }
    unlock()
  }
  Column(Modifier.fillMaxSize().padding(24.dp), verticalArrangement = Arrangement.Center, horizontalAlignment = Alignment.CenterHorizontally) {
    Icon(SummitIcons.Lock, contentDescription = null, modifier = Modifier.size(48.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
    Spacer(Modifier.height(16.dp))
    Text("Private tabs are locked", style = MaterialTheme.typography.titleMedium)
    Spacer(Modifier.height(8.dp))
    TextButton(onClick = { unlock() }) { Text("Unlock") }
    TextButton(onClick = { browser.closeAll(private = true) }) { Text("Close Private Tabs") }
  }
}

/** The address field's lock or warning (#415): how the page came, and its certificates. */
@Composable
private fun ConnectionSheet(browser: Browser, tab: Tab) {
  val connection = tab.connection
  val site = SummitCore.shortAddress(tab.url).substringBefore('/')
  val dismiss = { browser.connectionInfo = null }
  androidx.compose.material3.AlertDialog(
    onDismissRequest = dismiss,
    title = {
      Text(when {
        connection?.secure == true -> "Connection to $site is secure"
        connection != null -> "Connection to $site is not secure"
        else -> "$site is not secure"
      })
    },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        when {
          connection == null -> Text("The page did not come over an encrypted connection: what you send or see on it " +
            "can be read or changed on the way. Don't enter passwords or card numbers here.")
          connection.secure -> Text("What you send and see on this page is encrypted on the way, and the site proved " +
            "who it is with a certificate from an authority Summit trusts.")
          else -> Text("The site's certificate has a problem: " + connection.problems.joinToString(" "))
        }
        val format = java.text.DateFormat.getDateInstance(java.text.DateFormat.MEDIUM)
        connection?.certificates?.forEachIndexed { index, certificate ->
          Spacer(Modifier.height(12.dp))
          Text(if (index == 0) "Certificate" else "Issued by", style = MaterialTheme.typography.titleSmall)
          Text(certificate.subjectX500Principal.getName(javax.security.auth.x500.X500Principal.RFC1779),
            style = MaterialTheme.typography.bodySmall)
          if (index == 0) Text("Issuer: " + certificate.issuerX500Principal.getName(javax.security.auth.x500.X500Principal.RFC1779),
            style = MaterialTheme.typography.bodySmall)
          Text("Valid ${format.format(certificate.notBefore)} to ${format.format(certificate.notAfter)}",
            style = MaterialTheme.typography.bodySmall)
          Text("SHA-256: " + works.airos.summit.browser.Connection.sha256(certificate),
            style = MaterialTheme.typography.bodySmall.copy(fontFamily = androidx.compose.ui.text.font.FontFamily.Monospace))
        }
      }
    },
    confirmButton = { TextButton(onClick = dismiss) { Text("Done") } },
  )
}

/** How often the keyboard's height is checked until it settles, before the page's field is brought into view. */
private const val REVEAL_FIELD_DELAY_MS = 100L
private const val ADDRESS_KEYBOARD_MS = 600L
