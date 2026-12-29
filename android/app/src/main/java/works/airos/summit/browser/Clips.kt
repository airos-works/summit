package works.airos.summit.browser

import android.content.ClipData
import android.content.ClipDescription
import android.content.ClipboardManager
import android.content.Context
import android.net.Uri
import android.os.PersistableBundle
import org.wpewebkit.wpe.WPEClipboard

/**
 * What Summit's own commands copy, and what the app adds for the pages' copies (WPEClipboard). From a private or a Tor
 * tab it is marked, so that Android doesn't show it as it is copied.
 */
object Clips {
  fun put(context: Context, clip: ClipData) {
    if (privateInFront(context))
      clip.description.extras = PersistableBundle().apply { putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true) }
    context.getSystemService(ClipboardManager::class.java)?.setPrimaryClip(clip)
  }

  fun put(context: Context, label: String, text: String) = put(context, ClipData.newPlainText(label, text))

  /** For the pages, before the first one. */
  fun attach(context: Context) = WPEClipboard.setHost(object : WPEClipboard.Host {
    override fun offer(type: String, content: ByteArray): Uri =
      SharedFiles.offerClip(context, if (type == "image/png") "Picture.png" else "Text.txt", type, content)

    override fun isPrivate() = privateInFront(context)
  })

  private fun privateInFront(context: Context) =
    Browser.get(context).visibleTab?.let { it.private || it.tor || it.visit != null } == true
}
