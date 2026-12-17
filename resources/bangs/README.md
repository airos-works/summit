# !bangs (#624)

`bangs.tsv` is Kagi's community list of bangs, from
[kagisearch/bangs](https://github.com/kagisearch/bangs) (`data/bangs.json`,
commit df4ea34, 8 Dec 2026), under the MIT License (`LICENSE` here, Copyright
(c) 2024 Kagi Search). `tools/bangs.py` reduced it to what Summit uses: the
triggers, the site's name, the address template, the format flags and the snap
domain; categories, regular expressions (4 bangs) and Kagi's own relative
addresses other than its site searches are left out. 10,878 bangs with 13,612
triggers, 754 KB (278 KB compressed); Kagi's file is 2.2 MB.

Summit reads it on the device (`src/core/Bangs.h`): looking a bang up makes no
connection, and the list changes only with Summit's releases. To update it,
download `data/bangs.json` from the repository, run
`tools/bangs.py bangs.json > resources/bangs/bangs.tsv`, and record the commit
above. See `docs/bangs.md`.
