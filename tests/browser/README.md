# Browser regression tests

## Run a local website in Summit

From the checkout, run the command below and open the printed address in
a disposable Summit profile within a minute. Python 3 serves only the test
files and endpoints on loopback. The page writes cookies and storage.

```sh
python3 -B tests/browser/webcheck.py
```

The page and terminal show the result. A missing check, a script error,
a wrong answer or no report within 60 seconds fails the run. Android gets
120 seconds to allow for a cold start. The checks run without a public
site, account, language model or particular system font. The manual run
checks page behavior and canvas pixels. Click the red tile to see it turn
yellow.

| What runs | What a regression can break |
| --- | --- |
| Grid, container queries, flex wrapping, RTL, inherited custom properties and `:has()` | Layout after a resize, direction change or checkbox click |
| Aspect ratio, logical edges, tables, floats, columns and positioned elements | Resizing, changes of writing direction, wrapping and clearance |
| ResizeObserver, dynamic stylesheets and disclosure widgets | Notifications, style changes and content appearing or collapsing |
| Text ranges, sticky headers, transforms, clipping and shadow DOM | Wrapping, scrolling, hit testing, slots and event targets |
| Animation paused and cancelled | Intermediate positions and return to the original layout |
| Dynamic module imports and custom elements | Component upgrade, attribute changes and module reuse |
| A text field and a form submitted to a frame | Focus, selection, editing, validation, encoded fields, submitter, disabled controls, reset and same-origin access |
| Modal dialogs, inert controls, radio buttons, multi-select and number inputs | Keyboard focus, validation, selection and reset |
| Event delegation, mutation observers and editable ranges | Event order, DOM changes and editing across formatting boundaries |
| Multipart uploads, blob URLs, streams and message channels | Duplicate field order, file bytes, revocation and data transfer |
| HTTP redirect, cookies, worker, IndexedDB and web storage | Network and script visibility, transferred bytes and committed values |
| External SVG, canvas and compositing and a PNG round trip | Image dimensions, transforms, colors and encoding |
| History and frame navigation | Returning to the previous state and loading another document |
| Summit's highlight, Reader and translation scripts | Word selection, relative links, article content, preserving form values and restoring text after the site edits it |

The article runs the scripts from `resources/` in a controlled document.
The test supplies translated text directly. It does not exercise the native
menus, isolated script worlds or a translation model.

## What runs automatically

| Runner | Checks |
| --- | --- |
| [air/OS and Haiku packages](../../tools/haiku-vm/test-extension-handshake.py) | Website in the installed browser, QEMU screen and mouse click |
| [Linux x86_64](../../tools/linux/start-test.sh) | Website in the GNOME and KDE build-tree browsers, engine snapshot and pointer click |
| [Windows installer](../windows/Install.ps1) | Website through the installed launcher, including canvas readback. The background Windows session can lack a visible desktop. |
| [Android build](../../.github/workflows/android.yml) with x86_64 | Website, emulator screen and tap in the debug APK on Android 13 |

The visual checks sample 14 pixels per frame across a clip, an SVG,
a canvas stripe, a button, a gradient that flips and a translucent overlay
that becomes opaque. The runner finds the button in the image,
accounts for screen scale, activates it once and waits for the changed
pixels. A blank screen, stale frame or missing tile fails even if the page
reported success. For whole-viewport reference comparisons, use the
[WPE engine web tests](../engine/web/README.md).

For a local Android run, install Summit on a disposable, unlocked emulator
and use Python 3 with Pillow and `adb` on PATH. The runner removes its own
port forwarding when it finishes.

```sh
ANDROID_SERIAL=emulator-5554 python3 -B tests/browser/webcheck.py --android
```

## Run the fast tests without WebKit

The [shared core scenarios](../BrowserWorkflowTests.cpp) exercise address
handling after visits, private search, bookmark and reading list recovery,
site permissions, grouped tabs and sync, interrupted downloads and tab
unloading on desktop and mobile. The [individual scenarios](../scenarios)
exercise profiles, navigation, smart folders, content blocking, extension
APIs, the inspector and sync. The runner tests include intentionally
incomplete reports and images with missing or stale content.

```sh
cmake -S . -B build-host -G Ninja
cmake --build build-host --target summit_browser_workflow_tests summit_scenarios
ctest --test-dir build-host -L scenarios --output-on-failure
ctest --test-dir build-host -R 'summit_(browser_workflows|website_runner)$' --output-on-failure
```

To add a core scenario, put `SCENARIO(unique_name)` on its own line in a
source listed in `scenario_sources` in the root CMake file. Use `REQUIRE`
for checks. CMake registers each name as a separate test so a failed case
can run on its own with `ctest --test-dir build-host -R '^summit_case_unique_name$'`.

For a new page case add a named `check` to `index.html` or `interactions.js` and the same name
to `CHECKS` in `webcheck.py`. Exercise a user-visible result after a change
and include the actual and expected values in the failure. Run the page
in Summit too. CTest alone does not start the browser.

## Measure shared core coverage

On Linux with GCC, Ninja, the core build dependencies and Python, run

```sh
python3 -m venv build-coverage/venv
build-coverage/venv/bin/pip install gcovr==8.9
PATH="$PWD/build-coverage/venv/bin:$PATH" tools/ci/core-coverage.sh
```

The script clears previous counters in the coverage build before running
CTest. Open `build-coverage/coverage/index.html` to inspect missed lines by
file or read `summary.json` in the same directory. The report covers
`src/core` code compiled into `summit_core` on Linux. WebKit, the native
front ends and code exclusive to other platforms are outside that measure.

The [coverage workflow](../../.github/workflows/core-coverage.yml) runs
weekly and on demand. It builds the sync helper and passes
`build-coverage -DSUMMIT_SYNC_BIN="$PWD/build-sync"` to the script to
include a local WebDAV round trip. Download the `shared-core-coverage`
artifact for the report. A failed test or line coverage below 90% fails
the job. Function and branch counts are reported separately.
