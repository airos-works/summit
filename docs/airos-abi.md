# Summit's minimum air/OS

`tools/release/airos-minimum` names the oldest image we support for the
browser, WebKit and WebKitLegacy, currently **hrev60207-4896** (8494c81aba).
This is a tested floor. Earlier images may also work. The SDK can advance
between image releases. Stock Haiku packages keep their release requirement.

## How the floor was chosen

The audit used the x86_64 and arm64 packages of 20261226.2106, including the
helper programs, bundled libraries and Mesa. The full inventory in
`tools/release/airos-imports.txt` records imported names, including symbol
versions, grouped by providing library. Lines prefixed by an architecture
apply only there. Comparing dynamic imports against the two baseline systems
gave 3,102 distinct matches on x86_64 and 3,082 on arm64. Matching by bare
name alone would also count imports from libstdc++.

These are the additions beyond R1/beta6, grouped by the first implementation
in the air/OS history. The comparison uses the x86_64 release for beta6.
The two architectures mangle BString's va_list parameter differently.

| Library | Imported interfaces | First revision | Commit |
| --- | --- | --- | --- |
| libbe | BPrivate::get_display_frame | hrev60097-335 | 94f6fc4197 |
| libbe | BScreen::DeviceScale | hrev60206-1459 | 4843681f80 |
| libbe | BView::Private::StrokeFrameLineArray | hrev60206-1460 | fefba40e07 |
| libroot | getauxval (arm64) | hrev60207-2000 | 57dc51dcf8 |
| libgame | BDirectWindow::MarkDrawingBitsStale (x86_64 Mesa) | hrev60207-2086 | 0acdbac766 |
| libbe | BAccessible type information, lifetime, actions, properties, hierarchy, notifications and text methods, BPrivate::accessibility_notify and gAccessibilityEnabled | hrev60207-2237 | 1fa68a8f2e |
| libneural | BSpeechRecognizer construction, configuration, model and language queries, Start, Feed, Finish, Cancel and ErrorDetails | hrev60207-2538 | 2c030c184e |
| libroot | Fortified calls for fgets, memcpy, memmove, memset, read, readlink, snprintf, sprintf, stpcpy, strcat, strcpy, strncat, strncpy and vsnprintf | hrev60207-3549 (integrated at 3552) | def44109ff, 4236e95d9f |

The last added symbol alone cannot establish compatibility. The reviewed
headers in `tools/release/airos-headers.sha256` include message and server
protocols, accessibility, private media and network interfaces, window
information, column list views and private syscall declarations. Calls
including _kern_block_thread, _kern_debugger and directory operations still
use the same interfaces. Between the floor and SDK hrev60207-5073, BListView
uses part of its existing reserved space for state, retaining the size and
virtual slots. BView's private _CreateSelf changed parameters and BStringFormat
gained a nonvirtual copy constructor. The packages import neither changed
method. The other tracked headers matched.

From SDK 5073 to 5087 (0692778572), the only tracked change was the
declaration of the private, nonvirtual `BMessage::_ClearBody()` helper
(6a7cd93367). It leaves the object layout, virtual slots and flattened
message format unchanged. Neither architecture imports the helper. The
20261227.0754 packages passed the import checks against both 5087 SDKs.

SDK 5104 (9715361be9) adds window color effects (d198a59534). `Window.h`
gained an include and a friend declaration, so the size, virtual slots and
members of BWindow are the same. `ServerProtocol.h` gained
`AS_SET_WINDOW_EFFECTS` at the end of the list, just before `AS_LAST_CODE`:
every earlier message keeps its number, and Summit uses neither of the two.
The packages do not import `set_window_effects`. This was a comparison of the
source, not a run on the floor image.

SDK 5251 (ea98cc78b5) changes two private syscall declarations. It adds
`_kern_spawn_team` (5bab95c0db) at the end of `syscalls.h`, so every earlier
syscall keeps its number. `_kern_register_file_device` takes a second argument
(3cbfc8d5df). The packages import neither: their only `_kern_` imports are
`_kern_block_thread`, `_kern_debugger`, `_kern_open_dir`, `_kern_read_dir` and
`_kern_rewind_dir`, whose declarations are the same. Both SDKs carry the same
`syscalls.h`, and the other 20 tracked headers match. This too was a comparison
of the source.

The time-range cookie clearing code also uses the indexed overload of
`BMessage::GetInt64`. Both the arm64 and x86_64 libbe.so in the 4896
updates export `_ZNK8BMessage8GetInt64EPKcil` at `LIBBE_BASE`.

Web Serial uses `cfsetispeed` and `cfsetospeed` to set the baud rate.
The arm64 and x86_64 4896 images both export these unversioned symbols
from `libroot.so`. The 4896 `termios.h` matches both 5095 SDKs.

The features of January 2027 (#1354 to #1377) added 45 names, the same on both
architectures: 37 of `BMenuField`, and `BButton::SetPopUpMessage`,
`BSplitView::ItemWeight`, `BTextView::LineHeight`, `BMenu::FindMarkedIndex`,
`BNode::Sync`, `BMessage::SetInt32`, `BDateTimeFormat::Format` and
`BFilePanel::SetMessage`. The libbe.so and libtracker.so of the published 4896
images of both architectures export all of them, with the same symbol versions.
`ProfileMenuField` derives from `BMenuField`, which brings in its virtual
functions. `MenuField.h` is the same in 4896 and SDK 5104. The object is 336
bytes with the headers of either, and the virtual tables of BMenuField (73
slots) and BView (66) have the same functions in the same order in the
libraries of both. On an x86_64 system of exactly 4896 a build of ac75de26b
ran: the menus in Settings, the sidebar on the other side, a small window's
button with its menu arrow, a name edited in its row, the export of page tweaks
and a watched page with the time of its last check. `BMessage::SetInt32`, used
in a second try, and the sync of a stored font file were not looked at. arm64
was a static check.

On the published x86_64 image of exactly 4896, pkgman installed all three
packages rebuilt from the published payloads with the new requirement.
It also updated Brotli. Summit launched and read a Desktop file through a
file field and a drop zone, including a second read. The arm64 comparison used
the libraries and headers of the matching 4896 update. It was a static check.

## When a check fails

The air/OS workflow runs the following check on each final staging directory
before packaging. The SDK sysroot contains boot/system/lib and develop headers.

```sh
python3 tools/release/airos-abi.py "$ARCH" "$STAGE" "$SYSROOT"
```

The check also runs on a local build, before front-end code lands: `STAGE` is
then a folder with the `Summit` binary alone. A program for the check can be
linked without the engine, with `-Wl,--unresolved-symbols=ignore-all`, so for
the second architecture only the front end has to be compiled.

A new import from a tracked library, a changed header, a missing input or
an empty audit stops the build. The loader check runs separately. The audit
does not see dynamically looked-up names, a new OS library outside
`airos-libraries.txt`, or changes in untracked headers. Extend those lists
when introducing such dependencies and check runtime behaviour on the floor.

Use `--list` on a tree containing the unpacked packages of each architecture
to inspect imports. Compare additions with `nm -D --defined-only` on the
corresponding library from the minimum image. Inspect header changes for
object sizes, virtual slots, inlined code, messages and syscall numbers before
updating the hashes. If a new interface is essential, raise the minimum to a
published image that supplies it, install the packages on that image and
repeat the launch and feature checks. Keep the SDK revision in the release
notes for build provenance.
