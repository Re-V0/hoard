[← HOARD](../README.md)

# The library and the sites

Where the pictures come from, and where they go.

**The library** (☰ → Library) is B.LAIR_QT's library
(`~/.local/share/blairqt/blairqt/library.sqlite3`), any folders, or both,
minus folders left out - one another program downloads into, say. A
picture left out is forgotten by HOARD; no file is ever deleted. Without
B.LAIR_QT, HOARD asks for a folder on its first start. The choice is kept in
`~/.config/hoard/hoard.conf`.

**The sites** (☰ → Sites) are B.LAIR_QT's: its built-in list (the same
`sources.json`), the sites added in B.LAIR_QT (its `custom_sources.json`,
only read) and HOARD's own (`~/.config/hoard/custom_sources.json`, same
format). Suggestions come from the ticked ones - Danbooru until chosen.
HOARD speaks every engine B.LAIR_QT does - danbooru, gelbooru, scraped
gelbooru (no API), moebooru, e621, philomena, shimmie, szurubooru - and
**B.LAIR_QT's Python plugins** (`build_search_request` / `parse_response`),
so a plugin written for one works in both. A site that wants an account
takes a login and an API key, kept like B.LAIR_QT keeps them. The sites are
asked side by side, each at most once a second; tag rarity comes from
Danbooru's counts, which stand in for every site and are kept for a month
(Danbooru takes up to half a minute for a hundred tags).

Boorus copy each other's posts. A post whose file HOARD already has - the
same MD5 or SHA-1 most boorus name files by (in the file's name, or a
folder of its address on yande.re and Konachan) - is not added, and
training marks the rest of the copies: by look with the CLIP add-on
(cosine ≥ 0.92), by that hash without it. What you keep or liked counts as
the original, then the oldest suggestion. Copies stay off every view; an
import or a search on the sites marks them too, without training.

While B.LAIR_QT's library is wanted but not there (moved, a drive not
mounted), what came from it stays in HOARD with your likes, and only the
folders are read.

The two programs stay in step both ways:

- **B.LAIR_QT → HOARD.** Every start, "Synchronise" and "Find new" import
  what B.LAIR_QT downloaded since and forget pictures whose files are gone.
  A suggestion B.LAIR_QT has downloaded in the meantime becomes part of the
  library.
- **HOARD → B.LAIR_QT.** "Save" downloads the original into B.LAIR_QT's
  download folder (from its settings) or a folder chosen under ☰, named as
  B.LAIR_QT names files (`Safebooru_123.jpg`), and adds the post and its
  tags to B.LAIR_QT's database exactly as B.LAIR_QT does, in one
  transaction. B.LAIR_QT shows it at its next library search. HOARD writes
  only into the schema version it knows (2), and a post B.LAIR_QT already
  has is not downloaded twice.

Without B.LAIR_QT, saved pictures go to the chosen folder, the first
library folder, or `~/Pictures/HOARD`.

Before CLIP's weights are downloaded (the add-on) the window says what they
are and whose, and asks; see [NOTICE.md](../NOTICE.md).
