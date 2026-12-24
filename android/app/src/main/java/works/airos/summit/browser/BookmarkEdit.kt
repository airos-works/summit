package works.airos.summit.browser

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import works.airos.summit.core.SummitCore

/** BookmarkEditJni.cpp: core/Bookmarks.h. */
internal object BookmarkEditNative {
  @JvmStatic external fun folders(except: Long): String
  @JvmStatic external fun find(url: String): Long
  @JvmStatic external fun folderOf(id: Long): Long
  @JvmStatic external fun addFolder(parent: Long, title: String): Long
  @JvmStatic external fun change(id: Long, title: String, address: String, folder: Long): Boolean
  @JvmStatic external fun step(id: Long, direction: Int): Boolean
  @JvmStatic external fun remove(id: Long): Boolean
  @JvmStatic external fun undo(): Boolean
}

/** Bookmarks and folders the person changes (#941): the star, the menu and the Library. */
class BookmarkEdit(private val browser: Browser) {
  companion object {
    const val BAR = 1L
    const val OTHER = 2L
  }

  /** What the dialog (BookmarkDialog) changes: a bookmark, a folder, or a new folder (id 0) in [parent]. */
  class Edit(val item: SummitCore.BookmarkItem?, val parent: Long)
  class Folder(val id: Long, val depth: Int, val title: String)

  var edit by mutableStateOf<Edit?>(null)

  /** The star: keeps the page; a second tap changes the bookmark. */
  fun star(tab: Tab) {
    if (!tab.url.startsWith("http")) return
    val found = BookmarkEditNative.find(tab.url)
    if (found != 0L) return show(found)
    SummitCore.toggleBookmark(tab.url, tab.title)
    changed()
    browser.showBarMessage(Browser.BarMessage("Bookmark added", "Edit") { show(BookmarkEditNative.find(tab.url)) })
  }

  private fun show(id: Long) {
    edit(SummitCore.findBookmark(id) ?: return)
  }

  fun edit(item: SummitCore.BookmarkItem) {
    edit = Edit(item, BookmarkEditNative.folderOf(item.id))
  }

  fun newFolder(parent: Long) {
    edit = Edit(null, parent)
  }

  /** Where [item] can be: not in itself. */
  fun folders(item: SummitCore.BookmarkItem?): List<Folder> {
    val list = JSONArray(BookmarkEditNative.folders(if (item != null && item.url.isEmpty()) item.id else 0))
    return (0 until list.length()).map { list.getJSONObject(it) }.map { Folder(it.getLong("id"), it.getInt("depth"), it.getString("title")) }
  }

  /** False when the address cannot be kept: the dialog stays. */
  fun save(edit: Edit, title: String, address: String, folder: Long): Boolean {
    val done = if (edit.item == null) BookmarkEditNative.addFolder(folder, title.trim().ifEmpty { "New folder" }) != 0L
      else BookmarkEditNative.change(edit.item.id, title.trim(), address, folder)
    if (done) {
      this.edit = null
      changed()
    }
    return done
  }

  fun step(item: SummitCore.BookmarkItem, direction: Int) {
    if (BookmarkEditNative.step(item.id, direction)) changed()
  }

  fun remove(item: SummitCore.BookmarkItem) {
    if (!BookmarkEditNative.remove(item.id)) return
    changed()
    browser.showBarMessage(Browser.BarMessage(if (item.url.isEmpty()) "Folder deleted" else "Bookmark deleted", "Undo") {
      if (BookmarkEditNative.undo()) changed()
    })
  }

  private fun changed() {
    SummitCore.save()
    browser.extensions.bookmarksChanged()
  }
}
