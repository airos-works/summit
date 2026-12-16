# Extension update notice (#481)

Use a disposable profile with extension developer mode enabled. For a live
test, use a signed Firefox Add-ons release of a test extension you control.
Its version must be newer than 0.0.1 and it should request at least one
permission beyond storage.

1. Install the unmodified fixture as an observer. In a temporary copy,
   change the Gecko ID to the test add-on's ID. Zip the manifest and script
   together at the archive root and install that copy.
2. Watch the old background page's console for `[update-notice]`. The check
   should report `update_available` and the store version. Open Extensions.
   Leave the extra access unapproved for at least three seconds. There
   should be no event and the old version should still run.
3. Choose **Update**. Expect one event with `details.version` and a matching
   `saved.updateVersion`. The observer should see none. After three seconds
   the store version should run and still be installed after restart.
4. Repeat in a fresh profile, turning the extension off immediately after
   approval. It should stay off at 0.0.1. In another run give the fixture
   the same permissions as the new version. Expect the same event and
   replacement without a prompt.
