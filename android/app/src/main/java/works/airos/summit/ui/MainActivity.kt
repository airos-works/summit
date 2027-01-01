package works.airos.summit.ui

import android.view.KeyEvent
import android.view.MotionEvent
import android.view.ViewConfiguration
import works.airos.summit.core.SummitCore
import android.app.SearchManager
import android.content.Intent
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.ui.platform.ComposeView
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.ProcessLifecycleOwner
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.flow.takeWhile
import kotlinx.coroutines.launch
import works.airos.summit.extensions.ScreenProjection
import works.airos.summit.browser.Browser
import works.airos.summit.browser.HomeScreen
import works.airos.summit.browser.PageShare

/** Summit's window; that of an app from the Home screen ([WebAppActivity]) is another with [app] set. */
open class MainActivity : ComponentActivity() {
  private lateinit var browser: Browser
  protected open val app: works.airos.summit.browser.WebApps.App? get() = null
  /** Where the app's window starts, if not at the app's own address. */
  protected var shownAddress = ""
  private var permissionsDone: ((Boolean) -> Unit)? = null
  private var filesDone: ((List<android.net.Uri>?) -> Unit)? = null
  private val pickOne = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
    browser.leftForResult = false
    filesDone?.invoke(uri?.let { listOf(it) })
    filesDone = null
  }
  // One question at a time, in the order the downloads came.
  private val places = ArrayDeque<Triple<String, String, (android.net.Uri?) -> Unit>>()
  private val pickPlace = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
    browser.leftForResult = false
    places.removeFirstOrNull()?.third?.invoke(result.data?.data?.takeIf { result.resultCode == RESULT_OK })
    askForPlace()
  }
  private fun askForPlace() {
    val (name, type, _) = places.firstOrNull() ?: return
    browser.leftForResult = true
    runCatching {
      pickPlace.launch(Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
        .setType(type.ifBlank { "application/octet-stream" }).putExtra(Intent.EXTRA_TITLE, name)
        .apply { browser.downloads.folder?.let { putExtra(android.provider.DocumentsContract.EXTRA_INITIAL_URI, it) } })
    }.onFailure {
      browser.leftForResult = false
      places.removeFirstOrNull()?.third?.invoke(null)
    }
  }
  private var folderDone: ((android.net.Uri?) -> Unit)? = null
  private val pickFolder = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
    browser.leftForResult = false
    folderDone?.invoke(uri)
    folderDone = null
  }
  private val pickMany = registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
    browser.leftForResult = false
    filesDone?.invoke(uris)
    filesDone = null
  }
  private val takePicture = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
    browser.leftForResult = false
    browser.camera.taken(result.resultCode == RESULT_OK)
  }
  private val shareSheet = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { browser.pageShare.closed() }
  private val permissionLauncher = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { result ->
    browser.leftForResult = false
    val done = permissionsDone
    permissionsDone = null
    // Location is enough when the person gives an approximate one.
    done?.invoke(result.isNotEmpty() && result.all { (permission, granted) ->
      granted || (permission == android.Manifest.permission.ACCESS_FINE_LOCATION &&
        result[android.Manifest.permission.ACCESS_COARSE_LOCATION] == true)
    })
  }

  private val appLifecycle = object : DefaultLifecycleObserver {
    // Each window has one of these; the one that shows pages speaks for all.
    override fun onStop(owner: LifecycleOwner) {
      if (browser.host !== this@MainActivity) return
      browser.onBackground()
      works.airos.summit.browser.Privacy.instanceOrNull()?.save()
    }
    override fun onStart(owner: LifecycleOwner) {
      if (browser.host !== this@MainActivity) return
      browser.onForeground()
      // Clear on quit (#529): the watch for the task's removal, started while Summit is in the foreground.
      val privacy = browser.privacy
      privacy.watchQuit()
    }
  }

  // chrome.idle: the person's touches and keys (Extensions.noteUserActivity).
  override fun dispatchTouchEvent(event: MotionEvent): Boolean {
    if (!::browser.isInitialized) return super.dispatchTouchEvent(event)
    browser.extensions.noteUserActivity()
    // A touch that starts on the page, with nothing of the browser's over it, goes to the page's view directly:
    // through Compose's pointer input and its interop with the view, each move of a scroll cost about as much as
    // the page's own handling and presenting a frame together (a third of the UI thread while scrolling).
    if (event.actionMasked == MotionEvent.ACTION_DOWN) {
      touchToPage = pageUnder(event)
      if (touchToPage != null) {
        onUserInteraction()
        // The gesture keeps the page's place at its start (pageUnder just measured it).
        gestureOriginX = pageLocation[0].toFloat()
        gestureOriginY = pageLocation[1].toFloat()
      }
      tapStartX = event.rawX
      tapStartY = event.rawY
      tapSlop = ViewConfiguration.get(this).scaledTouchSlop
      possibleTap = true
      topTap = touchToPage != null && event.y - gestureOriginY < browser.toolbarRevealHeight &&
        event.getToolType(0) == MotionEvent.TOOL_TYPE_FINGER
    }
    val page = touchToPage ?: return super.dispatchTouchEvent(event)
    browser.pageTouch(event)
    // A drag may end where it began. Once outside the tap radius, or after a second
    // finger lands, leave the whole gesture to the page.
    if (possibleTap) {
      val dx = event.rawX - tapStartX
      val dy = event.rawY - tapStartY
      possibleTap = event.pointerCount == 1 && dx * dx + dy * dy <= tapSlop * tapSlop
    }
    var reveal = false
    if (event.actionMasked == MotionEvent.ACTION_UP && possibleTap) {
      val shortTap = event.eventTime - event.downTime < ViewConfiguration.getLongPressTimeout()
      reveal = topTap && shortTap && browser.toolbarRevealHeight > 0 && !browser.fullscreen
      if (!reveal) {
        // A tap on the page acts on its site (#529). The long press menu handles its own fields.
        works.airos.summit.browser.Privacy.instanceOrNull()?.interacted(browser.visibleTab)
        if (shortTap) {
          val density = resources.displayMetrics.density
          browser.pageTapped((event.x - gestureOriginX) / density, (event.y - gestureOriginY) / density)
        }
      }
    }
    if (event.actionMasked == MotionEvent.ACTION_UP || event.actionMasked == MotionEvent.ACTION_CANCEL)
      touchToPage = null
    if (!page.isAttachedToWindow) return super.dispatchTouchEvent(event)
    // The page's view moves with the top toolbar as the toolbars slide away or back (BrowserScreen's SlidingBars).
    // Measured from where the view is now, a finger held still would seem to move by the toolbar's height the other
    // way: a slow drag that hid the toolbars then scrolled the page back, which showed them again, which scrolled
    // it on, and so on, so the toolbars flickered for as long as the finger moved. The whole gesture is measured
    // from where the view was when it started.
    event.offsetLocation(-gestureOriginX, -gestureOriginY)
    try {
      if (reveal) {
        // Deliver the down and moves normally so a scroll can start at the edge. Cancel
        // the tap before showing the bars so it cannot also follow a link underneath.
        event.action = MotionEvent.ACTION_CANCEL
        page.dispatchTouchEvent(event)
        browser.showToolbars()
        return true
      }
      return page.dispatchTouchEvent(event)
    } finally {
      if (reveal) event.action = MotionEvent.ACTION_UP
      event.offsetLocation(gestureOriginX, gestureOriginY)
    }
  }

  private var touchToPage: android.view.View? = null
  private var gestureOriginX = 0f
  private var gestureOriginY = 0f
  private var possibleTap = false
  private var topTap = false
  private var tapSlop = 0
  private var tapStartX = 0f
  private var tapStartY = 0f
  private val pageLocation = IntArray(2)

  private fun pageUnder(event: MotionEvent): android.view.View? {
    val page = browser.view ?: return null
    if (!browser.pageUncovered || !page.isAttachedToWindow || !page.isShown) return null
    if (browser.pageOverlay?.contains(event.x.toInt(), event.y.toInt()) == true) return null
    if (browser.pictureBounds?.contains(event.x.toInt(), event.y.toInt()) == true) return null
    page.getLocationInWindow(pageLocation)
    val x = event.x - pageLocation[0]
    val y = event.y - pageLocation[1]
    return if (x >= 0 && y >= 0 && x < page.width && y < minOf(page.height, browser.pageTouchableHeight)) page else null
  }

  // Only the IDs belong to a keyboard gesture. Do not wake a discarded page until Ctrl is released.
  private var cycleOrder = longArrayOf()
  private var cycleTarget = 0L

  private fun cycleTabs(event: KeyEvent): Boolean {
    val current = browser.selected
    if (current == null || browser.hides(current)) {
      cycleOrder = longArrayOf()
      return false
    }
    if (cycleOrder.isNotEmpty()) {
      if (event.keyCode == KeyEvent.KEYCODE_ESCAPE || cycleOrder.first() != current.id) {
        cycleOrder = longArrayOf()
        return event.keyCode == KeyEvent.KEYCODE_ESCAPE
      }
      if (event.action == KeyEvent.ACTION_UP &&
        (event.keyCode == KeyEvent.KEYCODE_CTRL_LEFT || event.keyCode == KeyEvent.KEYCODE_CTRL_RIGHT)) {
        cycleOrder = longArrayOf()
        browser.peers(current).firstOrNull { it.id == cycleTarget && it !== current }?.let {
          browser.select(it)
          browser.focusPage()
        }
        return true
      }
    }
    if (event.keyCode != KeyEvent.KEYCODE_TAB || !event.isCtrlPressed || event.isAltPressed || event.isMetaPressed)
      return false
    val tabs = browser.peers(current)
    if (tabs.isEmpty()) return false
    if (event.action != KeyEvent.ACTION_DOWN) return true
    if (!SummitCore.flag("recentTabOrder")) {
      val step = if (event.isShiftPressed) tabs.size - 1 else 1
      browser.select(tabs[(tabs.indexOf(current) + step) % tabs.size])
      browser.focusPage()
      return true
    }
    if (cycleOrder.isEmpty()) {
      cycleOrder = tabs.sortedByDescending { it.selectionOrder }.map { it.id }.toLongArray()
      cycleTarget = current.id
    }
    cycleTarget = SummitCore.stepRecentTab(cycleOrder, tabs.map { it.id }.toLongArray(), cycleTarget, event.isShiftPressed)
    return true
  }

  override fun onProvideKeyboardShortcuts(data: MutableList<android.view.KeyboardShortcutGroup>, menu: android.view.Menu?, deviceId: Int) {
    super.onProvideKeyboardShortcuts(data, menu, deviceId)
    data.add(KeyboardShortcuts.group())
  }

  override fun onUserInteraction() {
    super.onUserInteraction()
    if (::browser.isInitialized) {
      browser.lastInput = android.os.SystemClock.uptimeMillis()
      browser.spaceLocks.used()
    }
  }

  override fun onWindowFocusChanged(hasFocus: Boolean) {
    super.onWindowFocusChanged(hasFocus)
    if (!hasFocus) cycleOrder = longArrayOf()
    if (hasFocus && ::browser.isInitialized) browser.setWindowAttention(false)
  }

  override fun dispatchKeyEvent(event: android.view.KeyEvent): Boolean {
    if (::browser.isInitialized) browser.extensions.noteUserActivity()
    // A headset's and a keyboard's media keys go to what plays (#828), Summit or another app. The page would take them.
    when (event.keyCode) {
      KeyEvent.KEYCODE_MEDIA_PLAY, KeyEvent.KEYCODE_MEDIA_PAUSE, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE, KeyEvent.KEYCODE_HEADSETHOOK,
      KeyEvent.KEYCODE_MEDIA_STOP, KeyEvent.KEYCODE_MEDIA_NEXT, KeyEvent.KEYCODE_MEDIA_PREVIOUS -> return false
    }
    if (::browser.isInitialized && browser.addressFocus.holds(event)) return true
    if (::browser.isInitialized && cycleTabs(event)) return true
    if (::browser.isInitialized && KeyboardShortcuts.handle(browser, event)) return true
    if (::browser.isInitialized && event.keyCode == KeyEvent.KEYCODE_ESCAPE && !browser.fullscreen) {
      browser.preview?.let {
        if (event.action == KeyEvent.ACTION_DOWN) browser.finishPreview(it)
        return true
      }
    }
    return super.dispatchKeyEvent(event)
  }

  /** Pages show in this window, and what they ask of Android is asked by it: when it is made and when it comes back in front of another. */
  private fun takeOver() {
    if (browser.host === this) return
    browser.attach(this, app, shownAddress)
    ScreenProjection.attach(this)
    browser.placePicker = Browser.PlacePicker { name, type, done ->
      places.addLast(Triple(name, type, done))
      if (places.size == 1) askForPlace()
    }
    browser.folderPicker = Browser.FolderPicker { start, done ->
      if (folderDone != null) return@FolderPicker done(null)
      folderDone = done
      browser.leftForResult = true
      runCatching { pickFolder.launch(start ?: browser.downloads.folder) }.onFailure {
        browser.leftForResult = false
        folderDone = null
        done(null)
      }
    }
    browser.filePicker = Browser.FilePicker { mimeTypes, multiple, done ->
      filesDone?.invoke(null)
      filesDone = done
      val types = mimeTypes.filter { it.contains('/') }.ifEmpty { listOf("*/*") }.toTypedArray()
      browser.leftForResult = true
      if (multiple) pickMany.launch(types) else pickOne.launch(types)
    }
    browser.camera.camera = works.airos.summit.browser.PageCamera.Camera { action, output, front ->
      val flags = Intent.FLAG_GRANT_WRITE_URI_PERMISSION or Intent.FLAG_GRANT_READ_URI_PERMISSION
      browser.leftForResult = true
      runCatching {
        takePicture.launch(Intent(action).putExtra(android.provider.MediaStore.EXTRA_OUTPUT, output).addFlags(flags)
          .apply {
            clipData = android.content.ClipData.newRawUri(null, output)
            // Not Android's own, but many camera apps follow it.
            if (front) putExtra("android.intent.extras.CAMERA_FACING", 1)
          })
      }.onFailure { browser.leftForResult = false }.isSuccess
    }
    browser.pageShare.sheet = PageShare.Sheet { shareSheet.launch(it) }
    browser.systemPermissions = Browser.SystemPermissions { permissions, done ->
      val missing = permissions.filter { checkSelfPermission(it) != android.content.pm.PackageManager.PERMISSION_GRANTED }
      if (missing.isEmpty()) {
        done(true)
      } else {
        permissionsDone?.invoke(false)
        permissionsDone = done
        val ask = if (android.Manifest.permission.ACCESS_FINE_LOCATION in missing)
          missing + android.Manifest.permission.ACCESS_COARSE_LOCATION else missing
        browser.leftForResult = true
        permissionLauncher.launch(ask.toTypedArray())
      }
    }
  }

  override fun onStart() {
    takeOver()
    super.onStart()
  }

  // Two windows side by side: the one that is used has the page.
  override fun onTopResumedActivityChanged(isTop: Boolean) {
    super.onTopResumedActivityChanged(isTop)
    if (isTop && ::browser.isInitialized) takeOver()
  }

  override fun onCreate(savedInstanceState: Bundle?) {
    super.onCreate(savedInstanceState)
    enableEdgeToEdge()
    works.airos.summit.browser.Privacy.taskRestored = savedInstanceState != null
    browser = Browser.get(this)
    if (works.airos.summit.browser.Privacy.mayHaveLeftOver(this)) browser.privacy
    takeOver()
    // A picker that this window was made anew behind (another text size) has no one left to answer.
    browser.leftForResult = false
    if (app == null) {
      val opensPage = savedInstanceState == null && intent?.action in
        setOf(Intent.ACTION_VIEW, Intent.ACTION_WEB_SEARCH, Intent.ACTION_SEND, Intent.ACTION_PROCESS_TEXT) + HomeScreen.actions
      browser.restoreSession(openHome = !opensPage)
      if (savedInstanceState == null) handleIntent(intent)
    }
    HomeScreen.setShortcuts(applicationContext)
    // Debug builds: install an extension package from the app's files (tests).
    if (works.airos.summit.BuildConfig.DEBUG) intent?.getStringExtra("summit.installExtension")?.let { path ->
      window.decorView.postDelayed({ browser.extensions.install(java.io.File(filesDir, path)) }, 3000)
    }
    if (app == null && browser.windowTabs.isEmpty() && !browser.awaitingStartupPage) browser.newTab(browser.homeUrl())
    // The window asks for the display's fastest mode before it is added: ColorOS (OPPO Find N2) decides a rate for
    // a new window that asks for none (60 Hz for Summit on the outer screen, where Chrome gets 90) and then ignores
    // what the window asks later. The page's views drop the request a second after the page stops animating and
    // make it again when it starts (WebView.setWindowRefreshRateFast).
    display?.let { d ->
      val current = d.mode
      d.supportedModes.filter { it.physicalWidth == current.physicalWidth && it.physicalHeight == current.physicalHeight }
        .maxByOrNull { it.refreshRate }
        ?.let { fastest -> window.attributes = window.attributes.also { it.preferredDisplayModeId = fastest.modeId } }
    }
    ProcessLifecycleOwner.get().lifecycle.addObserver(appLifecycle)
    // Android asks the views before the input method, which would lose the keys while it changes over to the address field.
    setContentView(object : android.widget.FrameLayout(this) {
      override fun dispatchKeyEventPreIme(event: android.view.KeyEvent) =
        browser.addressFocus.holdsFirst(event) || super.dispatchKeyEventPreIme(event)
    }.apply { addView(ComposeView(context).apply { setContent {
      // The window handles density changes itself (Display size, another screen): measured layouts such as
      // BrowserScreen's wide/narrow choice kept the old density, one change behind (a phone at 420 dpi showed the
      // tablet's toolbars after a change from 240 dpi). The screen is made again for the new density; what it shows
      // lives in Browser.
      androidx.compose.runtime.key(androidx.compose.ui.platform.LocalDensity.current) {
        SummitTheme {
          if (browser.host !== this@MainActivity) ElsewhereScreen()
          else PictureInPictureHost(browser) {
            BrowserScreen(browser, onExit = { leave { moveTaskToBack(true) } }, onFullscreen = ::setFullscreen, onPrivateShown = ::setPrivateShown)
          }
        }
      }
    } }) })
  }

  /** Home, or the last Back: a playing video goes on in Android's Picture in Picture window (#719). */
  override fun onUserLeaveHint() {
    super.onUserLeaveHint()
    if (::browser.isInitialized && !browser.leftForResult) enterPicture()
  }

  /** Android's share sheet comes over Summit: the video stays in its page behind it. */
  @Deprecated("Every way to start an activity ends here.")
  override fun startActivityForResult(intent: Intent, requestCode: Int, options: Bundle?) {
    if (intent.action == Intent.ACTION_CHOOSER) intent.addFlags(Intent.FLAG_ACTIVITY_NO_USER_ACTION)
    @Suppress("DEPRECATION") super.startActivityForResult(intent, requestCode, options)
  }

  private fun leave(otherwise: () -> Unit) {
    if (!enterPicture()) otherwise()
  }

  private fun pictureParams(): android.app.PictureInPictureParams {
    val picture = browser.pictureInPicture
    val toggle = android.app.PendingIntent.getBroadcast(this, 0, Intent(ACTION_TOGGLE).setPackage(packageName), android.app.PendingIntent.FLAG_IMMUTABLE)
    val label = if (picture.paused) "Play" else "Pause"
    val icon = android.graphics.drawable.Icon.createWithResource(this,
      if (picture.paused) android.R.drawable.ic_media_play else android.R.drawable.ic_media_pause)
    return android.app.PictureInPictureParams.Builder().setAspectRatio(picture.aspect)
      .setActions(listOf(android.app.RemoteAction(icon, label, label, toggle))).build()
  }

  private fun enterPicture(): Boolean {
    val picture = browser.pictureInPicture
    if (isInPictureInPictureMode || !packageManager.hasSystemFeature(android.content.pm.PackageManager.FEATURE_PICTURE_IN_PICTURE)) return false
    // The video that floats over the tabs goes along, or the shown tab's.
    // A private one stays: the window would keep it in view, and its tab open, past the private tabs' lock.
    if ((picture.tab ?: browser.selected)?.private == true && browser.locksPrivateTabs()) return false
    if (picture.tab == null && browser.selected?.let { picture.left(it, app = true) } != true) return false
    picture.closeWindow = { moveTaskToBack(true) }
    val entered = runCatching { enterPictureInPictureMode(pictureParams()) }.getOrDefault(false)
    // Not allowed for this app in Android's settings.
    if (!entered) browser.selected?.let(picture::shown)
    return entered
  }

  private var pictureActions: android.content.BroadcastReceiver? = null

  override fun onPictureInPictureModeChanged(inWindow: Boolean, newConfig: android.content.res.Configuration) {
    super.onPictureInPictureModeChanged(inWindow, newConfig)
    if (!::browser.isInitialized) return
    val picture = browser.pictureInPicture
    picture.inSystemWindow = inWindow
    pictureActions?.let(::unregisterReceiver)
    pictureActions = null
    if (inWindow) {
      browser.privateTabsLeft()
      pictureActions = object : android.content.BroadcastReceiver() {
        override fun onReceive(context: android.content.Context, intent: Intent) = picture.toggle()
      }.also { androidx.core.content.ContextCompat.registerReceiver(this, it, android.content.IntentFilter(ACTION_TOGGLE), androidx.core.content.ContextCompat.RECEIVER_NOT_EXPORTED) }
      // The first picture brings the video's shape, and pausing changes the button.
      lifecycleScope.launch {
        androidx.compose.runtime.snapshotFlow { picture.aspect to picture.paused }.takeWhile { picture.inSystemWindow }
          .collect { runCatching { setPictureInPictureParams(pictureParams()) } }
      }
    } else if (lifecycle.currentState == androidx.lifecycle.Lifecycle.State.CREATED) {
      // Android's window was closed, not made large again.
      picture.close(byPerson = true)
    } else {
      browser.privateTabsReturned()
      browser.selected?.let(picture::shown)
    }
  }

  /**
   * Private tabs on screen (#479): the window is secure (no screenshots or screen recording, a blank picture in Recents),
   * as Chrome, Firefox and Brave do, unless Settings allows screenshots of private tabs. Of a space with a lock (#1377)
   * Recents has no picture.
   */
  private fun setPrivateShown(shown: Boolean, guarded: Boolean) {
    val secure = shown && !works.airos.summit.browser.AndroidSettings.flag(this, works.airos.summit.browser.AndroidSettings.PRIVATE_SCREENSHOTS)
    if (secure) window.addFlags(android.view.WindowManager.LayoutParams.FLAG_SECURE)
    else window.clearFlags(android.view.WindowManager.LayoutParams.FLAG_SECURE)
    setRecentsScreenshotEnabled(!secure && !guarded)
  }

  /** Pages in fullscreen (video, games) get the whole screen, system bars included. */
  private fun setFullscreen(fullscreen: Boolean) {
    val controller = WindowCompat.getInsetsController(window, window.decorView)
    if (fullscreen) {
      controller.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
      controller.hide(WindowInsetsCompat.Type.systemBars())
    } else {
      controller.show(WindowInsetsCompat.Type.systemBars())
    }
  }

  override fun onNewIntent(intent: Intent) {
    super.onNewIntent(intent)
    takeOver()
    // Debug builds: run a script in the shown page and log its result (tag SummitEval), to look into a page
    // without WebDriver or the inspector, which change how it runs:
    // am start -n works.airos.summit/.ui.MainActivity --es summit.evaluateJavascript 'document.title'
    if (works.airos.summit.BuildConfig.DEBUG) intent.getStringExtra("summit.evaluateJavascript")?.let { script ->
      browser.visibleTab?.page?.evaluateJavascript(script) { result -> android.util.Log.i("SummitEval", result) }
      return
    }
    if (app == null) handleIntent(intent)
  }

  @Deprecated("Android activity result")
  override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
    if (ScreenProjection.onConsent(this, requestCode, resultCode, data)) return
    super.onActivityResult(requestCode, resultCode, data)
  }

  override fun onDestroy() {
    ProcessLifecycleOwner.get().lifecycle.removeObserver(appLifecycle)
    pictureActions?.let(::unregisterReceiver)
    pictureActions = null
    browser.saveSession(wait = isFinishing)
    val shown = browser.host === this
    if (shown) {
      browser.systemPermissions = null
      browser.filePicker = null
      browser.camera.camera = null
      browser.placePicker = null
      browser.folderPicker = null
    }
    while (true) (places.removeFirstOrNull() ?: break).third(null)
    if (shown) browser.pageShare.sheet = null
    if (shown && isFinishing) browser.pageShare.closed()
    ScreenProjection.detach(this)
    browser.detach(this)
    if (isFinishing) app?.let(browser::closeApp)
    super.onDestroy()
  }

  /**
   * Links from other apps open in a new tab; shared text is searched for. Any app can send these (explicit intents to
   * this exported activity are not filtered), so only http and https addresses are opened: file:, extension and
   * summit: addresses and local paths are searched for as text (#478).
   */
  private fun handleIntent(intent: Intent?) {
    intent ?: return
    // The notification of what plays (#828).
    if (intent.getBooleanExtra(works.airos.summit.browser.PlaybackService.SHOW_TAB, false)) {
      intent.removeExtra(works.airos.summit.browser.PlaybackService.SHOW_TAB)
      return browser.systemMedia.showTab()
    }
    // The notification of a call (#986).
    if (intent.getBooleanExtra(works.airos.summit.browser.CallService.SHOW_TAB, false)) {
      intent.removeExtra(works.airos.summit.browser.CallService.SHOW_TAB)
      return browser.callMicrophone.showTab()
    }
    if (intent.action == works.airos.summit.browser.PageWatch.SHOW) {
      intent.getStringExtra(works.airos.summit.browser.PageWatch.KEY)?.let(browser.pageWatch::open)
      intent.removeExtra(works.airos.summit.browser.PageWatch.KEY)
      return
    }
    if (intent.action in HomeScreen.actions) return browser.openEmptyTab(private = intent.action == HomeScreen.NEW_PRIVATE_TAB)
    val text = when (intent.action) {
      Intent.ACTION_VIEW -> intent.dataString
      Intent.ACTION_WEB_SEARCH -> intent.getStringExtra(SearchManager.QUERY)
      // Selected in another app (#1374).
      Intent.ACTION_PROCESS_TEXT -> intent.getCharSequenceExtra(Intent.EXTRA_PROCESS_TEXT)?.toString()?.trim()
      Intent.ACTION_SEND -> intent.getStringExtra(Intent.EXTRA_TEXT)?.let(::sharedAddress)
      else -> null
    } ?: return
    // The app the system names, not the one the sender claims to be.
    intent.removeExtra(Intent.EXTRA_REFERRER)
    intent.removeExtra(Intent.EXTRA_REFERRER_NAME)
    setIntent(intent)
    browser.openFromOtherApp(text, referrer?.takeIf { it.scheme == "android-app" }?.host.orEmpty())
  }

  /**
   * What text shared with Summit opens: the first web address in it, as in Firefox, since apps share a page as
   * "Its title https://…" (that was searched for as a whole); the text itself, to search for, when it has none.
   */
  private fun sharedAddress(text: String): String {
    var address = SHARED_ADDRESS.find(text)?.value ?: return text
    // Punctuation after it is the sentence's, a closing bracket too unless the address opened it
    // (…/wiki/Hill_(disambiguation)).
    while (address.isNotEmpty()) {
      val last = address.last()
      val open = when (last) { ')' -> '('; ']' -> '['; '}' -> '{'; else -> null }
      if (open != null && address.count { it == open } >= address.count { it == last }) break
      if (open == null && last !in ".,;:!?'\"»”’") break
      address = address.dropLast(1)
    }
    return if (address.length > "https://".length) address else text
  }

  private companion object {
    const val ACTION_TOGGLE = "works.airos.summit.PICTURE_TOGGLE"
    val SHARED_ADDRESS = Regex("https?://[^\\s<>\"]+", RegexOption.IGNORE_CASE)
  }
}
