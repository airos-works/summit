package works.airos.summit.browser

import android.content.Context
import org.json.JSONObject
import works.airos.summit.core.SummitCore
import java.io.File

/** A profile is fixed for the life of the browser process, including asynchronous saves at quit. */
object Profiles {
  private var active: String? = null
  private fun preferences(context: Context) = context.getSharedPreferences("browser-profiles", Context.MODE_PRIVATE)
  private fun base(context: Context) = context.filesDir.resolve("profile")
  fun entries(context: Context, add: String = "") = JSONObject(SummitCore.browserProfiles(base(context).path, add))

  @Synchronized fun id(context: Context): String {
    active?.let { return it }
    val requested = preferences(context).getString("selected", "default") ?: "default"
    val selected = if (requested != "default" && entries(context).getJSONObject("profiles").has(requested)) requested else "default"
    active = selected
    return selected
  }

  fun switchOnLaunch(context: Context, id: String): Boolean =
    entries(context).getJSONObject("profiles").has(id) && preferences(context).edit().putString("selected", id).commit()

  fun directory(context: Context): File = if (id(context) == "default") base(context)
    else base(context).resolve("Profiles").resolve(id(context))
  fun files(context: Context): File = if (id(context) == "default") context.filesDir else directory(context).resolve("Android")
  fun cache(context: Context): File = if (id(context) == "default") context.cacheDir else context.cacheDir.resolve("Profiles").resolve(id(context))
  fun preferenceName(context: Context, name: String) = if (id(context) == "default") name else "$name-${id(context)}"
}

enum class Container(val id: Int, val title: String, val color: Long) {
  Work(1, "Work", 0xFF285ABB), Shopping(2, "Shopping", 0xFF8B3C89), Banking(3, "Banking", 0xFF16684F);

  companion object {
    fun find(id: Int) = entries.firstOrNull { it.id == id }
  }
}
