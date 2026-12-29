package works.airos.summit.browser

import android.net.Uri
import org.wpewebkit.wpeview.WebPage
import java.util.UUID

/** Android may offer a directory document without granting access to its
 * children. Start the system tree picker there so the person grants that
 * access explicitly, and only if the page actually takes the drop. */
internal class FolderDrop(val page: WebPage, val uri: Uri) {
  val type = "application/x-summit-directory-" + UUID.randomUUID()

  // The script runs in an isolated world. Only its temporary chooser has
  // this drop's token. File inputs need the expanded list, while a drop
  // listener needs the directory itself for webkitGetAsEntry().
  fun dispatch(x: Float, y: Float) {
    if (!x.isFinite() || !y.isFinite()) return
    page.callAsyncJavascriptInWorld("summit-folder-drop", """
      const point = { clientX: $x * innerWidth, clientY: $y * innerHeight };
      const target = document.elementFromPoint(point.clientX, point.clientY);
      if (!target) return;
      const field = target instanceof HTMLInputElement && target.type === 'file' && target.webkitdirectory;
      const send = (type, dataTransfer) => !target.dispatchEvent(new DragEvent(type,
          { ...point, dataTransfer, bubbles: true, composed: true, cancelable: true }));
      const preview = new DataTransfer();
      preview.items.add(new File([], '', { type: 'inode/directory' }));
      send('dragenter', preview);
      const accepted = send('dragover', preview);
      if (!accepted && (!field || target.matches(':disabled'))) {
          send('dragleave', preview);
          return;
      }
      const picker = document.createElement('input');
      picker.type = 'file';
      picker.accept = '$type';
      picker.webkitdirectory = field;
      picker.oncancel = () => send('dragleave', preview);
      picker.onchange = () => {
          if (!target.isConnected) return;
          const data = new DataTransfer();
          for (const file of picker.files) data.items.add(file);
          if (!send('drop', data) && field && !target.matches(':disabled')) {
              target.files = data.files;
              target.dispatchEvent(new Event('input', { bubbles: true, composed: true }));
              target.dispatchEvent(new Event('change', { bubbles: true }));
          }
      };
      picker.click();
    """.trimIndent(), null)
  }
}
