package works.airos.summit.browser

import org.junit.Assert.*
import org.junit.Test

class TabClosingTest {
  private val tabs = List(30) { Tab(it + 1L, false, "https://example.org/$it") }

  @Test fun closeAllGoesStraightToHomeOrTheSurvivingWindow() {
    val closing = tabs.toSet()
    assertNull(successorAfterClose(tabs, closing, tabs.first(), true, false))
    val private = Tab(31, true, "about:blank")
    assertSame(private, successorAfterClose(tabs + private, closing, tabs.first(), true, false))
    assertNull(successorAfterClose(tabs + private, closing, tabs.first(), false, false))
    tabs.first().activeInWindow = true
    assertSame(tabs.first(), successorAfterClose(tabs + private, setOf(private), private, true, false))
  }

  @Test fun aBatchSkipsClosingHighlightsSuccessorsAndNeighbours() {
    val active = tabs[4]
    active.successorId = tabs[6].id
    tabs[5].highlighted = true
    val closing = tabs.subList(2, 10).toSet()
    assertSame(tabs[10], successorAfterClose(tabs, closing, active, true, false))
    assertSame(tabs[1], successorAfterClose(tabs, tabs.drop(2).toSet(), active, true, false))
  }

  @Test fun singleCloseHonoursTheWindowHighlightsAndSuccessor() {
    val active = tabs[1]
    val closing = setOf(active)
    tabs[2].extensionWindow = 9
    assertSame(tabs[3], successorAfterClose(tabs, closing, active, true, false))
    active.successorId = tabs[4].id
    tabs[5].highlighted = true
    assertSame(tabs[5], successorAfterClose(tabs, closing, active, false, false))
    assertSame(tabs[4], successorAfterClose(tabs, closing, active, true, true))
  }
}
