# Extension workers and site workers

Use a disposable profile. The extension has permission to clear website data.
Serve this directory's site on loopback and load the unpacked `ext` directory.

```sh
python3 -m http.server 18762 --bind 127.0.0.1 --directory site
```

1. Open <http://127.0.0.1:18762/?action=set>. Wait for the extension reply
   `kept`. The requests on this first visit can race installation of the rules.
2. Open <http://127.0.0.1:18762/> in several new tabs. The page must report
   `loaded,loaded,blocked`. Both workers must report `loaded,blocked,loaded`.
   The first request is a control. The second matches only tab ID −1 and
   the third excludes that ID. Close the original tabs and repeat (#1229).
   Visit `/?action=allow` and repeat. The same results should now come from
   a higher-priority allow rule for requests without a tab to 127.0.0.1.
3. Visit `/?action=reset`, wait for the reply and check again. All requests
   should load. Set the rules again. Disabling the extension should also
   restore all loads, including in an already running worker.
4. With the extension enabled, set the rules and open the plain URL again.
   Store a value with `localStorage.test = 'page'`. Clear all cookies and
   site data. Reopen the plain URL. The page value should be gone and the
   extension should still reply `kept`. Open `clear.html` under the extension's
   base URL and click its button. It must show `kept` too (#1259).
5. To test Summit's own blocker (#1235), disable the extension and map
   `ad.doubleclick.net` to 127.0.0.1 **inside an isolated test environment**.
   Only after checking that mapping, open `/?tracker`. The fourth request
   should be blocked in all three rows. Turn the blocker off for this site,
   then check again. All three should load. Repeat with shields down, then
   restore the defaults and verify blocking resumes.
