package works.airos.summit.browser

import android.text.Html
import org.wpewebkit.wpeview.WebPage

/** The page a tab shows when its page cannot load; the words come from the shared core. */
object ErrorPage {
  /** action: a button's words and what it is for; a link, so it works where scripts are blocked. again: Try Again (by default when there is no other button). */
  internal fun show(tab: Tab, page: WebPage, address: String, title: String, explanation: String, action: Pair<String, String>? = null,
    again: Boolean = action == null) = OwnPages.show(tab, page, address) { token ->
    html(title, explanation, listOfNotNull(("Try Again" to OwnPages.RELOAD).takeIf { again }, action).map { (words, link) -> words to "$link?token=$token" })
  }

  private fun html(title: String, explanation: String, actions: List<Pair<String, String>>): String {
    val t = Html.escapeHtml(title)
    val e = explanation.split("\n\n").joinToString("") { "<p>${Html.escapeHtml(it)}</p>" }
    return """<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>$t</title>
<style>
:root{color-scheme:light dark}
body{font:16px/1.5 system-ui,sans-serif;margin:0;padding:15vh 24px;max-width:36em;margin:auto}
h1{font-size:22px;font-weight:600;margin:0 0 12px}
p{color:#666;overflow-wrap:anywhere}
@media (prefers-color-scheme:dark){p{color:#aaa}}
a.button{display:inline-block;font:inherit;padding:10px 20px;border-radius:20px;border:0;background:#2f6fb5;color:#fff;margin-top:12px;text-decoration:none}
a.button+a.button{background:none;color:inherit;box-shadow:inset 0 0 0 1px #888}
</style></head><body><h1>$t</h1>$e
${actions.joinToString(" ") { (words, link) -> "<a class=\"button\" href=\"${Html.escapeHtml(link)}\">${Html.escapeHtml(words)}</a>" }}</body></html>"""
  }
}
