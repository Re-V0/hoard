<img src="data/icons/hicolor/scalable/apps/io.gitlab.re_v0.Hoard.svg" width="96" align="right" alt="">

# HOARD

*Heuristic Offline Affinity & Recommendation Deck* – a companion of
[B.LAIR_QT](https://gitlab.com/re-v0/blairqt). What B.LAIR_QT keeps is the
hoard; HOARD learns from it what you like and finds more.

A board of pictures in the Pinterest manner: "for you", built from what you
already keep, and "more like this" on every picture. Prototype; private for
now.

Two halves that share one SQLite file:

- **ml/** (Python) – embeds every picture with CLIP into 512 numbers,
  fetches candidates from Danbooru, and trains the taste model:
  a logistic regression and k-means, written out in numpy.
- **app/** (C++20, Qt 6) – the board itself: masonry columns, ranking,
  "more like this", likes and "not for me". It does no ML of its own, only
  dot products over the vectors the Python half stored.

`schema.sql` is the contract between them.

## Using it

Point at a picture and its buttons show: **♥** like (again: take it back),
**✕** not for me (with **Undo** in the status bar for a few seconds),
**⤓** save to the library, **⧉** copy the picture. The keys do the same
for the picture under the mouse: `L`, `X`, `S`, `Ctrl+C`; `Ctrl+Z` undoes.
A click anywhere else on the picture shows more like it. The right-click
menu also copies the post's address or the file's path and opens either.

The interface is in English and Polish; it follows the system, or the
choice under ☰ → Language.

## Where the pictures come from, where they go

B.LAIR_QT's library (`~/.local/share/blairqt/blairqt/library.sqlite3`) is the
default. When there is none, HOARD asks for a folder of pictures on its
first start and remembers it in `~/.config/hoard/hoard.conf`; the menu (☰)
can point to another folder or go back to B.LAIR_QT.

The two stay in step both ways:

- **B.LAIR_QT → HOARD.** Every start, "Synchronise" and "Find new" import
  what B.LAIR_QT downloaded since, and forget pictures whose files are gone.
  A suggestion B.LAIR_QT has downloaded in the meantime becomes part of the
  library.
- **HOARD → B.LAIR_QT.** "Save to the library" downloads the original into
  B.LAIR_QT's download folder (from its settings) or a folder chosen under
  ☰, named as B.LAIR_QT names files (`Danbooru_123.jpg`), and adds the post
  and its tags to B.LAIR_QT's database exactly as B.LAIR_QT does, in one
  transaction. B.LAIR_QT shows it at its next library search. HOARD writes
  only into the schema version it knows (2), and a post B.LAIR_QT already
  has is not downloaded twice.

Without B.LAIR_QT, saved pictures go to the chosen folder, the library
folder, or `~/Pictures/HOARD`.

Before CLIP's weights are downloaded the window says what they are and
whose, and asks; see [Models and licences](#models-and-licences).

## Quickstart

Needs Qt 6 (Widgets, Sql, Concurrent), CMake 3.21+, Python 3 with PyTorch
(CPU is enough), numpy and Pillow.

```bash
cmake -S . -B build -G Ninja && cmake --build build
./build/hoard
```

The first start imports the library, offers the model and trains. After
that **Find new** runs import, fetch, embed and train in a row; **Learn
again** only trains. The same by hand, from `ml/`:

```bash
python3 -m hoard_ml import-library     # B.LAIR_QT's library, read only
python3 -m hoard_ml fetch-model        # CLIP ViT-B/32, 338 MB, once
python3 -m hoard_ml fetch              # candidates from Danbooru
python3 -m hoard_ml embed
python3 -m hoard_ml train
python3 -m hoard_ml save ID --folder DIR   # an original into the library
```

`import-library --folder DIR` takes any folder of pictures instead, and
`--blairqt DB` a B.LAIR_QT library somewhere else; without either and with
no B.LAIR_QT it exits with code 2.

`cmake --install build` puts HOARD where a desktop finds it, under the app
ID `io.gitlab.re_v0.Hoard`: the binary, the `.desktop` file, the AppStream
metainfo, the icons (full colour and symbolic) and the Python half in
`share/hoard`. On Arch, `makepkg -si` next to the PKGBUILD packages the
working tree and installs it.

Translations: English is in the code; `app/translations/hoard_pl.ts` holds
Polish and `hoard_en.ts` only the English plurals.
`cmake --build build -t update_translations` refreshes them from the code.

`embed --again` makes every vector anew, not only the missing ones: needed
once for a database embedded before library pictures were seen as
previews (anything from before this was noted here).

## How it ranks

1. **Embeddings.** CLIP's vision transformer (`ml/hoard_ml/clip_vision.py`,
   OpenAI's weights) turns each picture into a unit vector; pictures that
   look alike point the same way. CLIP sees every picture at the size of a
   Danbooru preview: candidates are 360-pixel previews already, and a
   picture of the library is scaled to one and saved as a JPEG first.
   Otherwise the taste model would partly learn that kept pictures are
   sharper. The board itself draws library pictures from their files.
2. **Candidates.** The tags most typical of what you keep – frequent in
   your library, rare on the site – are searched on Danbooru, one API call a
   second. Only ratings g and s by default (`--ratings`), and B.LAIR_QT's
   blacklist applies.
3. **Taste.** A logistic regression learns from the vectors what you keep:
   the library and your likes are positive, "not for me" negative, and the
   candidates nobody judged weakly negative.
4. **Interests.** k-means splits what you keep into a few groups, so that a
   big interest does not drown a small one: the feed takes turns between
   them.
5. **The feed** orders candidates by taste score and closeness to an
   interest, leaves out copies of what you keep (cosine ≥ 0.95) and gives
   every fifth place to something less certain, so that it does not close
   in on itself.

## Data

- Database: `~/.local/share/hoard/hoard.sqlite3` (`HOARD_DB` overrides)
- Model and previews: `~/.cache/hoard/` (`HOARD_CACHE` overrides)
- Settings: `~/.config/hoard/hoard.conf`
- B.LAIR_QT's settings are only read; its library database is written only
  by "Save to the library".

## Tests

```bash
ctest --test-dir build --output-on-failure
```

Both halves, no network, no model: the vision transformer runs on random
weights, the Danbooru client on canned answers, the window offscreen.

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
- The pictures from Danbooru belong to their artists; HOARD only keeps
  previews for the user's own board.
