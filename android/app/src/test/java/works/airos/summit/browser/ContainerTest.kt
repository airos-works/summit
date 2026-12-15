package works.airos.summit.browser

import org.junit.Assert.*
import org.junit.Test

class ContainerTest {
  @Test fun savedSessionIdsAreStableAndDistinct() {
    assertNull(Container.find(0))
    assertNull(Container.find(9999))
    assertEquals(listOf(Container.Personal, Container.Work, Container.Banking, Container.Shopping),
      (1..4).map { Container.find(it) })
    assertEquals(Container.entries.size, Container.entries.map { it.color }.toSet().size)
  }

  @Test fun aPrivateTabCannotUseTheSourceContainersPersistentSession() {
    val source = Tab(1, false, "https://example.org/", container = Container.Work)
    assertSame(Container.Work, source.container)
    assertTrue(source.isolated)
    val privateTab = Tab(2, true, source.url, container = source.container)
    assertNull(privateTab.container)
    assertFalse(privateTab.isolated)
    val tor = Tab(3, true, source.url, tor = true, container = source.container)
    assertNull(tor.container)
    assertTrue(tor.isolated)
  }
}
