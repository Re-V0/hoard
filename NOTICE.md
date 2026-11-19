# Notices

HOARD – Heuristic Offline Affinity & Recommendation Deck.
Copyright (c) 2026 re-v0. Mozilla Public License 2.0, see [LICENSE](LICENSE).

## OpenAI CLIP

`ml/hoard_ml/clip_vision.py` is a port of the vision half of CLIP's
`clip/model.py` and of its image preprocessing (the layer layout, the
normalisation constants), and `ml/hoard_ml/clip_text.py` of its text half
and of `clip/simple_tokenizer.py`, from <https://github.com/openai/CLIP>:

> Copyright (c) 2021 OpenAI — MIT License, full text in
> [LICENSES/MIT-OpenAI-CLIP.txt](LICENSES/MIT-OpenAI-CLIP.txt).

CLIP is HOARD's optional add-on: HOARD runs without it, on tags.

**The weights** (`ViT-B-32.pt`, 353 976 522 bytes, SHA-256
`40d365715913c9da98579312b702a82c18be219cc2a73407c4526f58eba950af`) are
OpenAI's release from the same repository, which puts them under no licence
other than its MIT licence. HOARD does not ship them: it downloads them from
OpenAI's server on first use, after asking, into `~/.cache/hoard/models`,
and checks the checksum.

**The tokenizer's vocabulary** (`bpe_simple_vocab_16e6.txt.gz`, 1 356 917
bytes, git object `7b5088a527f720063f044eb928eee315f63b2fc0`) is part of the
same repository, under the same MIT licence. HOARD does not ship it either:
it downloads it on the first search by description, after asking, from
commit `3bee28119e6b28e75b82b811b87b56935314e6a5`, and checks it.

**OpenAI's model card** (<https://github.com/openai/CLIP/blob/main/model-card.md>)
describes CLIP as a research model. These are OpenAI's recommendations, not
terms of the licence, but HOARD keeps to them:

- any *deployed* use, commercial or not, is out of the scope OpenAI intended;
  HOARD uses the model only locally, to compare the user's own pictures;
- image search is recommended only after testing in the domain it is used
  in. CLIP was evaluated mostly on photographs, and drawings are not its
  domain, so its similarities can be wrong;
- surveillance and facial recognition are always out of scope. HOARD does
  neither and must not be extended to;
- the model carries the biases of the data it was trained on, which OpenAI's
  card describes.

## Pictures

- **Booru sites.** Suggestions are small pictures from the sites the user
  chose (Danbooru by default), fetched slowly (an API call a second per
  site), scaled to 360 pixels and kept in `~/.cache/hoard/thumbs` for the
  user's own board; an original is downloaded only when the user saves or
  copies it. The pictures belong to their artists; HOARD redistributes none
  of them. Each site's own terms apply to its use.
- **Plugins.** A Python plugin is code the user chose to run, as in
  B.LAIR_QT; HOARD runs it as it is and takes no responsibility for it.
- **B.LAIR_QT.** HOARD reads B.LAIR_QT's library database and settings
  (blacklist, download folder). It writes to the database only when the user
  saves a picture from the board: one row, the way B.LAIR_QT writes it, and
  only into the schema version it knows. Its settings, theme and sites are
  never written.
- **From B.LAIR_QT, the same author's MPL-2.0 project:** the list of
  built-in sites (`sources.json`), the twenty themes
  (`data/curated_themes.json`; the themes' colours follow the published
  palettes of Nord, Dracula, Gruvbox, Solarized, Catppuccin and the
  others, whose names are their authors'), and the engines' request and
  answer formats, rewritten in Python.

## The Flatpak

The Flatpak manifest (`packaging/flatpak/`) bundles PyTorch (CPU build,
BSD-3-Clause), NumPy (BSD-3-Clause), Pillow (MIT-CMU), regex (Apache-2.0),
SymPy, mpmath, NetworkX, Jinja2, MarkupSafe and fsspec (BSD-3-Clause),
filelock (Unlicense) and typing_extensions (PSF-2.0), installed from their
published wheels; each keeps its licence files in its `.dist-info` folder
inside the bundle. CLIP's weights and vocabulary are not bundled.

## Libraries used, not shipped

| | Licence |
|---|---|
| Qt 6 (Widgets, SQL, Concurrent), linked dynamically | LGPL-3.0 |
| SQLite, through Qt and Python | public domain |
| PyTorch | BSD-3-Clause |
| NumPy | BSD-3-Clause |
| Pillow | MIT-CMU |

Qt is a registered trademark of The Qt Company Ltd. Danbooru, OpenAI and
CLIP are names of their respective owners; HOARD is not affiliated with them.
