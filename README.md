<img src="data/icons/hicolor/scalable/apps/io.gitlab.re_v0.Hoard.svg" width="96" align="right" alt="">

# HOARD

*Heuristic Offline Affinity & Recommendation Deck* – a companion of
[B.LAIR_QT](https://gitlab.com/re-v0/blairqt). What B.LAIR_QT keeps is the
hoard; HOARD learns from it what you like and finds more.

A board of pictures in the Pinterest manner: "for you", built from what you
already keep, and "more like this" on every picture. Taste is learnt on your
computer, from your pictures' tags. What is sent, and where, is under
[What goes over the network](#what-goes-over-the-network).

Two halves that share one SQLite file:

- **ml/** (Python) – fetches candidates from the booru sites, learns which
  tags go together and trains the taste model on the pictures' tags: a
  logistic regression and k-means, written out in numpy. With the **CLIP
  add-on** it also looks at the pictures (below).
- **app/** (C++20, Qt 6) – the board itself: masonry columns, ranking,
  "more like this", likes and "not for me". It does no ML of its own, only
  dot products over the vectors the Python half stored.

`schema.sql` is the contract between them.

## Using it

Point at a picture and its buttons show: **♥** like (again: unlike),
**✕** hide (with **Undo** in the status bar for a few seconds), **⤓** save
to the library, **⧉** copy in full size - a suggestion's original is
fetched first. The keys do the same for the picture under the mouse: `L`,
`X`, `S`, `Ctrl+C`; `Ctrl+Z` undoes. A click anywhere else on the picture
shows similar ones. The right-click menu also copies the post's link or the
file's path, opens either, and can leave a picture's folder out of the
library.

The board shows 50 pictures a page, moved through as in B.LAIR_QT: under it
**◀ Previous**, the page box, **Next ▶** (also `Ctrl+PgUp` / `Ctrl+PgDn`),
and **Load more**, which puts the next page under the ones on the board.
**Endless scrolling**, next to them, makes it one long board that loads the
next 50 as you near its end, the cards already there staying where they
are. **Autoscroll** moves the board by itself at the speed chosen beside
it, loads the next page at the end and stops at the last. While either of
the two is on, the page buttons are off. At the end of the suggestions
**Find more** looks for new ones. Saving or copying
leaves the board as it is - a saved picture stays in its place, marked
"yours" - until **Refresh** (`F5`) or another view works it out again.

**The CLIP add-on** (☰ → CLIP add-on) is optional: HOARD learns taste from
tags alone - on pictures that have tags, as well as CLIP does (held-out AUC
0.85 against 0.84). The add-on adds what tags cannot: "more like this" by
how pictures look rather than by their tags, search by description, tags
for pictures from folders (which have none), and the same picture found on
two sites. It needs PyTorch (`python-pytorch`, optional in the package) and
downloads CLIP's weights (338 MB) after saying what they are and whose.

**Describe a picture** (`Ctrl+F`, with the add-on) finds the pictures that fit a description
among the library and the suggestions: CLIP's text half turns the words
into the same kind of vector as the pictures. It understands English best
("a girl reading in the rain"). At the end of the results **Look on the
sites** goes further: the tags HOARD knows that are closest to the
description (by the same text half: "a knight in armour" gives knight,
armor) are searched on the chosen sites, and what comes back is ranked by
the description too. The first search asks to download CLIP's
tokenizer vocabulary (1.3 MB, MIT, checked against git's checksum of it
at a fixed commit); the text half's weights are in the model file already.

**Tags** (right-click → Tags) are the picture's own - or, for a picture from
a folder, tags guessed from its closest tagged pictures - and the tags
related to them. A click shows every picture with that tag, and **Look on
the sites** searches for it.

**The blacklist** (☰ → Blacklist) is B.LAIR_QT's - every site's tags and
each site's own, shown as they are and changed in B.LAIR_QT - plus HOARD's
own tags. Both keep pictures out when HOARD looks for them and off the
board, on every site.

Under ☰: the library and the sites (below), the theme - the system's,
B.LAIR_QT's own, or one of B.LAIR_QT's twenty - and the language: English,
Polish, German, Danish or Russian, as the system, as B.LAIR_QT, or chosen -
it changes at once, in a new window where the old one was.

The status bar says how good the taste model is: how often it tells a kept
picture from one not kept among pictures it did not learn from (5-fold
cross-validation, the area under the ROC curve) - not on the ones it was
trained on, where every model looks better than it is.

## Where the pictures come from, where they go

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
same MD5 or SHA-1 most boorus name files by - is not added, and training
marks the rest of the copies: by look with the CLIP add-on (cosine ≥ 0.95),
by that hash without it. What you keep or liked counts as the original,
then the oldest suggestion. Copies stay off every view.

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
are and whose, and asks; see [Models and licences](#models-and-licences).

## Quickstart

Needs Qt 6 (Widgets, Sql, Concurrent, LinguistTools), CMake 3.21+, Python 3
with numpy and Pillow. The CLIP add-on also wants PyTorch (CPU is enough)
and, for descriptions, regex.

```bash
cmake -S . -B build -G Ninja && cmake --build build
./build/hoard
```

Python runs in two lanes: the long jobs (import, fetch, embed, train) one
after another, and beside them the quick ones (saving, fetching an original
to copy), so that a save does not wait for a fetch of minutes.

The first start imports the library and trains. After that **Find new**
runs import, learn-tags, fetch (embed, with the add-on) and train in a row;
**Learn again** only trains. The same by hand, from `ml/`:

```bash
python3 -m hoard_ml import-library     # B.LAIR_QT's library, read only
python3 -m hoard_ml fetch --source Danbooru --source Safebooru
python3 -m hoard_ml train              # tag network, tag space, taste
python3 -m hoard_ml capabilities       # can the CLIP add-on run here?
python3 -m hoard_ml fetch-model        # the add-on: CLIP ViT-B/32, 338 MB, once
python3 -m hoard_ml sources            # the sites it knows
python3 -m hoard_ml describe "a cat" --top 5   # search by words
python3 -m hoard_ml fetch-described "a cat on a sofa" --source Safebooru
python3 -m hoard_ml learn-tags         # which tags go with yours (Danbooru)
python3 -m hoard_ml fetch --tag tricorne
python3 -m hoard_ml embed
python3 -m hoard_ml train
python3 -m hoard_ml save ID --folder DIR   # an original into the library
```

`import-library` takes `--blairqt DB` or `--no-blairqt`, any number of
`--folder DIR` and `--exclude DIR`; without a library it exits with code 2.
`original ID` fetches a suggestion's full-size file into the cache, where
`save` later finds it.

`packaging/flatpak/io.gitlab.re_v0.Hoard.yml` builds a Flatpak on the KDE
runtime, with PyTorch's CPU build and the other Python packages as pinned
wheels (not built here yet: it needs `flatpak-builder` and `org.kde.Sdk//6.10`).
Inside it, HOARD finds B.LAIR_QT's files on the host, and those of
B.LAIR_QT's own Flatpak.

`cmake --install build` puts HOARD where a desktop finds it, under the app
ID `io.gitlab.re_v0.Hoard`: the binary, the `.desktop` file, the AppStream
metainfo, the icons (full colour and symbolic) and the Python half in
`share/hoard`. On Arch, `makepkg -si` next to the PKGBUILD builds the released
tag and installs it.

Translations: English is in the code; `app/translations/hoard_{pl,de,da,ru}.ts`
hold the others and `hoard_en.ts` only the English plurals. The files are
formatted by hand: add entries by hand too, as `update_translations` (lupdate)
would rewrite every line.

`embed --again` makes every CLIP vector anew, not only the missing ones.
`HOARD_DEBUG=1` shows the whole traceback of a command that failed.

## How it ranks

1. **Candidates.** The tags most typical of what you keep – frequent in
   your library, rare on the site – are searched on the chosen sites, one
   API call a second, and a third of the searches go to related tags not
   searched yet (the tag network, below). Only ratings g and s by default
   (`--ratings`), and the blacklists apply.
2. **Tag space.** Every picture becomes the set of its tags, a rare tag
   weighing more than a common one (idf), as a unit vector. Pictures with
   the same kind of tags point the same way. (Squeezed into the tag
   network's few dimensions, tags predicted taste worse: AUC 0.75-0.83.)
3. **Taste.** A logistic regression learns from those vectors what you
   keep: the library and your likes are positive, "not for me" negative,
   and the candidates nobody judged weakly negative. Its score on pictures
   it did not learn from is in the status bar.
4. **Interests.** k-means splits what you keep into a few groups, so that a
   big interest does not drown a small one: the feed takes turns between
   them.
5. **The feed** orders candidates by taste score and closeness to an
   interest, gives every fifth place to something less certain, drawn
   from the lower half - a new draw at every Refresh, the same one in
   between - so that it does not close in on itself, and leaves out
   copies of what you keep and of other suggestions (above).
6. **More like this** gives the nearest pictures (by look with the add-on,
   by tags without), pictures exactly as near in a drawn order. Every fifth
   place goes to a picture further away that shares at least a quarter of
   the clicked one's generic tags (those on 5 % of all pictures, like 1girl
   or hat): the same kind of picture, not something unrelated, and not more
   of the very same either. The more of them it shares, the likelier. (Half
   left about 40 pictures of 760 to draw from; one shared tag, nearly all.)

**With the add-on**, CLIP's vision transformer
(`ml/hoard_ml/clip_vision.py`, OpenAI's weights) also turns each picture
into a vector of what it looks like. It sees every picture at the size of a
Danbooru preview: candidates are previews already, and a picture of the
library is scaled to one first - otherwise it would partly learn that kept
pictures are sharper. Those vectors serve "more like this", descriptions,
duplicates and the tags of pictures without any; taste stays on tags.

## The tag network

`ml/hoard_ml/tagnet.py` learns which tags go together: how often two tags
are on the same picture, as positive pointwise mutual information (with
pairs seen only once or twice weighed down), factored into a vector per
tag - GloVe's idea, for tags. Danbooru's related tags for the user's most
typical ones (asked once per tag, a few each "Find new", kept) are added
in, so that what one picture here says is weighed against the whole site.

It is used where it adds something, measured on held-out pictures:

- **Finding new tags.** A third of the searches of "Find new" go to tags
  close to the user's most typical ones that HOARD has not searched yet,
  and that are specific enough on the site (from bloodborne and hat:
  tricorne, lady_maria). The rest repeat the usual tags less.
- **Related tags** for a picture, under the right click.
- **Tags for pictures without any** (from folders; with the CLIP add-on):
  the tags of the closest tagged pictures in CLIP's space, kept when
  enough of them agree and when they fit the others. Tried on pictures that
  have tags: about 57 % of the guessed tags are right and a third of the
  real ones are found. Those pictures then take part in taste like any.

Its vectors are not what taste is learnt on: they lose too much (above);
the pictures' full tag sets are.

## Data

- Database: `~/.local/share/hoard/hoard.sqlite3` (`HOARD_DB` overrides)
- Model, previews and fetched originals: `~/.cache/hoard/` (`HOARD_CACHE` overrides)
- Settings and HOARD's own sites: `~/.config/hoard/`
- B.LAIR_QT's settings are only read; its library database is written only
  by "Save to the library".

## What goes over the network

Nothing at all until you search: the start only reads the library.

- **Find new** and **Look on the sites** search the ticked sites for tags - your
  most typical ones, tags near them, or the tag or description's tags you
  asked about - and download previews. With no site ticked nothing is asked.
- **Danbooru** is also asked how common those tags are and which tags go with
  them, whichever sites are ticked (but at least one); it stands in for all.
- **Save** and **Copy** download the original from the site.
- **The CLIP add-on** downloads its model and vocabulary once, after asking.

Requests say `hoard/<version>` and nothing about you, unless you gave a site
an account, a cookie or a user agent of its own. A cookie goes to that site's
own servers alone, and neither it nor a key sent as a header follows a
redirect to another server. Only http(s) addresses are read. An account's key
is kept as text in `~/.config/hoard/custom_sources.json`, readable by you alone.

A Python plugin is a program you chose to run, with your rights.

## Tests

```bash
ctest --test-dir build --output-on-failure
```

Both halves, no model and no network but the machine's own: the vision
transformer runs on random weights, the Danbooru client on canned answers,
the window offscreen. Without PyTorch and regex the add-on's tests are skipped.

## Models and licences

HOARD is Copyright (c) 2026 re-v0, Mozilla Public License 2.0 — see
[LICENSE](LICENSE). [NOTICE.md](NOTICE.md) has everything else; in short:

- `clip_vision.py` ports the vision half of OpenAI's CLIP, MIT licence
  ([LICENSES/MIT-OpenAI-CLIP.txt](LICENSES/MIT-OpenAI-CLIP.txt)).
- CLIP's weights are OpenAI's, under the same MIT licence. They are
  downloaded after asking, not shipped, and checked against their SHA-256.
  They come as a TorchScript archive, which is read without `torch.jit`:
  only the numbers are taken out, by a pickle reader that refuses anything
  else, so the file runs no code and loads on any Python.
- OpenAI's [model card](https://github.com/openai/CLIP/blob/main/model-card.md)
  calls CLIP a research model: deployed use is out of its intended scope,
  surveillance and facial recognition always. Those are recommendations,
  not licence terms. HOARD uses it locally, on the user's own pictures.
- The pictures from the sites belong to their artists; HOARD only keeps
  previews for the user's own board.
