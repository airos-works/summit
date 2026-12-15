# Link preview checks

Run `python3 tests/fixtures/link-preview.py` on the host. Open
`http://10.0.2.2:18580/` from a QEMU guest or Android emulator with
user-mode networking. For Android, `adb reverse tcp:18580 tcp:18580`
also lets you use `http://127.0.0.1:18580/`.

1. On air/OS, tile the page with another tab. Scroll to Citation, fill in
   Notes and note the document number and scroll offset below Play tone.
   In the page inspector, `prepare()` fills the notes and scrolls for you.
2. Hover over Citation, open its menu and cancel. The server should see
   neither `/redirect` nor `/article`. Mail should offer no preview.
3. Choose **Preview Link** on Citation. Check that the address ends in
   `/article`. Play the tone. Use Close, Escape or Android Back. Listen
   for silence, check that the original notes, document number, scroll
   offset and page focus are intact, and verify both tiles on air/OS.
4. Dismiss **Slow page** while it is loading. After 12 seconds the original
   page should still be visible. Check that Reopen Closed Tab and session
   restore omit both dismissed previews. Also save a session during a
   preview. The source should stay selected.
5. Preview Citation again. Scroll down, note `state()` in the inspector,
   choose **Open as Tab** and compare `state()`. The document number and
   scroll offset must match. Expect one redirect and one article request
   for the whole preview and promotion, even with caching disabled.
6. Repeat in a private window and a container. Write a different test value
   to `localStorage.store` in each source. Only its own value should appear
   below Play tone in the preview and in the promoted page. Check the
   permission prompt and certificate warning as for an ordinary tab.
7. Repeat step 3 at least a dozen times. Compare process counts and settled
   memory before and after, including web processes and their spare pool.

The temporary view uses the source's browsing context. Website storage
and normal browsing history still follow that context's rules. A preview
cannot open a pop-up or another preview. Site-limited off-the-record visits
and extension pages do not offer previews.
