package works.airos.summit.browser

import org.wpewebkit.wpeview.WebPage
import java.util.UUID

/**
 * Pages of Summit's own in a tab: an error, a question, the Tor page. The address field shows the site's address, but the
 * page has one of its own, so the site, and a page that opened the tab, cannot read it.
 *
 * A button is a link. It counts only with the token of the page that is shown, from the main frame.
 */
internal object OwnPages {
  /** No site can have it. Without an address the page would belong to the page that opened the tab. */
  private const val ADDRESS = "summit-safety:page"
  const val RELOAD = "summit-page:reload"
  private val SCHEMES = listOf("summit-page:", "summit-https:", "summit-otr:", "summit-onion:", "summit-tor:", "summit-proxy:", "summit-certificate:")

  /** Shows the page that html makes with its token in place of the page at address. A summit: address is no site's already. */
  fun show(tab: Tab, page: WebPage, address: String, html: (String) -> String) {
    val token = UUID.randomUUID().toString().replace("-", "")
    tab.ownPageToken = token
    tab.ownPageAddress = address
    tab.ownPageComing = true
    page.loadAlternateHtml(html(token), address, if (address.startsWith("summit:")) address else ADDRESS)
  }

  /** A page is there: this one, or another, which takes the buttons' token with it. */
  fun committed(tab: Tab, address: String) {
    // Where no site can be, an empty page may come first.
    val own = address == tab.ownPageAddress && (tab.ownPageComing || !address.startsWith("http"))
    tab.ownPageComing = false
    if (!own) tab.ownPageToken = ""
  }

  /** Whether the tab shows such a page. */
  fun shown(tab: Tab) = tab.ownPageToken.isNotEmpty() && !tab.ownPageComing

  fun isButton(url: String) = SCHEMES.any { url.startsWith(it) }

  /** What the button is for, or null when it is none of the page that the tab shows. */
  fun pressed(tab: Tab, page: WebPage, url: String, mainFrame: Boolean): String? {
    val token = tab.ownPageToken
    if (!mainFrame || tab.page !== page || !shown(tab) || !url.endsWith("?token=$token")) return null
    return url.removeSuffix("?token=$token")
  }

  /** For a button that counts once. */
  fun used(tab: Tab) { tab.ownPageToken = "" }
}
