package works.airos.summit.browser

private const val NEW_PAGE_GRACE_MS = 30_000L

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
 * with a changed form stay over the limit. Return the next useful check in uptime milliseconds, or wait for a lifecycle
 * change.
 */
internal fun enforcePageBudget(
  live: List<Tab>, selected: Tab?, limit: Int, now: Long, onChanged: () -> Unit, discard: (Tab) -> Boolean,
): Long? {
  val excess = live.count { !it.askedToUnload } - limit
  if (excess <= 0) return null
  var next: Long? = null
  val candidates = live.filter {
    if (it === selected || !it.autoDiscardable || it.playingAudio || it.askedToUnload || it.formKeptUntil > now) return@filter false
    val expires = it.pageCreated + NEW_PAGE_GRACE_MS
    if (expires > now) next = minOf(next ?: expires, expires)
    expires <= now
  }
  val released = discardTabs(candidates.sortedBy { it.lastShown }, selected, excess, onChanged, discard)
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
