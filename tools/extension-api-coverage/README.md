# Extension API coverage (#400)

Two halves, so gaps like the missing `tabGroups.Color` (7a03f13) do not come back:

- `coverage.py check IDL_DIR CHROME_TYPES BCD` compares the members Summit's
  engine builds (its extension IDL) with Chrome's (`chrome-types`) and Firefox's
  (MDN `browser-compat-data`) and fails on any gap not listed with a reason in
  `expected-missing.txt`, or on a listed gap that has been closed. CI runs it
  (`.github/workflows/extension-api.yml`) when the engine patch or these files
  change; `coverage.py table` (same arguments) prints the namespace table of
  `docs/extensions.md`; `fetch-interfaces.sh` and `fetch-references.sh` get its inputs, at the
  versions in `versions.json`. Bumping those versions shows what new Chrome and
  Firefox releases added. `coverage.py surface IDL_DIR` prints Summit's members.
- `probe.py` runs `tests/fixtures/extensions/api-surface` in a running Summit
  through its MCP server (the `install_extension` tool installs it) and reports
  which members each context (service worker, extension page, offscreen
  document, content script) really sees, and the fields of the objects getters
  return (Tab, Window, Cookie, ...). Run it on each port; the app's answers
  differ per port.

After an engine change that adds or removes members:

    tools/extension-api-coverage/fetch-interfaces.sh /tmp/wk    # or use your engine tree
    tools/extension-api-coverage/fetch-references.sh /tmp/ref
    python3 tools/extension-api-coverage/coverage.py check \
        /tmp/wk/Source/WebKit/WebProcess/Extensions/Interfaces /tmp/ref/chrome-types-*.tgz \
        /tmp/ref/mdn-browser-compat-data-*.tgz [--write-expected]

`--write-expected` rewrites the list, keeping the reasons of lines that stay;
give every new line a reason.
