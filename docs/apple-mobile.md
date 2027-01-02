# Comparing Summit on iPhone and iPad with Android

Use [the Apple build instructions](apple.md#iphone-and-ipad) and
[Android's interface description](android.md#the-app). This checklist
describes the source branch. TestFlight builds contain only the changes
present when they were archived.

## Browser controls

| Area | What to try on Apple devices | Remaining differences or checks |
| --- | --- | --- |
| New tab | Compare the three shortcut icons and labels in portrait and landscape with several text sizes. | Check large accessibility sizes and VoiceOver reading order on hardware. |
| Phone toolbar | Open a page and use Back, Forward, Share, Bookmarks, Tabs and More. Hold Back or Forward to pick a history entry. | The More menu is a system menu. Compare Android's grouped actions, cancellation and link previews. |
| Tablet tabs | Choose vertical tabs in a wide window. Drag the sidebar divider. Collapse to icons, expand and return to a horizontal strip. Narrow the window with a draft open. | Compare pinned tabs, long presses, dragging near an edge and the collapsed state across launches. The Mac option to move the address field into the sidebar is separate. |
| [Spaces](apple.md#spaces-on-mac-iphone-and-ipad) | In Tabs, move a page with a draft to a new space. Check Back and the draft, switch spaces and try the theme editor in a wide iPad window. | Check touch targets, VoiceOver, large text, split view and returning from a sheet on a phone. |
| [Containers](apple.md#containers-on-apple) | In Tabs, reopen a page in a new temporary container. Try a link, close and reopen the tab, then restart with session restore enabled. | Check cookie isolation on hardware, the two-minute expiry and space overrides. Enable Separate History for a named container. Test the history picker, clearing one container and cancelling a merge. |
| Groups and panes | Name a tab and set an icon. Try Undo Tab Change and Redo Tab Change in the address field. Add the tab to a group, collapse the group and switch tabs. In a wide window split two pages and tile four. Where the strip or sidebar is visible, drag a header to reorder groups. Drop on the middle of another header to nest, then undo. | Compare the tab list with Android's grid, thumbnail previews, moving and reordering. Check keyboard and pointer input. |
| Bookmarks | Create a folder on the bookmarks bar. Open the folder in the sidebar, then long press an item to open it in a new tab. Hide sidebar bookmarks in Settings. | Verify tall lists, saved searches, large text and drag targets. |
| Forms and navigation | Submit a form, reload, cancel and confirm. Try pulling to reload with unsaved edits. Follow an external link with a draft open. | Test physical gestures and keyboard dismissal. |
| Find on Page | Use More or ⌘F. Check highlights, count, previous and next. Navigate or change tabs while searching, then open Find again. | iOS uses WebKit’s find navigator. Compare selection, keyboard shortcuts and focus with Android on hardware. |
| Printing | [Print or save a paginated PDF](apple.md#printing-on-iphone-and-ipad). Check the paper size, page breaks, text selection and the name of a private job. | Test a physical printer and the Files picker. Subframe and extension print requests remain open. |
| Live folders | Use **Tabs → New Live Folder**. Try assigned issues and a project. Open an item, then tap it again with tab reuse enabled. | On iPad compare the expanded sidebar with Tabs. On iPhone check the keyboard, long titles, sign-out and opening an item in a named container. |
| Feeds | Open **More → Show Feeds**. On a site with a feed, preview and follow it from the address bar. Select a post, star it and switch between Feeds, Posts and Reader. | Rotate with the post open, change iPad window width, import and export OPML in Files, and check notification permissions on a device. |
| Page Tweaks | Choose **More → Page Tweaks**. Apply a font, change text size, try Dark and switch to another site. Repeat in a private tab. | Check text adjustment on pages that specify their own scaling, and colours in photos, canvas, fullscreen video and Picture in Picture. Test the keyboard and large text in the CSS and script editors. |
| Site search | Add a keyword in **Settings → Search**. Type it, tap the Search suggestion, then search. Try More → Add Search Engine on a regular page. | Check the [editor and site label](apple.md#site-search) with large text, a narrow iPad window and a hardware keyboard. |
| Address commands | Type “history”, “capture”, “new private” and “42 * 3”. Check available actions on a blank tab and a loaded page, then repeat in a private tab. | Compare command selection with the software keyboard open, learned suggestions, custom searches and shortcuts to individual settings. |
| Capture page | [Capture the visible part or full page](apple.md#page-capture-on-iphone-and-ipad). Try cancelling, declining a partial image, switching tabs and copying a private capture. | Test Photos permission denial, Files, sharing and large images on physical devices. |
| Read Aloud | Select a sentence and check the selection menu. Also try **More → Read Aloud** and the address command. Choose **Stop Reading** or switch tabs. | Test VoiceOver, Bluetooth audio, the selection menu across OS versions and a missing language. Verify that private reading stops on leaving the app. |
| Page actions | Check Reader, the offline reading list, zoom, desktop requests and clean links. | Compare translation, source viewer, custom searches and per-site controls. |
| Private tabs | Open two private tabs and check a local cookie is shared only until both close. Confirm private history stays out of regular history and Sync. | Check app-switcher snapshots, backgrounding and private downloads on device. |

## Device and engine tests

The Apple app uses system WebKit. Repeat the relevant
[Android manual tests](android-manual-tests.md) on a small and a large
phone, an iPad mini and a full-size iPad. Record the app build, OS, device
and window size with each result.

- Test pinch zoom, rotation, a hardware keyboard, input types, focus
  after cold launch and VoiceOver navigation through a live page.
- Exercise a camera file input, camera and microphone grants and refusals,
  location, downloaded files and returning from another app.
- Try fullscreen playback, seeking, Bluetooth output and Picture in
  Picture. Verify protected playback on the device. A Mac playback result
  and a simulator's local encrypted HLS check do not cover that path.
- Compare a long session on battery and an hour in the background.
  Check memory pressure with an edited form and several idle tabs.
- Test extension permissions, popups, actions and restart on iOS 18.4
  or later. On earlier systems verify that unavailable actions stay hidden.
- Compare sign-in prompts and password-manager integration. Summit passkeys,
  Tor and VPN remain open work on Apple platforms.
