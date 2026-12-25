package works.airos.summit.browser

private const val NEW_PAGE_GRACE_MS = 30_000L
/** One that has loaded while others wait. The extension that opened it may still work with it, and an unloaded tab is another one to it. */
private const val LOADED_PAGE_GRACE_MS = 10_000L

/** So many pages over the limit may be live while new ones load in the background (#1301). */
private const val BURST_PAGES = 8
/** Web processes that background tabs over the limit leave free: for what the person opens, and for extensions. */
private const val SPARE_PROCESSES = 8
/** With fewer free ones than this, another page goes when the person opens a tab. */
private const val LAST_PROCESSES = 6

/**
 * Whether a tab opened in the background may load now, with [live] pages, or waits for others to go. Each page has a
 * web process, and Android gives Summit a fixed number of them ([freeProcesses] are left).
 */
internal fun mayLoadInBackground(live: Int, limit: Int, freeProcesses: Int) =
  if (live < limit) freeProcesses > LAST_PROCESSES else live < limit + BURST_PAGES && freeProcesses > SPARE_PROCESSES

/**
 * The person opens or selects [opened]: with hardly a web process left, the pages to try to release for it, those never
 * shown first. A process takes a moment to end, so this starts before the last one is taken.
 */
internal fun pagesInTheWay(live: List<Tab>, opened: Tab, freeProcesses: Int, now: Long): List<Tab> =
  if (freeProcesses > LAST_PROCESSES) emptyList()
  else live.filter { it !== opened && !it.playingAudio && it.formKeptUntil <= now }
    .sortedWith(compareBy({ !it.autoDiscardable }, { it.lastShown }, { it.pageCreated }))

/** Publish only after all the pages in a trim or a budget check have been released. */
internal fun discardTabs(
  tabs: List<Tab>, keep: Tab?, limit: Int = tabs.size, onChanged: () -> Unit, discard: (Tab) -> Boolean,
): Int {
  var count = 0
  for (tab in tabs) {
    if (count >= limit) break
    if (tab !== keep && discard(tab)) count++
  }
  if (count > 0) onChanged()
  return count
}

/**
 * Unloads the pages over [limit], the longest unused first; [discard] may ask the page first (Tab.askedToUnload). Pages
 * with a changed form stay over the limit. New pages stay for a while, a shorter one once they have loaded if others wait
 * to load ([othersWait]); far over the limit they go, too. Return the next useful check in uptime milliseconds, or wait
 * for a lifecycle change.
 */
internal fun enforcePageBudget(
  live: List<Tab>, selected: Tab?, limit: Int, now: Long, onChanged: () -> Unit, discard: (Tab) -> Boolean,
  othersWait: Boolean = false,
): Long? {
  val excess = live.count { !it.askedToUnload } - limit
  if (excess <= 0) return null
  // Far over the limit, the longest unused pages go however new they are: each has one of the web processes.
  var crowded = excess - BURST_PAGES
  var next: Long? = null
  val candidates = live.sortedBy { it.lastShown }.filter {
    if (it === selected || !it.autoDiscardable || it.playingAudio || it.askedToUnload || it.formKeptUntil > now) return@filter false
    val loaded = othersWait && it.lastShown == 0L && it.hasPage && !it.loading
    val expires = it.pageCreated + if (loaded) LOADED_PAGE_GRACE_MS else NEW_PAGE_GRACE_MS
    if (expires <= now || crowded-- > 0) return@filter true
    next = minOf(next ?: expires, expires)
    false
  }
  val released = discardTabs(candidates, selected, excess, onChanged, discard)
  return if (released == excess) null else next
}

/**
 * Main-thread accounting for tab switcher captures. Invalidating a request
 * cancels publication only. Its native source image still occupies a slot
 * until WPE delivers the callback, even if its tab has been closed.
 */
internal class TabPictures<T>(private val limit: Int, private val evict: (T) -> Unit) {
  private val pending = mutableMapOf<T, Boolean>()
  private val sizes = linkedMapOf<T, Int>()
  private var bytes = 0

  fun begin(tab: T): Boolean {
    if (pending.size >= 2 || tab in pending) return false
    pending[tab] = true
    return true
  }

  fun finish(tab: T, size: Int): Boolean {
    if (pending.remove(tab) != true || size !in 1..limit) return false
    bytes -= sizes.remove(tab) ?: 0
    while (bytes + size > limit) {
      val oldest = sizes.keys.first()
      bytes -= sizes.remove(oldest)!!
      evict(oldest)
    }
    sizes[tab] = size
    bytes += size
    return true
  }

  fun invalidate(tab: T, keepPicture: Boolean = false) {
    if (tab in pending) pending[tab] = false
    if (!keepPicture) {
      bytes -= sizes.remove(tab) ?: 0
      evict(tab)
    }
  }

  fun clear() {
    pending.keys.forEach { pending[it] = false }
    sizes.keys.forEach(evict)
    sizes.clear()
    bytes = 0
  }
}
