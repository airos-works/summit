package works.airos.summit.browser

import org.junit.Assert.*
import org.junit.Test

class TabMemoryTest {
  private fun tabs(count: Int) = MutableList(count) { i ->
    Tab(i.toLong(), false, "").apply {
      pageCreated = i * 100L
      lastShown = pageCreated
    }
  }

  @Test fun aTrimPublishesOnlyTheFinalChangeAndSkipsIdleTabsOnRepeat() {
    val all = tabs(100)
    val live = all.take(5).toMutableSet()
    val selected = all.first()
    all[3].playingAudio = true
    val published = mutableListOf<List<Long>>()
    fun trim(keep: Tab?) = discardTabs(all, keep, onChanged = { published += live.map { it.id } }) {
      !it.playingAudio && live.remove(it)
    }
    assertEquals(3, trim(selected))
    assertEquals(0, trim(selected))
    assertEquals(listOf(listOf(0L, 3L)), published)
    assertEquals(1, trim(null))
    assertEquals(listOf(listOf(0L, 3L), listOf(3L)), published)
  }

  @Test fun burstConvergesWithoutAnotherSelection() {
    val live = tabs(6)
    val selected = live.last()
    var now = 500L
    val checks = mutableListOf<Long>()
    while (true) {
      checks += now
      now = enforcePageBudget(live, selected, 2, now, {}, live::remove) ?: break
    }
    assertEquals(listOf(500L, 30000L, 30100L, 30200L, 30300L), checks)
    assertEquals(listOf(4L, 5L), live.map { it.id })
  }

  @Test fun protectedPagesCountAndFailedDiscardsDoNot() {
    val live = tabs(6)
    val selected = live[2]
    live[0].playingAudio = true
    live[1].autoDiscardable = false
    live.last().lastShown = 0 // newly opened in the background
    var publications = 0
    assertNull(enforcePageBudget(live, selected, 2, 40000, { publications++ }) { it.id != 5L && live.remove(it) })
    assertEquals(1, publications)
    assertEquals(listOf(0L, 1L, 2L, 5L), live.map { it.id })
    live[0].playingAudio = false
    live[1].autoDiscardable = true
    assertNull(enforcePageBudget(live, selected, 2, 41000, { publications++ }, live::remove))
    assertEquals(listOf(1L, 2L), live.map { it.id })
    assertEquals(2, publications)
  }

  @Test fun aChangedFormStaysAndAnotherPageGoes() {
    val live = tabs(4)
    val asked = mutableListOf<Long>()
    fun check(now: Long) = enforcePageBudget(live, live.last(), 3, now, {}) { asked += it.id; it.askedToUnload = true; true }
    assertNull(check(40000))
    // While the oldest page is asked, no other has to go.
    assertNull(check(40001))
    assertEquals(listOf(0L), asked)
    live[0].askedToUnload = false
    live[0].formKeptUntil = 100000
    assertNull(check(40002))
    assertEquals(listOf(0L, 1L), asked)
  }

  @Test fun fiftyPreviewsStayWithinBudgetAndDiscardKeepsTheLastPicture() {
    val visible = mutableSetOf<Int>()
    val pictures = TabPictures<Int>(4 * 1024 * 1024) { visible.remove(it) }
    fun capture(id: Int) {
      assertTrue(pictures.begin(id))
      assertTrue(pictures.finish(id, 480 * 960 * 4))
      visible.add(id)
    }
    for (id in 0 until 50) {
      capture(id)
      assertTrue(visible.size <= 2)
    }
    assertEquals(setOf(48, 49), visible)
    capture(48)
    capture(50)
    pictures.invalidate(48, keepPicture = true)
    assertEquals(setOf(48, 50), visible)
    pictures.invalidate(50)
    assertEquals(setOf(48), visible)
    pictures.clear()
    assertTrue(visible.isEmpty())
  }

  @Test fun invalidatedSnapshotsKeepSlotsUntilDelivered() {
    val (a, b, c) = tabs(3)
    val pictures = TabPictures<Tab>(10) { it.picture = null }
    assertTrue(pictures.begin(a))
    assertFalse(pictures.begin(a))
    assertTrue(pictures.begin(b))
    pictures.invalidate(a)
    assertFalse(pictures.begin(c))
    assertFalse(pictures.finish(a, 5))
    assertTrue(pictures.begin(c))
    pictures.clear()
    assertFalse(pictures.finish(b, 5))
    assertFalse(pictures.finish(c, 5))
    assertTrue(pictures.begin(c))
    assertFalse(pictures.finish(c, 11))
  }
}
