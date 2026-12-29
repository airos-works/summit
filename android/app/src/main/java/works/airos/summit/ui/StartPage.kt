package works.airos.summit.ui

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.Image
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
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
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONArray
import works.airos.summit.browser.AndroidSettings
import works.airos.summit.browser.Browser
import works.airos.summit.browser.Tab
import works.airos.summit.browser.TabRules
import works.airos.summit.core.SummitCore

/** The parts of the start page (#741), in the order they start in. Drawn by Compose: a new tab loads no page for it. */
internal enum class StartSection(val id: String, val title: String, val shownAtFirst: Boolean = true) {
  Favorites("favorites", "Favorites"),
  Frequent("frequent", "Often visited"),
  ReadingList("reading", "Reading List"),
  Archived("archived", "Archived tabs"),
  Privacy("privacy", "Privacy Report"),
}

private const val LAYOUT = "startPage"

/** "favorites,-frequent,…": the order, with a minus for what is hidden. A part added later comes last. */
internal fun parseStartLayout(text: String): List<Pair<StartSection, Boolean>> {
  val saved = text.split(',').mapNotNull { entry ->
    StartSection.entries.firstOrNull { it.id == entry.removePrefix("-") }?.let { it to !entry.startsWith("-") }
  }.distinctBy { it.first }
  return saved + StartSection.entries.filter { section -> saved.none { it.first == section } }.map { it to it.shownAtFirst }
}

internal fun formatStartLayout(layout: List<Pair<StartSection, Boolean>>) =
  layout.joinToString(",") { (section, shown) -> if (shown) section.id else "-" + section.id }

private class Site(val title: String, val url: String, val folder: SummitCore.BookmarkItem? = null)

/** A new tab of the ordinary kind; private and Tor tabs have pages of their own, and so has a blank tab a page opened. */
internal fun showsStartPage(tab: Tab) =
  !tab.private && !tab.tor && tab.openerId == 0L && (tab.url.isEmpty() || tab.url == "about:blank")

@Composable
internal fun StartPage(browser: Browser, tab: Tab?) {
  if (tab == null || !showsStartPage(tab)) return
  val context = LocalContext.current
  var layout by remember { mutableStateOf(parseStartLayout(AndroidSettings.string(context, LAYOUT))) }
  var editing by remember { mutableStateOf(false) }
  Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.surface) {
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()), horizontalAlignment = Alignment.CenterHorizontally) {
      Column(Modifier.widthIn(max = 720.dp).fillMaxWidth().padding(vertical = 8.dp)) {
        for ((section, shown) in layout) if (shown) when (section) {
          StartSection.Favorites -> Favorites(browser, tab)
          StartSection.Frequent -> Frequent(browser, tab)
          StartSection.ReadingList -> Reading(browser)
          StartSection.Archived -> Archived(browser)
          StartSection.Privacy -> PrivacyStatsCard(browser, tab)
        }
        TextButton(onClick = { editing = true }, modifier = Modifier.align(Alignment.CenterHorizontally).padding(8.dp)) {
          Text("Edit start page")
        }
      }
    }
  }
  if (editing) EditStartPage(layout, change = {
    layout = it
    AndroidSettings.setString(context, LAYOUT, formatStartLayout(it))
  }, done = { editing = false })
}

@Composable
private fun Section(title: String, content: @Composable ColumnScope.() -> Unit) {
  Text(title, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.padding(start = 20.dp, top = 16.dp, bottom = 4.dp).semantics { heading() })
  Column(Modifier.fillMaxWidth().padding(horizontal = 12.dp), content = content)
}

@Composable
private fun Favorites(browser: Browser, tab: Tab) {
  val sites = remember(browser.bookmarksVersion) {
    runCatching { SummitCore.barBookmarks() }.getOrDefault(emptyList()).take(12).map {
      Site(it.title.ifBlank { if (it.folder) "Folder" else SummitCore.shortAddress(it.url) }, it.url, it.takeIf { item -> item.folder })
    }
  }
  if (sites.isNotEmpty()) Section("Favorites") { Tiles(browser, tab, sites) }
}

@Composable
private fun Frequent(browser: Browser, tab: Tab) {
  // Not again while the page is shown: tiles that move under the finger open the wrong site.
  val sites = remember(tab.id, browser.ownHistories) {
    val list = JSONArray(TabRules.frequentSites(8, tab.containerId))
    (0 until list.length()).map { list.getJSONObject(it) }.map { Site(it.getString("title"), it.getString("url")) }
  }
  if (sites.isNotEmpty()) Section("Often visited") { Tiles(browser, tab, sites) }
}

@Composable
private fun Reading(browser: Browser) {
  val pages = remember(browser.selected?.id) { SummitCore.readingListPages().take(4) }
  if (pages.isNotEmpty()) Section("Reading List") {
    for (page in pages) PageRow(page.title.ifBlank { page.url }, SummitCore.shortAddress(page.url)) { browser.go(page.url) }
  }
}

@Composable
private fun Archived(browser: Browser) {
  val pages = remember(browser.archive.version) { browser.archive.pages() }
  if (pages.isNotEmpty()) Section("Archived tabs") {
    for (page in pages.take(3)) PageRow(page.title.ifBlank { page.url }, SummitCore.shortAddress(page.url)) {
      browser.go(page.url)
      browser.archive.remove(page)
    }
    if (pages.size > 3) TextButton(onClick = { browser.showArchivedTabs?.invoke() }) { Text("All ${pages.size} archived tabs") }
  }
}

@Composable
private fun PageRow(title: String, detail: String, onClick: () -> Unit) {
  Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).clickable(onClick = onClick).heightIn(min = 48.dp)
    .padding(horizontal = 8.dp, vertical = 6.dp)) {
    Text(title, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyLarge)
    Text(detail, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall,
      color = MaterialTheme.colorScheme.onSurfaceVariant)
  }
}

/** As many to a row as fit, all of one width. */
@Composable
private fun Tiles(browser: Browser, tab: Tab, sites: List<Site>) {
  BoxWithConstraints(Modifier.fillMaxWidth()) {
    val columns = (maxWidth / 84.dp).toInt().coerceIn(3, 8)
    Column {
      for (row in sites.chunked(columns)) Row(Modifier.fillMaxWidth()) {
        for (site in row) Tile(browser, tab, site, Modifier.weight(1f))
        repeat(columns - row.size) { Box(Modifier.weight(1f)) }
      }
    }
  }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun Tile(browser: Browser, tab: Tab, site: Site, modifier: Modifier) {
  var menu by remember { mutableStateOf(false) }
  Box(modifier) {
    Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(16.dp))
      .combinedClickable(onLongClickLabel = "Options", onLongClick = { menu = true }) {
        if (site.folder != null) menu = true else browser.go(site.url)
      }.padding(horizontal = 4.dp, vertical = 8.dp), horizontalAlignment = Alignment.CenterHorizontally) {
      Box(Modifier.size(48.dp).background(MaterialTheme.colorScheme.surfaceContainerHigh, RoundedCornerShape(16.dp)),
        contentAlignment = Alignment.Center) {
        val host = remember(site.url) { android.net.Uri.parse(site.url).host.orEmpty().removePrefix("www.") }
        // An open tab on the site has its icon; else its first letter.
        val icon = browser.tabs.firstOrNull { !it.private && it.icon != null && host.isNotEmpty()
          && android.net.Uri.parse(it.url).host.orEmpty().removePrefix("www.") == host }?.icon
        when {
          site.folder != null -> Icon(SummitIcons.Folder, null, tint = MaterialTheme.colorScheme.primary)
          icon != null -> Image(icon, null, Modifier.size(28.dp))
          else -> Text(site.title.take(1).uppercase(), style = MaterialTheme.typography.titleLarge,
            color = MaterialTheme.colorScheme.primary)
        }
      }
      Text(site.title, maxLines = 1, overflow = TextOverflow.Ellipsis, textAlign = TextAlign.Center,
        style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(top = 6.dp))
    }
    DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
      if (site.folder != null) for (item in site.folder.children.filter { !it.folder }) {
        DropdownMenuItem(text = { Text(item.title.ifBlank { SummitCore.shortAddress(item.url) }, maxLines = 1, overflow = TextOverflow.Ellipsis) },
          onClick = {
            menu = false
            browser.go(item.url)
          })
      } else {
        DropdownMenuItem(text = { Text("Open in new tab") }, onClick = {
          menu = false
          browser.newTab(site.url, select = false, after = tab)
        })
        DropdownMenuItem(text = { Text("Open in private tab") }, onClick = {
          menu = false
          browser.newTab(site.url, private = true)
        })
      }
    }
  }
}

/** What the start page shows, and in which order. Buttons rather than dragging: they work with a screen reader too. */
@Composable
private fun EditStartPage(layout: List<Pair<StartSection, Boolean>>, change: (List<Pair<StartSection, Boolean>>) -> Unit, done: () -> Unit) {
  fun moved(from: Int, to: Int) = layout.toMutableList().apply { add(to, removeAt(from)) }
  AlertDialog(
    onDismissRequest = done,
    title = { Text("Edit start page") },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        layout.forEachIndexed { index, (section, shown) ->
          Row(verticalAlignment = Alignment.CenterVertically) {
            Text(section.title, Modifier.weight(1f))
            IconButton(onClick = { change(moved(index, index - 1)) }, enabled = index > 0) {
              Icon(SummitIcons.ChevronDown, "Move ${section.title} up", Modifier.rotate(180f))
            }
            IconButton(onClick = { change(moved(index, index + 1)) }, enabled = index < layout.size - 1) {
              Icon(SummitIcons.ChevronDown, "Move ${section.title} down")
            }
            Switch(shown, onCheckedChange = { on -> change(layout.map { if (it.first == section) section to on else it }) },
              modifier = Modifier.semantics { contentDescription = "Show ${section.title}" })
          }
        }
      }
    },
    confirmButton = { TextButton(onClick = done) { Text("Done") } },
  )
}
