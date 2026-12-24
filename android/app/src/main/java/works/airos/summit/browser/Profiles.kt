package works.airos.summit.browser

import android.content.Context
import android.util.Log
import org.json.JSONObject
import works.airos.summit.core.SummitCore
import java.io.File
import java.security.KeyStore

/** A profile is fixed for the life of the browser process, including asynchronous saves at quit. */
object Profiles {
  private var active: String? = null
  private fun preferences(context: Context) = context.getSharedPreferences("browser-profiles", Context.MODE_PRIVATE)
  private fun base(context: Context) = context.filesDir.resolve("profile")
  fun entries(context: Context, add: String = "") = JSONObject(SummitCore.browserProfiles(base(context).path, add.toByteArray()))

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
  fun noBackup(context: Context): File = if (id(context) == "default") context.noBackupFilesDir else context.noBackupFilesDir.resolve("Profiles").resolve(id(context))
  /** The name of a preferences file or of a key: a profile's own ends with its id, by which [delete] finds it. */
  fun preferenceName(context: Context, name: String): String {
    // "x-work" would be the default profile's, and go with a profile "work".
    require('-' !in name)
    return if (id(context) == "default") name else "$name-${id(context)}"
  }

  /**
   * Deletes a profile and all that is its own on this device (#826), not the default one or the one in use. "" or what
   * went wrong. It is noted first: a deletion that is cut short goes on at the next start.
   */
  fun delete(context: Context, id: String): String {
    if (id == "default" || id == id(context)) return "The profile in use and the default one stay."
    val error = SummitCore.beginDeletingProfile(base(context).path, id)
    if (error.isEmpty()) erase(context.applicationContext, id)
    return error
  }

  fun finishDeletions(context: Context) {
    val deleting = entries(context).optJSONArray("deleting") ?: return
    for (i in 0 until deleting.length()) deleting.getString(i).takeIf { it != "default" && it != id(context) }?.let { erase(context.applicationContext, it) }
  }

  private fun erase(context: Context, id: String) {
    // An identifier has only letters and digits.
    val end = "-$id"
    if (preferences(context).getString("selected", "") == id) preferences(context).edit().putString("selected", "default").apply()
    kotlin.concurrent.thread(name = "delete profile") {
      // The key first: without it nothing sealed with it can be read, saved sign-ins and the sync connection.
      var gone = runCatching {
        val keys = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        keys.aliases().toList().filter { it.endsWith(end) }.forEach { keys.deleteEntry(it) }
        keys.aliases().toList().none { it.endsWith(end) }
      }.getOrDefault(false)
      val own = context.dataDir.resolve("shared_prefs").list().orEmpty().map { it.removeSuffix(".bak").removeSuffix(".xml") }
        .filter { it.endsWith(end) && it != "browser-profiles" }.distinct()
      for (name in own) gone = context.deleteSharedPreferences(name) && gone
      val folders = listOf(base(context), context.cacheDir, context.noBackupFilesDir).map { it.resolve("Profiles").resolve(id).path }
      if (!SummitCore.eraseProfile(base(context).path, id, folders.toTypedArray(), gone))
        Log.w("Summit", "something of a deleted profile is left; the next start goes on")
    }
  }
}

enum class Container(val id: Int, val title: String, val color: Long) {
  // IDs and colours match the defaults on desktop (#528).
  Personal(1, "Personal", 0xFF285ABB), Work(2, "Work", 0xFFA44000),
  Banking(3, "Banking", 0xFF16684F), Shopping(4, "Shopping", 0xFFAA286B);

  companion object {
    fun find(id: Int) = entries.firstOrNull { it.id == id }
  }
}
