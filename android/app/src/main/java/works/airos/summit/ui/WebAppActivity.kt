package works.airos.summit.ui

import android.os.Bundle
import works.airos.summit.browser.Browser
import works.airos.summit.browser.WebApps

/**
 * The window of a site that is an app (#951), opened from the Home screen: a task of its own beside Summit's, one for
 * each app. It is Summit's window with the app's page and a short toolbar ([AppBar]) in place of the tabs.
 */
class WebAppActivity : MainActivity() {
  override val app by lazy { WebApps.of(intent) }

  override fun onCreate(savedInstanceState: Bundle?) {
    // Android ended Summit behind this window: the app goes on at the page it showed.
    shownAddress = savedInstanceState?.getString(ADDRESS).orEmpty()
    super.onCreate(savedInstanceState)
    if (app == null) finishAndRemoveTask()
  }

  override fun onSaveInstanceState(outState: Bundle) {
    super.onSaveInstanceState(outState)
    app?.let { outState.putString(ADDRESS, Browser.instanceOrNull()?.appAddress(it)) }
  }

  private companion object {
    const val ADDRESS = "summit.app.address"
  }
}
