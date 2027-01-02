# Upstream WebKit merge, 2 January 2027

The candidate pin [`c226cd548e`](https://github.com/WebKit/WebKit/commit/c226cd548e325129644d89a699ec173b9da3a672)
was the head of upstream WebKit at the start of the merge. It adds 829
commits since [the December update](engine-upstream-2026-12-19.md).
The three-way merge used `0a0eae46` as its base and Summit's port at
`878bd26af` as the local side. There were 138 conflicting files.

## Port changes

- JavaScriptCore split generator resumption across the built-ins and C++.
  Summit's delegated yield path now handles `next`, `return` and `throw`.
- WebKit moved font measurement from layout to `rendering/text`. The
  repeated-character check now lives in `FontCascade`. Upstream supplies
  the glyph cache fix, grid item measurement cache, Adwaita switch control,
  worker WebSocket fix and paint timestamp rounding.
- TextureMapper still transfers ownership of worker frames. The other
  coordinated graphics backend now shares reference-counted buffers. The
  port keeps the two paths separate.
- Bluetooth service wrappers stay alive while the device is connected to
  the same GATT session. Events follow WebKit's event parent chain through
  the service, device and Bluetooth object.
- The extension bindings use WebKit's shared JavaScript string helpers.
  Storage checks account for the previous storage size. The compiled
  content rule list version is unchanged.
- The Haiku browser still receives the page background and sampled top
  colors after a rendering update. WebKit moved those notifications to
  Cocoa. Windows and Haiku audio providers now implement the reference
  counting interface required by Web Audio.
- The fingerprinting ledger handles a null script URL and still attributes
  inline code to the document.

## Validation

The port patch applied to the pin reproduces the merged source tree. The
ARM64 overlay applied on top. The port checksum and all 58 Windows
overlays passed `tools/check-engine-patches.py`. The host core suite passed
375 tests and the sanitizer build passed 374.

The Linux workflow only accepts a published SDK on a topic branch. Its
initial run stopped before compilation because no matching SDK existed.

All 39 standalone engine tests passed in [the sanitizer workflow](https://github.com/airos-works/summit/actions/runs/53238064598).
Two issues showed up there. The Yarr test helpers still expected the old
string types. Also, ASan can put a local variable on its fake stack, so
the stack check in WTF's `Borrow` now checks for a live ASan frame as well.

GCC crashed in `branch_prob` when compiling `ScalableImageDecoderFrame.cpp`
and `UnifiedSource-platform-10.cpp` with the air/OS x86_64 profile from
20 December. The decoder compiled successfully without its counter file.
The Haiku build skips profile use for each of these files only if its
counter matches the SHA-256 from that run. Checks with the original
profile, an empty profile and changed counters verified that selection.

For the upgrade check, the 1 January air/OS release ran on a clean x86_64
VM first. It compiled its built-in content filters, loaded webkit.org,
Wikipedia, GitHub and the single-page HTML standard, and played a local
MP4. This left a populated profile for the candidate to open.
