package works.airos.summit.browser

import androidx.test.platform.app.InstrumentationRegistry
import java.nio.file.Files
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import works.airos.summit.core.SummitCore

/** Exercise the actual Android profile bridge with a disposable profile and no sync helper. */
class ContainerHistoryTest {
  @Test fun separateVisits() {
    val context = InstrumentationRegistry.getInstrumentation().targetContext
    val folder = Files.createTempDirectory(context.cacheDir.toPath(), "history").toFile()
    val containers = folder.resolve("Containers")
    val work = Container.Work.id
    val own = containers.resolve("$work/own.json")
    val shared = "https://home.example/"
    val project = "https://projects.example/"
    fun open() {
      val status = JSONObject(SummitCore.open(folder.path, "", containers.path))
      assertTrue(status.toString(), status.getBoolean("writable"))
    }
    fun visits(source: Int) = SummitCore.historyPages(0, source).map { it.url }.toSet()
    fun suggests(container: Int, text: String, url: String) =
      SummitCore.match(text, complete = false, container = container).pages.any { it.url == url }
    fun frequent(container: Int) = JSONArray(TabRules.frequentSites(8, container))

    try {
      open()
      SummitCore.visit(shared, "Home", work)
      assertEquals(setOf(shared), visits(0))
      assertEquals("", SummitCore.setOwnHistory(work, on = true, merge = false))
      assertTrue(visits(work).isEmpty())
      SummitCore.visit(project, "Project", work)
      val time = SummitCore.visit(project, "", work)
      SummitCore.setVisitTitle(project, time, "Project pages", work)
      AddressNative.typed(1, "https://shortcut.example/")
      AddressNative.committed(1, project, "Project pages", work)
      assertEquals("", SummitCore.save(wait = true))
      assertFalse(folder.resolve("profile.json").readText().contains("shortcut.example"))
      assertTrue(own.readText().contains("shortcut.example"))

      open()
      assertTrue(SummitCore.hasOwnHistory(work))
      assertEquals(setOf(shared, project), visits(-1))
      assertEquals(setOf(shared), visits(0))
      assertEquals(setOf(project), visits(work))
      assertEquals("Project pages", SummitCore.historyPages(0, work).single().title)
      assertTrue(suggests(work, "projects", project))
      assertFalse(suggests(0, "projects", project))
      assertTrue(suggests(0, "home", shared))
      assertFalse(suggests(work, "home", shared))
      assertEquals(project, frequent(work).getJSONObject(0).getString("url"))
      assertEquals(0, frequent(0).length())
      assertEquals("", SummitCore.historyItem(project))
      assertTrue(SummitCore.resolve("projects.example", container = work).secure)
      assertFalse(SummitCore.resolve("projects.example").secure)

      SummitCore.visit(shared, "Home at work", work)
      SummitCore.removeHistory(shared, work)
      assertEquals(setOf(shared), visits(0))
      assertEquals(setOf(project), visits(work))
      SummitCore.clearOwnHistory(work, 0)
      assertEquals(setOf(shared), visits(0))
      assertTrue(visits(work).isEmpty())
      assertFalse(own.readText().contains("projects.example"))
      assertFalse(own.parentFile!!.resolve("own.json.1").readText().contains("projects.example"))
      SummitCore.visit(project, "Project", work)
      assertEquals("", SummitCore.setOwnHistory(work, on = false, merge = true))
      open()
      assertFalse(SummitCore.hasOwnHistory(work))
      assertEquals(setOf(shared, project), visits(0))

      assertEquals("", SummitCore.setOwnHistory(work, on = true, merge = false))
      SummitCore.visit(project, "Project", work)
      PrivacyNative.forgetSite(project)
      assertEquals(setOf(shared), visits(-1))
      SummitCore.visit(project, "Project", work)
      // An unfinished clear from before this visit must leave it alone.
      PrivacyNative.forgetHistorySince(0, System.currentTimeMillis() / 1000 - 60)
      assertEquals(setOf(project), visits(work))
      assertEquals(setOf(shared), visits(0))
      PrivacyNative.forgetHistorySince(0, Long.MAX_VALUE)
      assertEquals("", SummitCore.save(wait = true))
      open()
      assertTrue(visits(-1).isEmpty())
      SummitCore.visit(project, "Project", work)
      assertEquals("", SummitCore.setOwnHistory(work, on = false, merge = false))
      open()
      assertTrue(visits(-1).isEmpty())
      assertFalse(own.exists())
    } finally {
      SummitCore.save(wait = true)
      folder.deleteRecursively()
    }
  }
}
