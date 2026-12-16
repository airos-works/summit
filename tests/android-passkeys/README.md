# Test Android passkeys with Credential Manager

Use a disposable Android 14 or newer **userdebug** emulator with a
Credential Manager picker. Build both debug apps on the same machine so
their signing certificates match. The fixture runs separately from Summit.
It has no network permission and keeps one test passkey in memory.
Restart registration if Android stops the provider.

Stage an x86_64 engine with WebAuthn enabled using
`tools/android/stage-engine.py`. Keep the injected bundle and WebKit
from the same build. Mixing a bundle built without WebAuthn with the
new engine can stop the web process at startup. From the repository
root, build and install both apps.

    (cd android && ./gradlew -Psummit.passkeyFixture=true :app:assembleDebug :passkeyFixture:assembleDebug)
    adb install -r android/app/build/outputs/apk/debug/app-x86_64-debug.apk
    adb install -r tests/android-passkeys/build/outputs/apk/debug/passkeyFixture-debug.apk
    adb reverse tcp:8809 tcp:8809
    python3 tests/sync/relying_party.py

In Android's password manager settings, enable **Summit test provider**
and set it as the preferred provider. Open `http://localhost:8809/` in
a regular Summit tab.

1. Tap **Register**. Check the origin and account in Summit. Choose
   **Android password manager**, then **Continue**. Confirm the same
   origin and account in the Android picker. Expect **Registered**.
2. Tap **Sign in**. Choose Android again and confirm the provider's
   `sync-fixture` account. Expect **Verified**. The test site checks the
   origin, challenge, site hash, credential ID and signature over the
   browser's client data. No Summit passkey should have been added.
3. Cancel in Summit and in the Android picker on separate attempts.
   Neither should sign in. Disable the provider and try again. No
   successful sign-in or silent fallback to a different store is allowed.
4. Register again and choose **Summit**. A subsequent sign-in with
   Summit should also reach **Verified**. Confirm that a private tab
   offers no passkey to this page.

The provider calls AndroidX's `getOrigin` with an allowlist for the
matching debug signer of `works.airos.summit`. It accepts only
`http://localhost:8809` and the test account. Its registration reports
user presence from the explicit picker choice and no biometric verification.
It cannot answer a request that requires user verification.

Restore the emulator's previous provider setting, then run
`adb uninstall works.airos.summit.passkeytest` and
`adb reverse --remove tcp:8809`. Stop the test server.
