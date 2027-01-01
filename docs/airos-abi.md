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

The time-range cookie clearing code also uses the indexed overload of
`BMessage::GetInt64`. Both the arm64 and x86_64 libbe.so in the 4896
updates export `_ZNK8BMessage8GetInt64EPKcil` at `LIBBE_BASE`.

Web Serial uses `cfsetispeed` and `cfsetospeed` to set the baud rate.
The arm64 and x86_64 4896 images both export these unversioned symbols
from `libroot.so`. The 4896 `termios.h` matches both 5095 SDKs.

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
