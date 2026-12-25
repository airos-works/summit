# Clipboard and native drag and drop

Added 2 October 2026 for [issue #14](https://github.com/jmgasper/summit/issues/14)
(drag and drop files into the browser) and
[issue #15](https://github.com/jmgasper/summit/issues/15) (paste, for example a
screenshot into a GitHub issue).

## What the user sees

- **Pasting an image.** An image on the clipboard pastes into pages that
  accept files from the clipboard: GitHub's issue and comment editor uploads a
  pasted screenshot and inserts its Markdown link, as in other browsers. Haiku's
  Screenshot (*Copy to clipboard*, or `screenshot -c`) and ShowImage put a
  BBitmap on the clipboard; pages receive it as a PNG file named `image.png`.
  PNG, JPEG, GIF or WebP data that an application puts on the clipboard under
  its MIME type is passed through as it is.
- **Pasting into editable content** (a mail compose box, a rich text editor)
  inserts the clipboard's HTML, or its image, or its text. Before, only plain
  text fields took a paste; editable content received nothing.
- **Copy Image** (the page context menu) puts the image on the clipboard as PNG
  data and as a BBitmap, so it pastes into pages and into Haiku applications.
- **Dropping files.** Files dragged from Tracker onto a page are offered to it
  as an HTML drag: drop zones highlight and receive the files (GitHub uploads
  an image dropped on its editor; `<input type="file">` takes a dropped file).
  Files dropped where the page takes nothing open in new tabs beside it, and
  the page stays as it is; a disabled file field takes nothing and opens
  nothing.

## How it works

The original clipboard and file-drop support is in the engine. Page drags also
use the browser’s bookmarks bar and tab strip, described below.

- **Clipboard** (`Source/WebCore/platform/haiku/PasteboardHaiku.cpp`). The
  pasteboard asks the UI process for the clipboard since #453 (see below); it
  used to read `be_clipboard` in the web process. `fileContentState()` reports an image when the clipboard holds
  image data or a BBitmap archive (`image/bitmap`, `image/x-be-bitmap`), and
  `read(PasteboardFileReader&)` hands it to the page as a file: a BBitmap is
  converted to PNG with the Translation Kit. Upstream WebCore only lets Cocoa
  pages see pasted or dropped files (`DataTransfer::allowsFileAccess()`, see
  webkit.org/b/271957); Haiku now follows the Cocoa rule (files for paste and
  for file drags, none for other drags). Only the web's own string types are
  listed in `clipboardData.types` (BBitmap archives and application-private
  fields stay hidden).
- **Rich paste.** Editor's paste on GLib-style ports asks the pasteboard for a
  web content reader, which the Haiku pasteboard never implemented, so
  editable content received nothing. On Haiku it now uses the pasteboard's
  own `documentFragment()` (HTML, else an image as an `<img>` with a blob URL,
  else plain text).
- **Drops.** `BWebKitView::MouseMoved()` sees the drag message of a drag from
  another application. A drag that carries refs becomes a WebKit drag (entered,
  updated, exited; `WasDropped()` performs it) with the files' paths
  (`viewDragHaiku` → `WebView` → `WebPageProxy::dragEntered` and the rest).
  `DragData` carries file names over IPC on Haiku as on Cocoa, `DragDataHaiku`
  answers from them, and a drag-and-drop `Pasteboard` holds the drag's files
  instead of reading the clipboard (before, a drop read the clipboard and a
  drag that started in a page wrote it). WebKit's generic path already grants
  the network process access to dropped files, which uploads need. For a
  drop the page does not take, WebCore loads the first file in the tab; the
  UI process only lets a web process navigate to a file it was given read
  access to, so `WebPageProxy::performDragOperation` now grants it (as GTK
  does) and sends the drop once the grant is in place. Before, the
  navigation was refused ("outside the sandbox") and nothing happened.

## The async clipboard API (#136)

`navigator.clipboard` and `ClipboardItem` were missing: WebKit turns the async
clipboard on by default only for the Cocoa, GTK, WPE and Windows ports, so copy
buttons that call `navigator.clipboard.writeText()` failed (AWS's console,
built with Cloudscape, said the copy failed; GitHub's and most documentation
sites' copy buttons do the same). `WebView.cpp` now turns on
`AsyncClipboardAPIEnabled`, `AsyncClipboardRichContentEnabled` and
`DOMPasteAccessRequestsEnabled`; `SUMMIT_ASYNC_CLIPBOARD=0` turns all three off.
As in other browsers the API exists only in secure contexts (https, localhost).

- **Writing** (`writeText()`, `write()`) needs a click or key press. It
  replaces the system clipboard, as a copy does: `writeCustomData()` used to add
  each type to whatever was there, so an earlier copy's HTML or image stayed
  and pasted along with the new text. A written PNG also goes on the clipboard
  as a BBitmap archive, as Copy Image does.
- **The page's origin and its custom types** (`setData("application/x-foo")` in
  a `copy` handler) are kept with the copy, serialized as GTK and WPE keep them
  (`org.webkit.haiku.custom-pasteboard-data`, a name pages never see as a
  type). `readOrigin()` and `readStringInCustomData()` read them back.
- **Reading** (`readText()`, `read()`) gets what the same site copied without
  asking. Anything else, copied by another site or another program, opens a
  **Paste** menu at the pointer (or in the middle of the page for a key
  press), as Safari does: choosing it lets the page read the clipboard once,
  Escape or a click elsewhere refuses (`NotAllowedError`). The page's web
  process waits for the answer, as in other WebKit browsers.
- `read()` offers one item with `text/plain`, `text/uri-list` and `image/png`
  (a BBitmap is converted). Not `text/html`: WebCore reads HTML for the async
  API only through `PasteboardWebContentReader::readHTML()`, which exists only
  for Cocoa, GTK and WPE.

Checked on the laptop (air/OS hrev60207+2112) on 30 October 2026, on
example.com with buttons calling the API: before, `typeof navigator.clipboard`
was `"undefined"`. After, `writeText()` resolved and `clipboard -p` printed the
text; `readText()` and `read()` + `getType("text/plain")` returned it without
a prompt; after `clipboard -c` put another program's text there, `readText()`
opened the Paste menu in the middle of the page, and Escape gave
`NotAllowedError` with the page responsive again.

## The clipboard belongs to the UI process (#453)

Since 12 December 2026 a web process never opens the system clipboard. The
web process drops the `BClipboard` its `BApplication` made
(`WebProcessMainHaiku.cpp`), and `PasteboardHaiku.cpp` reads and writes
through WebKit's cross-platform `WebPasteboardProxy` messages, which
`UIProcess/haiku/WebPasteboardProxyHaiku.cpp` answers:
`informationForItemAtIndex` lists the clipboard's fields and the types
`navigator.clipboard` may read, `readBufferFromPasteboard` /
`readStringFromPasteboard` / `readURLFromPasteboard` return one field, and
`writeCustomData` replaces the clipboard with one item (an empty item clears
it). A BBitmap archive crosses as plain RGBA pixels with a small header, which
the receiving side checks: the web process decodes page PNGs itself and the UI
process never decodes image data a page gave.

The UI process gives a web process the clipboard's contents only:
- for 10 seconds after the user did something in one of its pages that may
  paste: a key press or a click sent to it (`WebView.cpp`, WebDriver input in
  `WebAutomationSessionHaiku.cpp`), Edit › Paste, or a granted **Paste** menu
  of the async API;
- to a page whose settings let script paste (extension pages with
  `clipboardRead`: popups, offscreen documents, background pages);
- to the process that wrote what is there now.
The list of types is always given. Pages cannot tell the difference: WebCore
already refuses every read without a gesture or permission. The check stops a
web process taken over by a page from reading what the user copied elsewhere
(a password from the password manager) while the user is not acting in it, as
Safari's pasteboard access grants do. `SUMMIT_CLIPBOARD_GATE=0` turns the
check off; `SUMMIT_CLIPBOARD_LOG=1` logs every request and refusal on the
browser's stderr.

Checked on the X399 on 12 December 2026 with `tests/fixtures/clipboard.html`
(gate on, `SUMMIT_CLIPBOARD_LOG=1`): a copied selection with styles, a link
and an image pasted into StyledEdit (as text), into the page and another tab
(HTML, `image.png`), and into the installed, older Summit (HTML); a link copied
in that Summit pasted back with its HTML; StyledEdit's text and a
BBitmap-only clipboard (as Screenshot leaves it, pasted as a 40x30
`image.png`) pasted into the page; `write()` of a PNG left `image/png`, an
`image/bitmap` archive and the custom-data field on the clipboard;
`writeText()`/`readText()`/`read()` after a click worked, without a gesture
both gave `NotAllowedError`; another site's text opened the Paste menu and
choosing it gave the text; a private window copied and pasted rich text; the
`core-mv3-clip` extension read the clipboard without a click from its page and
its offscreen document. Every clipboard request in the log came through the
UI process and no web process crashed (its `be_clipboard` is null).

### PNG dimensions in the native clipboard (#516)

Older air/OS builds let the HVIF icon translator identify small PNGs.
It outranked the PNG translator and rendered a 64×48 image as a 64×64
icon. The air/OS [translator fix](https://github.com/airos-works/haiku/commit/649617b2e016e78399197fcc4034b32d3574bf7a)
requires the HVIF signature. The PNG icon support that caused this was
specific to air/OS. Upstream Haiku's `BIconUtils::GetVectorIcon` reads
vector icon formats only.

For older installations, `bitmapForPNG` in `PasteboardHaiku.cpp` asks the
Translation Kit for the matching translators and selects a PNG decoder.
A format hint alone still lets the icon translator win. If no PNG decoder
succeeds, the original PNG remains available on the clipboard.

Open `tests/fixtures/clipboard.html` in Summit, click **write(image)** and
run the following on air/OS before copying anything else.

```sh
g++ -std=c++17 tests/ClipboardBitmapTests.cpp -o /tmp/check-clipboard -ltranslation -lbe
/tmp/check-clipboard
```

The check reports the system's default translation separately and tests
the dimensions and every pixel of the clipboard archive. In x86_64 QEMU
the older HVIF translator reproduced the square bitmap before the change.
With both old and current translators the archive now matches the 64×48
fixture, and pasting back into the page preserves the PNG. Additional
32×79, 129×15, 64×64, 1×17 and 301×259 canvases retained their dimensions
and last pixel with both translator versions.

## Force Paste and Shift+right-click (#638)

Some pages cancel the `paste` event in password or confirmation fields, or
replace the context menu with their own (or with nothing).

- **Shift+right-click** shows Summit's own context menu wherever the page
  replaces it, as in Firefox. The page does not get that `contextmenu` event,
  so it can neither cancel the menu nor show its own. A right click without
  Shift still goes to the page. Preferences › Browsing › Context Menu
  ("Shift+right-click shows Summit's menu, even where a page replaces it",
  the profile's `shiftContextMenu`, on by default); on Linux the same switch
  is in Preferences beside AutoFill.
- **Force Paste**, in an editable field's context menu and in the Edit menu
  (air/OS and KDE; GNOME has no Edit menu, only the field's menu), types the
  clipboard's plain text into the focused field: the page sees
  `beforeinput` and `input` (`insertText`) as for typing, but no `paste`
  event, so it cannot refuse it. Only plain text, never the clipboard's HTML
  or images; Windows line ends become `\n`.

How: `EventHandler::sendContextMenuEvent` (`USE(SUMMIT)`), when Shift is
down and the page setting `ShiftClickContextMenuSummit` is on
(`UnifiedWebPreferences.yaml`, embedder setting; on by default), builds the
`contextmenu` event for the clicked node without dispatching it and hands it
to `ContextMenuController::handleContextMenuEvent`, which builds the menu the
port shows as for any right click. air/OS sets it with `SetPageSettings`'s
`shiftContextMenu`; Linux sets the WPE feature of that name
(`webkit_settings_set_feature_enabled`). Force Paste: air/OS's
`BWebKitView::ExecuteEditCommand(B_WEBKIT_FORCE_PASTE)` reads
`text/plain` from `be_clipboard` in the browser (the web process has no
clipboard, #453) and `WebView` runs `executeEditCommand("InsertText", text)`;
Linux reads the GTK or Qt clipboard and calls
`webkit_web_view_execute_editing_command_with_argument(view, "InsertText",
text)` (`Browser::forcePaste`).

Checked on 17 December 2026 in a QEMU air/OS VM on a page that cancels
`contextmenu` and `paste`: a right click showed the page's own menu;
Shift+right-click showed Summit's field menu and the page got no event;
Paste was refused by the page; Force Paste (from the field menu and from the
Edit menu) put the text in with `beforeinput`/`input` (`insertText`) and no
`paste` event; with the preference off Shift+right-click went to the page.

## Native page drags (#90)

The Haiku drag client now starts a native drag for HTML draggable elements,
selected content, links and images. The page receives drag progress and the
accepted operation on `dragend`. Skia supplies the drag preview and its hotspot;
the native view uses a bounded BGRA bitmap in view coordinates.

Each drag has its own pasteboard. Text, HTML and URLs cross the native boundary
under their MIME types. Custom string data carries its source origin, so pages
at the same origin can exchange card IDs and other custom formats; a different
origin receives only the standard public formats. The protected drag store
exposes types during hover without exposing values or file contents. Incoming
HTML is sanitized before scripts read it. The system clipboard keeps custom data too, since #136 (see above).

Page images supply PNG bytes. Tracker negotiates a file destination and the
browser writes the image and its MIME attribute. The export refuses to replace
a nonempty file or follow a destination symlink. Native applications can also
request MIME bytes directly. Incoming drops accept files, text, URLs, HTML and
PNG/JPEG/GIF/WebP data. For sources such as ShowImage that advertise a format
before producing its bytes, Summit requests that format asynchronously; a
navigation, another drag, a closed view or the five-second timeout invalidates
the pending reply.

The bookmarks bar accepts a page link with its title. Hovering over another tab
during a drag selects it, allowing a drop into that page; dropping a URL directly
on a tab navigates it. Native drag messages keep browser bookkeeping separate
from page-supplied format names.

## Checking it

`tools/bench/pages/clipboard-drop.html` reports every paste and drop: the
types, items and files the page received, image sizes, and previews.
`summitctl paste` performs Edit › Paste on the current page (no keyboard
needed on the shared desktop). `tools/bench/clipimage.cpp` puts an image file
on the clipboard as a BBitmap, as Screenshot does (`screenshot -c` works too),
and `tools/bench/dragsource.cpp` opens a small window that, when pressed,
drags the given files as Tracker does; `vnc-input.py drag` from it to the page
performs a drop with pointer events only.

Checked on the X399 on 2 October 2026 with a 320×200 PNG:

- Paste into the text area: `types` `["Files"]`, `items`
  `["file:image/png"]`, one file `image.png`, `image/png`, which decodes to
  320×200 (what GitHub's editor uploads).
- Paste into editable content: the same event, and the image is inserted as an
  `<img>` with a blob URL.
- Drop of a PNG and a text file from another application onto the drop zone:
  `items` `["file:image/png", "file:text/plain"]`, both files with their names,
  types and sizes, the image decodes and the text reads back.
- The same drop on the page's heading (no drop handler) opens the PNG in the
  tab, and Back returns to the page.
- Dropped on `<input type="file" multiple>`, both files are selected (its
  `change` event lists them) and the page stays.

`DataTransfer.items` was missing (undefined) until the engine turned on
`DataTransferItemsEnabled`, which defaults to on only for the Cocoa, GTK, WPE
and Windows ports; scripts that look at `items` before `files` (GitHub's
among them) threw.

For page drag checks, `tests/fixtures/drag-and-drop.html` provides a card board,
custom text/HTML data and preview, editable targets, a link and a generated
128×96 image. Serve it over localhost. Use a second localhost tab and a
127.0.0.1 tab to check same-origin and cross-origin custom data. Native pointer
input is required: dispatched JavaScript drag events do not exercise Haiku’s
drag session.

`tools/bench/negotiated-drag.cpp` is a MIME-only native source with an adjustable
reply delay. Use it to check delayed image/text/URL/HTML drops, navigation while
a reply is pending, and replies arriving after the timeout. The helper retains
the delivered message for its reply; copying a Haiku `BMessage` clears delivery
metadata ([Haiku implementation](https://github.com/haiku/haiku/blob/master/src/kits/app/Message.cpp)).

### Native acceptance, 21 October 2026 (#90)

An isolated airOS workstation bundle at `5b804d7` passed **23 native checks**
with real pointer drags. The complete payload build passed 30 steps, followed
by five steps for the preview pixel-format correction. The deployed library
hashes and all 1,456 modified engine source files matched the pinned patch.

- The original HTML5 demo, hosted locally, and the live
  `https://html5demos.com/drag` redirect both accept a dragged item into the bin.
  The live site redirects to `https://bestvpn.org/html5demos/drag`; its footer
  covers the first item, so the test used the visible second item without
  changing the page. The fixture board reorders C/A/B and reports a move.
- Plain text, original HTML and custom string data reach the page. The textarea
  receives the exact Unicode text; rich editing preserves bold text (the
  sanitizer adds style attributes, so this is checked semantically).
- Same-origin cross-tab drops retain custom data. A 127.0.0.1 destination hides
  the localhost custom type and value while receiving standard text and HTML.
  Hover handlers cannot read the protected values or files.
- A page image arrives as a 128×96 PNG file. Dragging it into Tracker saves
  `Image.png`, 361 bytes, with MIME type `image/png` and exact red/green/blue
  stripe pixels; the source reports a copy. Dragging that saved Tracker file
  back into a file input preserves its bytes, dimensions and pixels.
- StyledEdit inserts the exact selected Unicode text and newline into the
  textarea. A page link dropped on the bookmarks bar has the expected title
  and URL. Rejected drops report no accepted operation. Drags leave the system
  clipboard count unchanged.
- ShowImage's negotiated PNG drop succeeds. A delayed native image reply is
  accepted; replies after navigation or the five-second timeout are ignored.
  Negotiated text, URI-list and HTML also work, and script markup is stripped
  from the HTML. Source logs confirm the late replies were actually sent.

The owned test browser quit cleanly, fixture windows were closed and the pointer
was restored. Native drag-preview pixels and hotspot appearance were not
independently certified: VNC and BScreen captures omitted both Summit's preview
and a standalone control application's solid magenta drag bitmap. The native
session, bounded BGRA bitmap transport and functional drop checks above were
verified; this capture limitation is not a visual acceptance claim.

## Android (#1184, #1207, #1208)

WPE asks its display for the clipboard. `WPEClipboardAndroid.cpp` answers for Android, with `WPEClipboard.java` as its
Java side; an app that embeds WPEView adds what it needs through `WPEClipboard.Host` (in Summit `Clips.kt`).

- **What a page copies** (`navigator.clipboard`, `execCommand("copy")`, a `copy` handler, Ctrl+C) goes to Android's
  clipboard as text, HTML with its text, or a PNG picture. A picture, and text of more than 400,000 characters, is
  given as an address that Summit serves from memory (`SharedFiles.kt`), as one Android transaction holds a megabyte:
  it is there until the next copy, or until Summit ends.
- **From a private or a Tor tab** the clip is marked as sensitive (`EXTRA_IS_SENSITIVE`), also when Summit's own
  commands copy, so Android's preview does not show it.
- **What another app copied** is read when the person pastes, or when they allow a page to read it. Before that Summit
  asks Android only which kinds of content there are, which needs no reading. A picture in a format that WebKit does not
  take from the clipboard, such as WebP, arrives as PNG. The address of a file on the device is not given to a page.
- **A page that reads by itself** (`readText()`, `read()`, after a tap) gets what the same site copied. For anything
  else Summit asks "SITE wants to read the clipboard", every time.
- **In a text field** a long press offers Cut, Copy, Paste and Select all, as far as they can be used there. A password
  field has no Cut and Copy.
- **With a hardware keyboard** a page is told the letter pressed with Ctrl as the layout has it, so Ctrl+A is the key
  that types A. On a layout without Latin letters it is the letter that Android has for the key: Ctrl+V pastes there too.
- **Copy image** in a picture's menu copies the picture as the page shows it, without loading it again.
