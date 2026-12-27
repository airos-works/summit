# Locked and damaged extension stores

Use a disposable profile and install this directory as an unpacked extension.
Open the popup, choose **Seed both stores**, and check for marker `kept` and
dynamic rule `2`. Quit Summit. From this extension's own storage directory,
run the following command and restart Summit during the wait.

```sh
python3 - <<'PY'
import sqlite3, time
stores = []
for name in ["LocalStorage.db", "DeclarativeNetRequestRules.db"]:
    db = sqlite3.connect("file:" + name + "?mode=rw", uri=True)
    db.execute("PRAGMA locking_mode=EXCLUSIVE")
    db.execute("BEGIN IMMEDIATE")
    stores.append(db)
time.sleep(30)
for db in stores:
    db.rollback()
    db.close()
PY
```

While the lock is held, open a page on a local HTTP server at 127.0.0.1
that includes scripts named `blocked-from-package.js`, `blocked-from-database.js`
and `control.js`. Check the server log. The package script must stay blocked
while the control loads. Open the popup again after the lock expires. Both
values must survive without seeding again. Reload the page and check that
both named scripts are blocked. Repeat after an ordinary restart.

In a separate disposable profile, repeat with a damaged dynamic database
after a clean shutdown. Expect a `.damaged` copy, a visible notice and
continued package blocking. The local marker must survive. A damaged
database cannot supply the old dynamic rule.
