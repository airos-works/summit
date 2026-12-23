# Picture in Picture

A video can play in a small floating window above every other window, on all
workspaces, keeping the video's shape. It came in #74
([issue-fixes-2026-10-19b.md](issue-fixes-2026-10-19b.md)); #80 (20 October
2026) added a button on the video, airTime's controller over the picture and a
proper back-to-tab button.

![YouTube in the Picture in Picture window, paused, with the controller (200%)](screenshots/picture-in-picture.jpg)

## What the user sees

- **A Picture in Picture button on the video.** When the pointer is over a
  video that is big enough to be the page's video (at least 200x110 points,
  with its data loaded, 15 seconds or longer, or live), a small dark button
  with the Picture in Picture icon shows at the video's right edge, halfway
  down, as Firefox's does; under the pointer it widens to say "Picture in
  Picture". A click on it opens the window. It goes when the pointer leaves
  the video or rests for 3 seconds, while the page scrolls, and while that
  video is in the window. It is not shown for a video with
  `disablepictureinpicture`. It works where players cover the video with their
  own layers and take its right clicks (YouTube, also embedded in other
  pages), which is why the context menu's **Picture in Picture** was not
  enough.
- The other ways in are unchanged: the page's own button
  (`requestPictureInPicture()`), **Picture in Picture** on a video's context
  menu, **View › Picture in Picture** (Shift+Alt+P, the page's largest video).
- **The controller.** While the pointer is over the window (and when it
  opens), airTime's full screen controller lies over the bottom of the
  picture: dark glass, a timeline with the played part and the playhead,
  rewind, play/pause and fast forward, the speaker (a click mutes) with a
  volume slider, and the time ("0:16 / 0:30"; a click on it shows the time
  left). Rewind and fast forward skip 10 seconds; held down they keep skipping,
  five times a second. A click on the timeline seeks there, and dragging it
  scrubs. A live stream (or a video without its length yet) has no playhead
  and shows the time only. In smaller windows everything is scaled down
  (to 55%) and the volume slider, then the "/ duration", give way. The
  controller goes after 2.8 seconds without the mouse (not while the pointer
  rests on it, or on a paused picture) and at once when the pointer leaves
  the window.
- At the top: **back to the tab** (left) and **close** (right), dark glass
  squares. The back button now shows the usual "leave Picture in Picture"
  icon: the page's frame, the small picture in its bottom right corner and an
  arrow from it up into the frame. It selects the tab and ends Picture in
  Picture with the video still playing in the page.
- A click on the picture plays or pauses; dragging it moves the window.
  Keys: Space plays or pauses, Left and Right skip 10 seconds, Up and Down
  change the volume, M mutes.

## Automatic Picture in Picture (#719)

Off by default (`autoPictureInPicture` in the profile, synced, with the sites it
is off for). The shared part is `src/core/AutoPictureInPicture.{h,cpp}`: a page
script that reports the frame's best playing video, and a state machine that
says when a front end opens and closes the window.

- Leaving a tab moves its video to the window when it plays with sound, is at
  least 15 seconds long or live, and at least 200x110 points large; and a call's
  picture (a media stream) while the tab plays sound or uses the microphone or
  camera. One's own camera alone, muted, short and paused videos stay.
- Showing the tab again puts it back. A window opened by hand stays, and an
  automatic one never replaces it. Leaving another playing tab moves the window
  to that one.
- An automatic window the person closed does not come back for that page.
- The engine's Picture in Picture is started before the other tab is shown; it
  goes on in the hidden tab. Checked in Summit for Linux (22 December 2026) by
  starting it and opening a new tab at once.
- WebKit pauses silent video in a hidden page. A video in Summit's window counts as
  seen (`HTMLMediaElement::setShownInPictureInPictureSummit`), or a call whose
  picture is muted, with the voices in elements of their own, would stand still.
- Haiku's engine lists no audio or video tracks, so the page script takes a video
  for silent only where the engine lists its picture but no sound.

On air/OS and Haiku the switch is in Preferences › General › Tabs, and the site's
exception is View › Automatic Picture in Picture on This Site. A window that opens
by itself does not take the keyboard from the tab that was chosen.

On Windows the switch is in Preferences › Browsing and the site's exception is in
the Summit menu, Page › Automatic Picture in Picture on this site. The page itself
moves to the window (see [below](#on-windows-745)) and answers a moment later. So
the tab that was left stays on screen, behind the other one, until its video is
out, or for three seconds at most.
Looking at the tab again puts only an automatic window back; for one opened by
hand the tab shows a note, and a click on it brings the page back. A call whose
sound is muted goes on in the window: a hidden tab would stop its picture.

## How it works

**The button** is part of a script of `src/ui/PageScripts.cpp` that runs at
document start in every frame: on air/OS and Linux in Summit's own world
(`StandInsForPages`), on Windows still in the page's
(`kPictureInPictureScript`). A passive `mousemove` listener on the window notes the
pointer and, at most every 90 ms, looks for a video under it with
`document.elementsFromPoint` (which sees through the players' overlays), or,
for a video that takes no pointer events, by its box. The button lives in a
closed shadow root on an element of its own, appended to
the document element (or to the fullscreen element, when that holds the
video): the host has fixed position, zero size, the highest z-index and
`all: initial` set with `!important` in its style, and the styles are an
adopted style sheet (not blocked by a page's CSP; YouTube's Trusted Types
rule out `innerHTML`, so everything is made with `createElement`). Showing,
hiding and moving it change only the shadow tree, so the page's layout and
its mutation observers never see it. Its pointer and mouse events are stopped
by listeners on the window in the capture phase, which run before any of the
page's (the script is the first to register them): the page never sees a
click on the button, and focus does not move. A click calls the script's own
`requestPictureInPicture` for that video, the same path as the page's API.

**The controller** is `PictureView` in `src/ui/PictureInPictureWindow.cpp`.
Its layout and drawing are airTime's `ControlBar` in `hud` mode and the
`look::` functions it uses (`hud_panel`, `timeline_track`, `playhead`,
`slider_track`/`slider_knob`, the glyphs), scaled by
`min(width / 520, height / 292)` between 0.55 and 1; the glass is a little
see-through (alpha 224) because it lies over the picture. With the controls
showing, the picture and the controls are drawn into a bitmap of the window's
size in device pixels (with `SetScale` of the display scale), which is then
drawn in one step, so the video never shows through them and they reach a
200% screen one to one. Two app_server details matter there: a shape is drawn
offset by the pen position (which `StrokeLine` and `DrawString` move), and it
is scaled by the scale of the current state only, so the drawing code resets
the pen before each shape and never uses `PushState`. The icons are shapes on
whole points, which cover exactly their area at 100% and 200%.

What the user does goes to the browser window as `kPictureInPictureCommand`
and from there to the engine with `BWebKitView::PictureInPictureCommand`
(`BrowserWindow::PictureInPictureCommand` passes the media commands on). The
window shows the result at once (the button's state, the seek target, the
volume) and keeps it for a moment against frames that were already on their
way.

**The engine** (`WebProcess/WebPage/haiku/WebPageHaiku.cpp`) knows these
commands, all run as the user's own action:

| Command | Effect |
| --- | --- |
| `play`, `pause`, `toggle` | as before |
| `seek:<seconds>` | `currentTime` set to that time |
| `skip:<seconds>` | forward by that much, back when negative (at most a day) |
| `volume:<0-1>` | the volume |
| `mute`, `unmute` | `muted` |

Seeks are kept within the video's seekable range (else 0 to its duration).
Anything else, a number that does not parse or is not finite, or a volume
outside 0-1 is ignored; the browser only passes on commands of these forms
and under 40 characters. The frames (`B_WEBKIT_PICTURE_IN_PICTURE_FRAME`) now
carry `volume` and `muted` beside `paused`, `time` and `duration`, and are
sent when any of them changed, at most 30 a second. A seek also sends frames
for half a second (15 ticks) whatever changed, and one more when the video's
`seeking` ends, so that a paused video shows the picture at the new time,
not only the new time. The commands are documented in `WebKitView.h`. With an
older engine the new commands do nothing and the window shows volume 1.

### On Windows (#745)

`windows/PictureInPicture.cpp`. The ways in are the same: the button on a
video, the page API, Picture in Picture in the video's context menu, the
Summit menu's Page and Ctrl+Shift+P. The engine cannot hand a video's frames
to a Windows program yet, so the page itself moves: its document goes full
screen, the video fills it (in the top layer, so that no transformed or
clipped player holds it back) and the tab's WebKit window becomes a child of
a small window above all others. The tab shows a note instead, and a click on
it brings the page back. So the rest of that page cannot be used while its
video is out; other tabs can.

The page is not told of that full screen: `fullscreenElement` stays empty and
`fullscreenchange` does not reach it while its video is out. YouTube ends
Picture in Picture when it goes full screen, and so closed the window at once.
A page's script can still find this out, by the size of its window for one.

The window has back and forward 10 seconds, play, mute, back to tab and
close; Space, the arrow keys, M, Escape and Ctrl+W work in it, and Ctrl
shortcuts of the browser go to the tab's window. It keeps the video's shape
when it is resized and opens where the last one was. There is no volume
slider or timeline as on the other platforms: Up and Down set the volume.

## Checked

On the X399 (NVIDIA, 200%), with test engine `pipe1` (CI's tree with the two
staged files) and the test copy `bundle-pip5`, by real pointer input over VNC:

- The button appears over a plain `<video>` page and over a YouTube watch
  page (whose overlays cover the video) and in an embedded YouTube iframe; a
  click opens the window, and the page's own `mousedown`/`click` listeners
  saw nothing of it. Not shown over a `disablepictureinpicture` video, nor
  over the video while it is in the window.
- Each control, on the plain video and on YouTube (MSE): pause and play,
  fast forward and rewind (±10 s, also while paused, with the picture
  updated), held rewind (four skips in a second), a click on the timeline at
  three quarters (22.5 of 30 s) and, on YouTube, at its middle (316.6 of 634 s), dragging the
  timeline and the volume slider, the volume (0.50), mute and unmute, the
  time display toggle; the page's `seeked`/`volumechange` events and the
  engine's media report matched. The time and playhead move while playing
  (frames a second apart: 5:28, 5:29, 5:30).
- Back to the tab and close; dragging the picture moved the window without
  pausing; a click on it paused. The controller hides after 2.8 s.
- The frame buffer (fbcap) at 200%, and at 100% (`SUMMIT_DEVICE_SCALE_FACTOR=1`,
  shown enlarged): the icons and the controller are crisp; windows of 240x135
  and 160x90 points get the scaled-down controller.

Not tried: the keys (the X399's desktop is shared, so no keystrokes were
sent), the button in full screen.
