# Engine web tests

After building the [Linux engine](../../../docs/linux.md) for x86_64, run
`tools/linux/test-web.sh` from the checkout. Use the same `SUMMIT_LINUX_ROOT`
as the engine build. The script builds the optional `summit-web-tests` target,
then runs the cases in an offline Docker container with a headless WPE display
at 640 × 480. The tests use the installed engine, so rebuild it after changing
the engine patch.

Set `SUMMIT_WEB_TEST_MEDIA_IMAGE` to an image with the GStreamer base, good
and bad runtime plugins to include the tests in `media/`. The build image
only has the development packages. Capture tests use WebKit's mock devices.

The runner opens a fresh view for each case in this directory.

* An HTML page sets its title to `PASS` when it finishes. Set the title to
  `FAIL` followed by a space and an explanation to report an error immediately.
  A page that never reports a result times out after ten seconds.
* For a real mouse click, set the title to `CLICK x y` with a point of the
  page. A click by a script starts at the control itself, a real one at the
  part under the pointer, such as the button inside a file field. The runner
  answers the panels this opens: a file field gets the test's own file and a
  color field `#123456`. See `control-parts-click.html`.
* `TOOLTIP x y expected text` checks the page tooltip at that point and
  its dismissal at the bottom right of the view. Leave that corner empty.
* Set the title to `ESCAPE 1`, then `ESCAPE 2` and so on to send successive
  Escape key presses to the focused element.
* For a real wheel, set the title to `WHEEL x y delta count`: that many notches
  40 ms apart, which scroll down. `SWIPE x y delta count` is the same as two
  fingers on a touch pad that leave it at the end. See `wheel-in-frames.html`
  and `swipes-in-a-row.html`.
* `HISTORY SWIPE` sends horizontal touchpad strokes to the three areas of
  `history-swipe.html` and checks the engine's verdict on each stroke.
  A scroller and a wheel handler each have to prevent a history change.
* For HTTP tests, name the page `name.http.html`. It runs at the root of a
  private loopback server inside the offline container. A request to
  `/echo-header` returns the bytes of the `X-Summit-Test` request header.
  The paths `/status/200`, `/status/204`, `/status/205` and `/status/304`
  return the indicated status with no payload.
* For a rendering comparison, place `name-ref.html` beside `name.html`.
  The visible pixels must match exactly when each file finishes loading.
  Use self-contained, static pages for these tests.
* A JavaScript file runs synchronously in a blank page. Throw an exception
  on failure. Keep the scripts compatible with the standalone `jsc` shell.

For a case that requires a WPE feature, put it under
`features/<identifier>/`, for example `features/MoveBefore/`. When running the
suite from this directory the runner enables that feature on the case's view.
An unavailable feature fails the test. Browser defaults and other test views
are unchanged.

The executable also accepts a different local test directory as its sole
argument. A missing or empty directory, a failed case, a timeout or a web
process exit makes the command fail.
