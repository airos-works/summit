# Summit for Android: tests that need a person

What the automated runs (WPT over WebDriver, Speedometer, CPU sampling, screenshots
over adb) cannot check: touch, the keyboard, folding, sound, permission prompts and
how things feel. Run them on a real phone (the OPPO Find N2 is the reference: foldable,
Snapdragon 8+ Gen 1) with the latest debug APK
(`android/app/build/outputs/apk/debug/app-arm64-v8a-debug.apk`).

Use a release build for section 7 (battery and heat): a debug build runs the UI
partly interpreted (docs/android.md, Release builds).

Note the result next to each item (pass, fail and what happened), with the date.

## 1. Page layout and zoom

1. Open a desktop site without a viewport tag (e.g. `https://info.cern.ch/`, an old
   forum). It is shown whole, fitted to the width, readable after zooming in.
   A page with `width=N` in its viewport tag (Speedometer: 850) is laid out at N and
   fitted too, as in Chrome.
2. Pinch to zoom in and out on a heavy page (a news site). Zoom follows the fingers,
   stops at the fitted width and at 5x. Note whether it stutters.
3. Rotate the phone with a zoomed page. The page refits to the new width.
4. Mobile sites (`width=device-width`): no horizontal scrolling, text not tiny.
5. Not done yet, note how much it is missed: double-tap to zoom, keeping the zoom
   when rotating or folding.
6. Leave a busy page (a news site, a chart page) open in portrait for a few minutes,
   scroll and tap around: note any page that stops updating (frozen content, buttons
   that do nothing) and whether rotating or switching tabs brings it back. (summit#310
   was this: fixed on 30 Nov, an iframe's canvases were drawn at 2.2x too many pixels
   on zoomed-out pages and Adreno's MSAA faulted on them.)

## 2. Foldable and tablet

1. Fold and unfold with a page open, several times, also while it loads and while a
   video plays. The page refits each time, nothing is lost, the tab strip appears on
   the inner screen and goes on the outer one.
2. Inner screen: split screen with another app, then resize the split. Summit relays
   out without blank areas.
3. Inner screen, landscape: tabs strip, new tab, closing tabs, switching tabs.

## 3. Keyboard and text input

1. Tap a text field: the keyboard comes up, with the right layout for e-mail,
   number, URL and password fields.
2. A page that focuses a field by itself (a search page, Speedometer's TodoMVC): no
   keyboard until the field is tapped.
3. Tap outside the field: the keyboard goes away. Back hides the keyboard first,
   then navigates back.
4. Type, use autocorrect and suggestions, delete words, paste. Text in the field is
   what was typed (no doubled words).
5. Hardware keyboard if available: typing, Tab between fields, shortcuts.
6. Open a page, go to another app, end Summit (`adb shell am kill works.airos.summit`), go back to it and tap the
   address bar as soon as the window is there: the keyboard comes up and stays (#1282). A link from another app
   while an address is typed still shows its page and puts the keyboard away.

## 4. Fonts and images (fixed on 29 Nov: WOFF2 and AVIF did not load)

1. Sites with Google Fonts or other web fonts (most news and product sites): the
   site's own fonts, not a fallback.
2. A page with AVIF images (e.g. `https://jakearchibald.com/2020/avif-has-landed/`):
   the images show.

## 5. Video and audio

1. YouTube (mobile site): plays, seeks, fullscreen, rotate in fullscreen, exit
   fullscreen. Sound on the speaker and on Bluetooth headphones.
2. Lock the screen while audio plays: note what happens (no lock-screen controls
   yet; Media Session is not on Android yet).
3. A video call (meet.jit.si or a WebRTC test page): the camera and microphone
   prompts appear, both directions work, the other side hears no echo.

## 6. Extensions

1. Install uBlock Origin (Firefox add-ons site) and a Chrome Web Store extension;
   open each one's popup from the toolbar; ads are blocked.
2. 1Password: sign in, fill a login form.
3. Long-press a link: the extensions' menu items are there and work.
4. Restart Summit: extensions and their menu items are still there.

## 6b. Screen reader (TalkBack)

Settings > Accessibility > TalkBack on. On a page with headings, links, a
form and a list (Wikipedia is good):

1. Swipe right through the page: each heading, link, button and field is read
   with its role ("heading", "link", "button", "edit box"), in reading order.
2. Touch and drag over the page: what is under the finger is read and boxed.
3. Double-tap a link (it opens), a check box (its state is read), a text
   field (the keyboard opens; type, and what is typed is echoed).
4. Scroll with two fingers, then touch the page again: the box is on what is
   under the finger, not where it was before scrolling.
5. A page that updates itself (a chat, a live score): the update is read.
6. TalkBack off: the page is as fast as before.

## 7. Battery and heat

1. Browse normally for 30 minutes on battery (not charging), then note the battery
   drop and Settings > Battery's share for Summit. Repeat with Chrome for the same
   sites if there is time.
2. Leave Summit in the background with several tabs for an hour: battery share
   near zero, the phone does not warm up.

## 8. Other

1. Downloads: download a file, open it from the downloads list.
2. File upload: choose a photo; take one with the camera from a file field.
3. Permissions: location, notifications (a site that sends one; tap it).
4. Private tab: nothing kept after closing it.
5. Passwords (#487): with 1Password, Bitwarden or Google as Android's autofill
   service (Settings › Passwords & accounts), tap a site's user name field: the
   service's list shows below it, a pick fills user name and password (also in
   a login frame of another site, with that site's logins); signing in with
   new ones offers to save them, but not in a private tab.
6. Create a passkey in Summit, then sign in with it. Check the site and
   account on both prompts. Cancel a second request and check that the site
   gets no credential. On Android 14 or later repeat with **Android password
   manager** using a provider that trusts this build. The
   [test provider](../tests/android-passkeys/README.md) works on a disposable
   emulator. Also check that private and Tor tabs offer neither store.

## 9. Interop on the phone (needs the phone for ~10 minutes, no input)

The full runs on 30 Nov left some tests failing only on the phone (see
docs/android.md). Re-run them with screenshots kept, phone unlocked and
folded (the four accessibility tests should now pass: phone runs get 3x
the time):

    . ~/android/env.sh
    ANDROID_SERIAL=<phone> tools/android/run-wpt.sh \
        /data3/airos/summit-android/wpt-android-n24 OUT \
        /accname/name/comp_name_from_content.html /html-aam/names.html \
        /html-aam/roles.html /wai-aria/role/roles.html \
        /css/css-flexbox/flexbox-order-only-flexitems.html \
        /css/css-flexbox/flex-lines/multi-line-wrap-with-column-reverse.html \
        /css/css-scrollbars/textarea-scrollbar-width-none.html \
        /html/semantics/text-level-semantics/the-bdi-element/bdi-auto-dir-default.html \
        --reftest-screenshot=fail --log-raw=OUT.raw

and, on `wpt-android`, the highlight tests
(`/css/css-highlight-api/highlight-text-decorations.html`,
`/css/css-highlight-api/painting/custom-highlight-painting-003.html`,
`/css/css-highlight-api/painting/custom-highlight-painting-below-target-text.html`)
with `webrtc/simulcast/h264.https.html` and
`webrtc-encoded-transform/script-transform-generateKeyFrame.https.html`.
Afterwards: `adb shell settings put system accelerometer_rotation 1`.

