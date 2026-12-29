# Windows session restore with an extension

Use a disposable Windows account. These checks change the installed version
and replace the test session. Turn on session restore and install a test
extension with the tabs permission and a background worker. Confirm the
worker runs by having it log the result of `chrome.tabs.query({})`.

## Restoring history (#1114)

1. Install 0.1.540.1. Visit three pages with distinct titles in one tab,
   following links from the first to the second and then to the third.
   Close Summit normally. Save a copy of the test profile.
2. Install the version under test over 0.1.540.1. Start it with no URL.
   Back twice and Forward twice should give the second, first, second and
   third titles in that order.
3. Close and start twice more, closing as soon as the window appears.
   Start again and check Back and Forward.
4. Submit a form on the third page to a server that counts POST requests.
   Close and reopen. The restored page should say the form was not sent
   again. Go Back, then Forward and decline the resubmission prompt.
   The server should still have exactly one POST.
5. For a local test build, delay the extension startup callback indefinitely.
   Check that the window responds while the tab waits, the third page loads
   after 20 seconds, and Back still works. Use the saved profile from step 1.

On Windows 11, installing 0.1.868.1 over 0.1.540.1 passed steps 1–4.
A Windows 10 development build passed the delayed startup check.
The tab title can appear before the load starts. Time the request at
the server to distinguish the two.

## Hundreds of tabs (#1312)

Repeat with 400 saved tabs, each with a unique address and title. Poll the
tabs API while startup progresses. Once registration finishes, check every
index, address and title. With one selected tab and no other tabs loaded,
399 should have `discarded: true`. Check the server saw only the selected
page. Repeat without the extension and check that the browser creates just
one WebKit view. Count `tooltips_class32` windows owned by the browser before
hovering a control. This count should stay roughly constant as tabs are added.

On Windows 10 at 200% scaling the extension saw all 400 tabs in order at
the five-second sample, with 399 discarded. The test build created one
tooltip window, down from 402 with the 0.1.868.1 engine. Browser CPU time
over 40 seconds was about 1.9 seconds in both runs.

To measure responsiveness, send the main window a `WM_NULL` message with
`SendMessageTimeoutW` every 25 ms for 40 seconds after it appears. In one
run per build, the longest wait fell from 172 ms to 33 ms. These are
individual observations on the test PC. Repeat on the same machine with
the same saved session when comparing builds.
