"""Lists reviewed for redistribution. All others get a signed hash only."""

# Name the individual subscriptions. A new list needs a review even if
# another feed in the same repository has already been reviewed.
HOSTED = frozenset("""
easylist easyprivacy easylist-cookies easylist-social easylist-newsletters
easylist-notifications easylist-chat easylist-annoyances easylist-germany
easylist-hebrew easylist-italy easylist-spanish indianlist
ublock-filters ublock-privacy ublock-badware ublock-quick-fixes
ublock-unbreak ublock-cookies ublock-annoyances
brave-firstparty-cname icelandic query-filter.json clean-urls.json debounce.json
adguard-ads adguard-tracking adguard-app-banners adguard-chinese adguard-french
adguard-japanese adguard-dutch adguard-spanish-portuguese adguard-turkish adguard-ukrainian
liste-ar easylist-czech-slovak estonian finnish greek hufilter abpindo persian
korean easylist-lithuania latvian romanian ru-adlist slovenian swedish easylist-thailand abpvn
extensions crlset
""".split())

# Include the verbatim GPL, AGPL, Unlicense, Apache, MPL and Romanian MIT
# notices with the source files. Pin the original texts and check their bytes.
TEXTS = (
    ('https://raw.githubusercontent.com/uBlockOrigin/uAssets/66e9fe8719939f0ccca76b12a8ee8c49adb56896/LICENSE',
     '589ed823e9a84c56feb95ac58e7cf384626b9cbf4fda2a907bc36e103de1bad2'),
    ('https://raw.githubusercontent.com/PersianBlocker/PersianBlocker/d8e98bdda0e6d9fcc3af482cf28c8b9880506316/LICENSE',
     '8486a10c4393cee1c25392769ddd3b2d6c242d6ec7928e1414efff7dfb2f07ef'),
    ('https://raw.githubusercontent.com/betterwebleon/slovenian-list/7485222b6730f2a37732771719cd25ea446bd622/LICENSE.txt',
     '5601b71b5b4f9905331942ffb2b05020b17b4d20531d266896463c8df52c3c09'),
    ('https://raw.githubusercontent.com/easylist-thailand/easylist-thailand/2e4cd4a1bc8112937229b154b7fc79ab68053f7e/LICENSE',
     '5981185e2fa4f1f8103533356dfd32ca2c668f300e223e72dc808278b5deb41d'),
    ('https://raw.githubusercontent.com/brave/adblock-lists/530759c785a5ded4efa0ccce694c9dbd5db05366/LICENSE',
     '1f256ecad192880510e84ad60474eab7589218784b9a50bc7ceee34c2b91f1d5'),
    ('https://raw.githubusercontent.com/tcptomato/ROad-Block/29ee53aad721e9f7baa62239c8d06e74dc497887/LICENSE',
     '695291536491e3707fe2c08cc5d1c61c07bb563e837d27ab3f21ccb2d0ccedbd'),
)

INTRO = """Summit verifies `lists.json` with `lists.json.minisig` using its dedicated list key.
Each entry expires seven days after the last successful fetch. See [the update guide](https://github.com/airos-works/summit/blob/main/docs/updates.md).

### Mirrored sources

Unmodified rule files, including their original notices. See also the attached **LIST-LICENCES.txt**.
Credit goes to each project's authors and contributors, including
[the EasyList authors](https://easylist.to/pages/licence.html), the ABPindo authors,
the Hufilter contributors, the RU AdList contributors and ROad Block.
Extension IOC data sourced from [chrome-mal-ids by The Privacy Commons Institute](https://github.com/The-Privacy-Commons-Institute/chrome-mal-ids),
© 2021–2026 Mallory Bowes Brown and contributors, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
The unmodified [CRLSet](https://www.chromium.org/Home/chromium-security/crlsets/) component
includes the Chromium Authors' copyright, licence and disclaimer in its LICENSE file.

Creative Commons terms apply where indicated below.
[CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/),
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/),
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/),
[CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/) and
[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).
"""

DIRECT = """### Signed hashes only

Summit downloads these files from their publishers. No copies are hosted here.
See the publishers' terms for the underlying feeds.
"""


def notes(catalogue):
    def items(hosted):
        return '\n'.join(f"- [{s['name']}]({s['homepage']}) — {s['licence']}"
                         for s in catalogue if (s['name'] in HOSTED) == hosted)

    return f"{INTRO}\n{items(True)}\n\n{DIRECT}\n{items(False)}\n"
