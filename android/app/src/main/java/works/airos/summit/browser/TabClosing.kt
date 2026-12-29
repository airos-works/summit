package works.airos.summit.browser

/** Choose only among survivors. The original order still gives the position of the closed tab. */
internal fun successorAfterClose(
  before: List<Tab>, closing: Set<Tab>, tab: Tab, visible: Boolean, clearHighlights: Boolean,
): Tab? {
  fun sameKind(candidate: Tab) = candidate.private == tab.private && candidate.tor == tab.tor
  fun sameWindow(candidate: Tab) = sameKind(candidate) && candidate.extensionWindow == tab.extensionWindow
  val peers = before.filter { it !in closing && sameWindow(it) }
  if (peers.isNotEmpty()) {
    if (!clearHighlights) peers.firstOrNull { it.highlighted }?.let { return it }
    if (tab.successorId != 0L) peers.firstOrNull { it.id == tab.successorId }?.let { return it }
    // The neighbour to the right, or the last one to the left.
    return before.asSequence().dropWhile { it !== tab }.firstOrNull { it !in closing && sameWindow(it) } ?: peers.last()
  }
  if (!visible) return null
  // An app's window ends with its last tab, and no other window shows an app's.
  if (tab.app != null) return null
  val others = before.filter { it !in closing && it.app == null }
  val kind = others.filter(::sameKind)
  return kind.firstOrNull { it.activeInWindow } ?: kind.lastOrNull()
    ?: others.lastOrNull { it.activeInWindow } ?: others.lastOrNull()
}
