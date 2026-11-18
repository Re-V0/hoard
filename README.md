# pinfeed

A board of pictures in the Pinterest manner that learns what you like:
"for you", built from what you already keep, and "more like this" on every
picture. Prototype; private for now.

Two halves that share one SQLite file:

- **ml/** (Python) – embeds every picture with CLIP into 512 numbers,
  fetches candidates from Danbooru, and trains the taste model:
  a logistic regression and k-means, written out in numpy.
- **app/** (C++20, Qt 6) – the board itself: masonry columns, ranking,
  "more like this", likes and "not for me". It does no ML of its own, only
  dot products over the vectors the Python half stored.

`schema.sql` is the contract between them.

## Quickstart

Needs Qt 6 (Widgets, Sql, Concurrent), CMake 3.21+, Python 3 with PyTorch
(CPU is enough), numpy and Pillow.

```bash
cmake -S . -B build -G Ninja && cmake --build build
cd ml
python3 -m pinfeed_ml import-library     # B.LAIR_QT's library, read only
python3 -m pinfeed_ml fetch-model        # CLIP ViT-B/32, ~340 MB, once
python3 -m pinfeed_ml embed
python3 -m pinfeed_ml fetch              # candidates from Danbooru
python3 -m pinfeed_ml embed
python3 -m pinfeed_ml train
cd .. && ./build/pinfeed
```

After the first run the buttons do it: **Pobierz nowe** runs fetch, embed and
train in a row; **Ucz ponownie** only trains.

`import-library --folder DIR` takes any folder of pictures instead.

## How it ranks

1. **Embeddings.** CLIP's vision transformer (`ml/pinfeed_ml/clip_vision.py`,
   OpenAI's weights) turns each picture into a unit vector; pictures that
   look alike point the same way. The board shows the 360-pixel previews
   and CLIP sees those too, never the full files.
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

- Database: `~/.local/share/pinfeed/pins.sqlite3` (`PINFEED_DB` overrides)
- Model and previews: `~/.cache/pinfeed/` (`PINFEED_CACHE` overrides)
- B.LAIR_QT's library and settings are only read.

## Tests

```bash
ctest --test-dir build --output-on-failure
```

Both halves, no network, no model: the vision transformer runs on random
weights, the Danbooru client on canned answers, the window offscreen.

## License

Copyright (c) 2026 re-v0. Mozilla Public License 2.0 — see [LICENSE](LICENSE).
CLIP's weights are OpenAI's, under the MIT licence; they are downloaded,
not shipped.
