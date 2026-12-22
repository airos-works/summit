package works.airos.summit.browser

import org.json.JSONArray

/** PagesJni.cpp. */
internal object PagesNative {
  @JvmStatic external fun darkScripts(): String
  @JvmStatic external fun darkPatterns(privateTab: Boolean): String
  @JvmStatic external fun darkMessage(text: String, privateTab: Boolean): Boolean
  @JvmStatic external fun darkUnsaved(): Boolean
  @JvmStatic external fun forgetPrivateDark()
  @JvmStatic external fun darkens(url: String, privateTab: Boolean): Boolean
  @JvmStatic external fun setDarkSite(url: String, privateTab: Boolean, dark: Boolean): Boolean
}

/** A script of core's for every document, with its world, its handler and what stops it. */
internal class PageScript(json: JSONArray) {
  val world: String = json.getString(0)
  val handler: String = json.getString(1)
  val start: String = json.getString(2)
  val stop: String = json.getString(3)
}
