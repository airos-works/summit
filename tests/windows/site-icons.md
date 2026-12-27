# Windows site icons (#929)

Use a disposable profile and a loopback fixture. To avoid signing in or
contacting Google, add `&& host != "docs.example"` to the host guard in
`FaviconKey` in the test build only. Serve docs.example from loopback.
Give the following three pages a single `<link rel="icon">` each, pointing
to a same-origin 64-by-64 solid square.

| Path | Colour | File in the profile's Icons directory |
| --- | --- | --- |
| /document/d/1 | red | document.docs.example.rgba |
| /spreadsheets/d/1 | green | spreadsheets.docs.example.rgba |
| /presentation/d/1 | blue | presentation.docs.example.rgba |

1. Visit all three and bookmark them. Check the tabs, bookmarks bar and
   history. Each square should have its own colour. Check the three files
   are 16,384 bytes each.
2. Restart with the server stopped. Check bookmarks and history again.
3. Serve a different colour for /document/d/2. Visit it in a private
   window and close that window. The ordinary icon and all three files
   must be unchanged. Visit a new host in private and check no file appears.
4. Clear history. No old icons should remain, even if a pending icon
   request finishes later.
5. With the browser closed, put 2,050 dated .rgba files in Icons, with a
   matching .png for the oldest one. Restart on a blank page. Expect
   2,048 .rgba files and no .png for the evicted entry.
