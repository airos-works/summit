# content-helpers

Firefox content-script helpers (`cloneInto`, `exportFunction`,
`createObjectIn`) and `declarativeNetRequest.onRuleMatchedDebug` (#106,
`docs/webextensions-content-script-helpers.md`).

- `ext/`: a Manifest V2 extension with DNR rules, a background script that
  records `onRuleMatchedDebug` events and a content script that exercises the
  helpers.
- `page.html` and the `ext106-*` files: the test page (frames, a blocked
  picture, an allowed fetch). Serve this directory as `/ext106/` from a web
  server; the content script's match pattern and `setup-profile.sh` name the
  lab's build host (`192.168.1.200:8851`), so edit them for another server.
  Match patterns must not contain a port.
- `setup-profile.sh PROFILE`: makes a profile with the extension installed
  (start Summit with `SUMMIT_EXTENSION_DEVELOPER_MODE=1`); its catalog entry
  lists `"origins": ["<all_urls>"]`, without which content scripts don't run.

## Release check

The air/OS workflow runs this fixture before each of its two releases, with
the x86_64 packages that are to be published. The package list contains one
path per line, including the browser and engine packages.

```sh
# air/OS: a VM of the newest published image, and the packages of the release before
tools/haiku-vm/airos-vm.sh /data1/airos/summit-vm-airos
python3 tools/haiku-vm/test-extension-handshake.py /data1/airos/summit-vm-airos packages.txt --before DIR
# Haiku R1/beta6: a VM made by make-stock-vm.sh with the Summit package dependencies installed
python3 tools/haiku-vm/test-extension-handshake.py /data1/airos/summit-pgo/vm packages-r1beta6.txt
```

`--before DIR` first installs the browser and engine of the release before
from DIR, makes a profile with them (this extension, and a site that stores a
value in a cookie, in localStorage and in IndexedDB), and then installs the
packages under test. The site must find its value and the extension must work
after the update, and again after quitting and starting. A Summit that has not
quit after 60 seconds fails the check.

`--haiku HAIKU.hpkg` runs all of it on another build of the Haiku system
package than the image's, put into a copy of the disk (`swap-haiku.sh`; `TOOLS`
names the tools of a Haiku host build). CI does that with the SDK's own when
the packages need a newer Haiku than any published image has.

QEMU uses disposable writes. The test serves the fixture on host loopback,
adjusts the extension's match pattern in a temporary copy and starts Summit
with a fresh profile. The page and script must see the same handshake data
in their respective worlds. Missing results, wrong prototypes, failed callbacks
and exposure of an unrelated proxy fail the build. No account is needed.
