# Live folders (#737)

A live folder is a folder in the vertical tabs that lists pull requests
(merge requests on GitLab) or issues that match a query, with their state.
There are none until you add one.

`src/core/LiveFolders.{h,cpp}` holds the folder, the request, the reading of
the answer and the schedule. The front end makes the request and draws the
rows. `tests/LiveFoldersTests.cpp` covers the core.

On air/OS the folders are below the vertical tabs (`src/ui/LiveFoldersView`):
**File › New Live Folder…** adds one and turns the vertical tabs on. A click
opens a row's page or goes to its tab; the right-click menu refreshes, edits
and removes a folder. The collapsed sidebar and private windows show none.

On Linux **New Live Folder…** is in the menu of the tab list
(`linux/common/LiveFolders.cpp`). A feed's folder there reads what the Feeds page
has, again whenever a feed changes; a post opened from it counts as read, and
Refresh refreshes the feed.

On Windows they are in the same place; see [windows.md](windows.md#live-folders).

On Mac and wide iPad windows, [GitHub and GitLab folders](apple.md#live-folders)
appear in the sidebar and the Tabs panel. On iPhone, open the Tabs panel.

## What a folder lists

- **GitHub**: yours, the ones you are asked to review, the ones assigned to
  you, or a search in GitHub's own search language
  (`repo:owner/name label:bug`). Open ones, unless the search says otherwise.
- **GitLab** (gitlab.com or your own server): yours, reviews, assigned, or the
  open ones of one project (`group/name`).

- **A feed** that Summit follows (#1368): its newest posts, from the feeds kept on
  this device. The folder asks nothing of the site; the feed is refreshed as
  before ([feeds.md](feeds.md)). If you stop following it, the folder says so.

Folders of pull requests have **Hide Drafts**. An older version of Summit shows
no feed folders and shows drafts; it keeps both for this one. The profile has
only the feed's id, not its address.

At most 20 folders, 50 rows each; "more" counts the rest where the site says
how many there are. Newest change first.

## Requests

- To the site itself, with the cookies the browser already has for it. Summit
  asks for no token and stores no answer: after a restart the folder is empty
  until the first refresh.
- GitHub's list is the data behind its own search page, which GitHub does not
  document. If it changes, the folder says that the list could not be read
  and shows the last good list until Summit is updated. GitLab's is its
  documented REST API.
- At most every five minutes, and only while a window that shows the folder is
  visible. After a failure the wait doubles, up to an hour. Refresh in the
  folder's menu asks at once, at most every ten seconds.
- On air/OS, a GitLab server with a certificate of its own works when you
  accepted that certificate on one of its pages: the folder accepts exactly
  that one, for the same week.
- Never in private or Tor windows. No redirects are followed; answers over
  2 MiB are refused.
- Listed as "Live folders" in Summit's own connections, where it can be
  switched off. Each folder then says so and keeps the rows it has; switched
  on again, one that is due asks at once. Windows has no such switches yet:
  remove the folder there.

A row's address is built from checked parts (GitHub) or must be on the server
that was asked (GitLab), so an answer cannot put another site's address in the
folder. When the site says you are signed out, the rows are removed and the
folder offers to open the sign-in page.

Live folders are not synced, because they depend on this device's sign-ins.
Forget This Site removes the folders that list from the site.
