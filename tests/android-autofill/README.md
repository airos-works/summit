# Android autofill tests (#487)

`service/` is a test autofill service (no Gradle: `service/build.sh OUT_DIR`). It logs every node of the
structures it gets (`adb logcat -s SummitAutofillTest`) and offers one dataset, "Test login for DOMAIN", that fills
`user@DOMAIN` / `S3cret-DOMAIN`, so a test sees which web domain the structure had, and asks to save passwords.

`server.py PORT` serves `pages/` and prints the `/log` requests the pages make (the values the page sees).

    service/build.sh /tmp/aftest && adb install -r /tmp/aftest/autofilltest.apk
    adb shell settings put secure autofill_service works.airos.summit.autofilltest/.TestAutofillService
    ./server.py 18487 &  adb reverse tcp:18487 tcp:18487
    adb shell am start -a android.intent.action.VIEW -d http://10.0.2.2:18487/login.html works.airos.summit

- `login.html`: a login form in the top frame (10.0.2.2), a login form in a frame of another origin (localhost,
  through `adb reverse`) and a frame without a form. Focusing the top user name gives a structure with web domain
  `http://10.0.2.2`; the frame's email, `http://localhost`; the search field of the form-less frame, no request. A
  pick fills only the fields of the frame described; the page logs `handler=hidden helper=hidden` (its scripts
  cannot reach the helper's world). Sign in with typed values: the save dialog; in a private tab: none.
- `opener.html`: the login page in a window a page opens (served by the opener's helper).
- `spa.html`: a sign-in by script (no form submission, no navigation): the save dialog after the click.

The pages serve the Linux test too (`linux/common/Passwords.cpp`): with the server on the machine, open
`http://127.0.0.1:18487/login.html?other=localhost` (the frames then come from `localhost`). In a test container,
start a session bus and an unlocked keyring first (`dbus-launch`, `echo -n PW | gnome-keyring-daemon --unlock
--components=secrets`) and check what was saved with `secret-tool search --all origin http://127.0.0.1:18487`.
