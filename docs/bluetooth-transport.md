# Web Bluetooth implementation and verification

Issue #31 is implemented. The engine patch connects `navigator.bluetooth`,
GATT objects, origin-scoped grants, the native chooser, and the air/OS transport.
The complete native engine and Summit app build successfully. The full-app
picker/GATT suite passes 34 checks and the broader browser API suite passes 213
on X399 with `bundle-icx644ud` (engine patch `090d328b517f`). Successful physical
GATT reads remain deferred at the user's request; the active mouse's busy-link
test passes without disturbing its connection.

The engine patch contains portable Bluetooth UUID/advertisement parsing,
an ATT client, and a GATT capability boundary in
`Source/WebCore/platform/bluetooth/haiku`. The native transport lives in
`Source/WebKit/UIProcess/haiku/bluetooth/BluetoothSessionHaiku.*`.

The ATT client preserves 16-, 32-, and 128-bit UUIDs. It supports service,
included-service, characteristic and descriptor discovery; reads and reliable
long writes up to 512 bytes; write commands; and notifications/indications.
It uses the air/OS stack's 23-byte MTU. Native indications are confirmed by
the kernel. Protocol errors and transaction timeouts invalidate cached
capabilities and require the broker to close the connection.

The GATT layer exposes only granted services and checks discovered handle
ownership before every read, write or subscription. It applies the Web
Bluetooth GATT blocklist, reserves CCCD writes for notification control,
filters unsolicited notifications, and invalidates cached handles when a
Service Changed indication arrives. UUID aliases and blocklist data are
derived from the [Web Bluetooth registries](https://github.com/WebBluetoothCG/registries/tree/228b62c31c177c9b770b79896aec9ef660f62216),
with the Apache-2.0 license included beside the generated aliases.

The native layer discovers adapters through `bluetooth_server`, receives
advertisements through a private listener, and opens an L2CAP ATT socket only
after acquiring its own LE link. Scan stop, connection cancellation, and
disconnect always identify that listener. Other clients can keep their own
links on the same adapter. Summit never forces an existing link closed.

## Protected characteristics

The air/OS server advertises `can_pair` starting with
[haiku e487d2b3ff](https://github.com/airos-works/haiku/commit/e487d2b3ff2c9c792f981bb74909559f4011cd68).
On these servers an ATT Insufficient Authentication
(0x05) or Insufficient Encryption (0x0f) response to a read, write request,
or prepare write can trigger one `BT_MSG_LE_PAIR` request per connection.
This includes enabling notifications on a protected CCCD. The device address,
adapter and listener identify the link. The server reuses a stored bond or
prompts the user for pairing, including entering a six-digit peripheral PIN.
Only the OS handles the PIN and bond keys.

After the server confirms encryption, Summit retries just the rejected
request once. Cancellation, an older server, or continued refusal leaves
the operation denied. Reconnect to try pairing again. Access denied by
the website grant or the device's authorization policy (0x08) never triggers
pairing. Write commands without a response cannot signal that pairing is
needed and are never replayed. Closing the page aborts the wait and releases
the link.

To check with a MeshCore Companion Bluetooth tag, choose it in the Summit
chooser on `https://app.meshcore.nz`, enter the tag's PIN in the system
window when prompted and check for device information. Disconnect and
reconnect to check bond reuse. To check refusal, use an unbonded test
peripheral and cancel the system prompt. A queued write should leave
the prompt closed.

## Current evidence

`tests/EngineBluetoothTests.cpp` passes on the host under ASan/UBSan.
The original suite also ran natively on X399. The current suite exercises 268 assigned aliases, full UUID discovery,
512-byte reads/writes, prepare-write cancellation, notifications interleaved
with transactions, 5,000 malformed inputs, service grants, forged handles,
blocked attributes, internal CCCD access, Service Changed invalidation,
protected reads and writes, refusal, and the one-retry limit.

In x86_64 QEMU the native system prompt passed input, cancellation,
disconnect and timeout checks. A simulated Bluetooth server and ATT peer
exercised Summit's pairing messages, including stored bond reuse. A
physical tag and encrypted radio link remain unverified.

Build it with C++20 and the `BluetoothTypesHaiku.cpp`,
`BluetoothATTClientHaiku.cpp`, and `BluetoothGATTHaiku.cpp` sources, using their
directory as an include path. No WebKit runtime or Bluetooth device is needed
for these scripted protocol checks.

`tests/NativeBluetoothTests.cpp` builds with the native session, ATT and UUID
sources plus `-lbe -lnetwork`. The X399 run found the adapter, cancelled an
active scan, and completed a fresh scan. It saw 18 advertisers in that run.
The selected ProtoArc EM11 NL is the workstation's active Bluetooth mouse.
At the user's request it remains connected to its mouse driver. The dedicated
`NativeBluetoothBusyTests.cpp --test-busy-input` check received `Busy` from the
native transport and verified that the input driver's connected status and
last-change timestamp stayed unchanged. It reads only the public live-status
archive, never stored bond keys. Successful physical GATT connection and
characteristic reads remain unverified.

The native test accepts an exact device name. It scans without connecting by
default. An additional `--connect` argument enables a connection to that
matching device and reads available battery/model/manufacturer values. It
does not read HID reports, standardized serial numbers, or unrelated devices.

## Browser boundary and test tools

The Window API includes availability, device selection, session grants,
connect/disconnect/forget, service and included-service discovery,
characteristic/descriptor reads and writes, and notification events. HTTPS
or trusted localhost, a nonopaque origin, and the Bluetooth permissions policy
are required. Device selection additionally requires user activation and a
native permission response. The broker independently validates filters, grants,
connection generations, handles, transfer sizes, and document lifetime.
Navigating or closing a view, removing a frame, or exiting its renderer cancels
pending selection and closes owned links. Cancellation identifies the exact
native prompt so a late response cannot answer its replacement.

Current scope is the top-level origin and same-origin children permitted by
policy. Cross-origin delegation, persistent grants, Web Bluetooth scanning /
advertisement observation APIs are not implemented. Pairing a device with
the OS does not grant a website access to it.

`tools/bench/bluetooth-fixture.py` serves the browser fixture on port 8775.
`tests/ModernBluetoothTests.cpp` runs it through native WebKit and Inspector,
with real pointer activation and the embedding permission messages. The
integration fixture uses an explicitly simulated ATT peripheral when both
`SUMMIT_BLUETOOTH_TEST_BACKEND=1` and `SUMMIT_ENABLE_INPUT_SYNTHESIS=1` are set
in the host process. This mode replaces native scan results, uses reserved
negative adapter identifiers, and never opens a hardware link. It retains the
ordinary chooser, origin checks, IPC, GATT capability checks and ATT parser.
Normal browser launches have neither test setting. Simulated-device results
must not be reported as successful physical-device reads.

`tests/NativeBluetoothPickerTests.cpp` exercises the actual Summit permission
service and native window without opening a hardware device. All 17 checks
pass on X399: visible device rows, Connect, cancellation by exact request ID,
duplicate-request isolation, stale-answer rejection, no generic saved decision,
and close/reopen. Visual inspection caught an initially collapsed list; the
picker now measures its minimum row height from the UI font before attachment.
The final screenshot (`.vm/issue31/picker.png`) shows both selectable devices
and the session-lifetime notice. No new crash reports or debugger events were
recorded. This native UI check uses an isolated embedding context; the complete
browser suites below separately validate JavaScript, IPC and simulated GATT.

`tests/ModernBrowserBluetoothTests.cpp` adds coverage through the complete
Summit app: a page click opens the native picker, Cancel rejects the JavaScript
request, Connect allows a simulated battery read, and navigation/quit dismiss
pending selection. All 34 checks pass on X399 with `bundle-icx644ud`; no new
crash reports, debugger events, or surviving owned processes were recorded.
The fixture also checks that UUID
names and device filters retain embedded NUL bytes rather than silently matching
a truncated value.

The 213-check API run passes exposure, filtering, grants, frame/response policy,
GATT discovery, 512-byte reads/writes, descriptors, notifications, immediate
reconnect, stale-handle rejection, Service Changed invalidation, simulated busy
handling, forget, origin isolation, HTTP denial and pending-chooser teardown.
Reconnect reserves the peer for the replacement connection and reuses its serial
work queue, so cleanup runs before the replacement opens a link. Active
connections still reject competing pages. No new crash reports, debugger events
or surviving owned helpers were recorded. The rendered fixture was inspected.

The same bundle also passes the Clear Key EME suite (207 checks) and DASH suite
(82 checks), with rendered video inspected and clean process teardown. Local
evidence is in `.vm/issue31/browser-reconnect.log`, `app-reconnect.log`,
`eme-regression.log`, and `dash-regression.log`; the result JSON files include
process ownership and crash-watch records.
