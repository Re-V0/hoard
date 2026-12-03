# Copyright (c) 2026 re-v0
# Portions: Copyright (c) 2021 OpenAI (MIT, see LICENSES/MIT-OpenAI-CLIP.txt)
# SPDX-License-Identifier: MPL-2.0 AND MIT
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""The text half of OpenAI's CLIP: a description turned into 512 numbers
that point the same way as the pictures it describes. With it the board
can be searched by words ("a cat in the rain").

The layers follow CLIP's clip/model.py (encode_text) and the tokenizer its
clip/simple_tokenizer.py, written out here like the image half. The weights
are in the same file as the image half's; only the tokenizer's vocabulary
(1.3 MB, MIT) is fetched on first use, from a fixed commit of OpenAI's
repository, and checked against the checksum git keeps for it.
"""

import functools
import gzip
import hashlib
import html
import urllib.request
from pathlib import Path

import numpy as np
import regex
import torch
from torch import nn

from . import USER_AGENT, clip_vision, paths

VOCAB_FILE = "bpe_simple_vocab_16e6.txt.gz"
VOCAB_URL = ("https://raw.githubusercontent.com/openai/CLIP/3bee28119e6b28e75b82b811b87b56935314e6a5/clip/"
             + VOCAB_FILE)
# git's object id of the file at that commit: sha1(b"blob <size>\0" + data).
VOCAB_GIT_BLOB = "7b5088a527f720063f044eb928eee315f63b2fc0"
VOCAB_SIZE = 1356917
CONTEXT = 77


# --- the vocabulary --------------------------------------------------------

def vocab_path() -> Path:
    return paths.model_dir() / VOCAB_FILE


def git_blob_id(data: bytes) -> str:
    return hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()


def fetch_vocab(progress=print) -> Path:
    target = vocab_path()
    if target.exists():
        return target
    progress(f"downloading CLIP's tokenizer vocabulary ({VOCAB_SIZE / 1e6:.1f} MB) from {VOCAB_URL}")
    request = urllib.request.Request(VOCAB_URL, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(request, timeout=60) as response:
        data = response.read()
    if git_blob_id(data) != VOCAB_GIT_BLOB:
        raise ValueError("the downloaded vocabulary does not match OpenAI's; not kept")
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = target.with_suffix(".part")
    partial.write_bytes(data)
    partial.replace(target)  # rename() fails on Windows when target exists
    return target


# --- the tokenizer (clip/simple_tokenizer.py) ------------------------------

@functools.lru_cache
def bytes_to_unicode() -> dict[int, str]:
    """Every byte as a printable character, so BPE never sees whitespace or
    control characters."""
    bs = list(range(ord("!"), ord("~") + 1)) + list(range(ord("¡"), ord("¬") + 1)) + list(range(ord("®"), ord("ÿ") + 1))
    cs = bs[:]
    n = 0
    for b in range(256):
        if b not in bs:
            bs.append(b)
            cs.append(256 + n)
            n += 1
    return dict(zip(bs, (chr(c) for c in cs)))


def _pairs(word: tuple) -> set:
    return {(a, b) for a, b in zip(word, word[1:])}


def _clean(text: str) -> str:
    # CLIP also runs ftfy here; for typed queries unescaping is what matters.
    text = html.unescape(html.unescape(text)).strip()
    return regex.sub(r"\s+", " ", text).strip()


class Tokenizer:
    START, END = "<|startoftext|>", "<|endoftext|>"
    PATTERN = regex.compile(r"""<\|startoftext\|>|<\|endoftext\|>|'s|'t|'re|'ve|'m|'ll|'d|[\p{L}]+|[\p{N}]|[^\s\p{L}\p{N}]+""",
                            regex.IGNORECASE)

    def __init__(self, vocab: Path):
        merges = gzip.decompress(Path(vocab).read_bytes()).decode("utf-8").split("\n")
        merges = [tuple(m.split()) for m in merges[1:49152 - 256 - 2 + 1]]
        tokens = list(bytes_to_unicode().values())
        tokens += [t + "</w>" for t in tokens]
        tokens += ["".join(m) for m in merges]
        tokens += [self.START, self.END]
        self.encoder = {t: i for i, t in enumerate(tokens)}
        self.ranks = {m: i for i, m in enumerate(merges)}
        self.cache = {self.START: self.START, self.END: self.END}

    def bpe(self, token: str) -> str:
        if token in self.cache:
            return self.cache[token]
        word = tuple(token[:-1]) + (token[-1] + "</w>",)
        pairs = _pairs(word)
        if not pairs:
            return token + "</w>"
        while True:
            bigram = min(pairs, key=lambda p: self.ranks.get(p, float("inf")))
            if bigram not in self.ranks:
                break
            first, second = bigram
            merged, i = [], 0
            while i < len(word):
                try:
                    j = word.index(first, i)
                except ValueError:
                    merged.extend(word[i:])
                    break
                merged.extend(word[i:j])
                i = j
                if word[i] == first and i < len(word) - 1 and word[i + 1] == second:
                    merged.append(first + second)
                    i += 2
                else:
                    merged.append(word[i])
                    i += 1
            word = tuple(merged)
            if len(word) == 1:
                break
            pairs = _pairs(word)
        result = " ".join(word)
        self.cache[token] = result
        return result

    def encode(self, text: str) -> list[int]:
        byte_encoder = bytes_to_unicode()
        ids = []
        for token in self.PATTERN.findall(_clean(text).lower()):
            token = "".join(byte_encoder[b] for b in token.encode("utf-8"))
            ids.extend(self.encoder[piece] for piece in self.bpe(token).split(" "))
        return ids

    def tokenize(self, texts: list[str]) -> torch.Tensor:
        """Start, the text, end - cut to CLIP's 77 places, zeros after."""
        rows = torch.zeros(len(texts), CONTEXT, dtype=torch.long)
        for i, text in enumerate(texts):
            ids = [self.encoder[self.START]] + self.encode(text)[:CONTEXT - 2] + [self.encoder[self.END]]
            rows[i, :len(ids)] = torch.tensor(ids)
        return rows


# --- the model (encode_text in clip/model.py) -------------------------------

class TextTransformer(nn.Module):
    """Reads the tokens left to right and takes the meaning off the end
    token, projected into the space the pictures are in."""

    def __init__(self, vocab_size: int, width: int, layers: int, heads: int, output_dim: int, context: int = CONTEXT):
        super().__init__()
        self.token_embedding = nn.Embedding(vocab_size, width)
        self.positional_embedding = nn.Parameter(torch.empty(context, width))
        mask = torch.full((context, context), float("-inf")).triu_(1)
        self.transformer = clip_vision.Transformer(width, layers, heads, attn_mask=mask)
        self.ln_final = nn.LayerNorm(width)
        self.text_projection = nn.Parameter(torch.empty(width, output_dim))

    def forward(self, tokens: torch.Tensor) -> torch.Tensor:
        x = self.token_embedding(tokens) + self.positional_embedding
        x = self.transformer(x.permute(1, 0, 2)).permute(1, 0, 2)
        x = self.ln_final(x)
        # The end token has the highest id of all.
        return x[torch.arange(x.shape[0]), tokens.argmax(dim=-1)] @ self.text_projection


def text_from_state_dict(state: dict) -> TextTransformer:
    names = ("token_embedding.", "positional_embedding", "transformer.", "ln_final.", "text_projection")
    text = {k: v.float() for k, v in state.items() if k.startswith(names)}
    vocab_size, width = text["token_embedding.weight"].shape
    layers = len({k.split(".")[2] for k in text if k.startswith("transformer.resblocks.")})
    model = TextTransformer(vocab_size, width, layers, width // 64, text["text_projection"].shape[1],
                            text["positional_embedding"].shape[0])
    model.load_state_dict(text)
    return model.eval()


def load_model(path: Path | None = None) -> TextTransformer:
    path = Path(path) if path else clip_vision.model_path()
    if not path.exists():
        raise FileNotFoundError(f"{path} is missing; run: python3 -m hoard_ml fetch-model")
    return text_from_state_dict(clip_vision.read_torchscript_weights(path))


@torch.no_grad()
def embed(model: TextTransformer, tokenizer: Tokenizer, texts: list[str]) -> np.ndarray:
    """Unit vectors, comparable with the pictures' by a dot product."""
    vectors = model(tokenizer.tokenize(texts)).numpy()
    return vectors / np.maximum(np.linalg.norm(vectors, axis=1, keepdims=True), 1e-12)


# --- from a description to a site's tags ----------------------------------

# Tags about the file or the post, not about what is in the picture.
META_TAGS = regex.compile(r"^(highres|absurdres|incredibly_absurdres|lowres|tagme|md5_mismatch|translated|revision|"
                          r"duplicate|jpeg_artifacts|artist_name|signature|watermark|web_address|dated|commentary|"
                          r"official_art|bad_.*|.*_commentary|.*_request|check_.*|.*_id)$")


def tag_phrase(tag: str) -> str:
    """A tag as CLIP reads text best: in a short sentence."""
    return "a picture of " + tag.replace("_", " ")


def tag_vectors(model: TextTransformer, tokenizer: Tokenizer, tags: list[str], cache: Path | None = None,
                batch: int = 128) -> dict[str, np.ndarray]:
    """Each tag's vector; those already worked out are kept in `cache`."""
    known: dict[str, np.ndarray] = {}
    if cache and Path(cache).exists():
        with np.load(cache, allow_pickle=False) as stored:
            known = dict(zip(stored["tags"].tolist(), stored["vectors"]))
    missing = [t for t in tags if t not in known]
    for start in range(0, len(missing), batch):
        chunk = missing[start:start + batch]
        for tag, vector in zip(chunk, embed(model, tokenizer, [tag_phrase(t) for t in chunk])):
            known[tag] = vector.astype(np.float32)
    if cache and missing:
        Path(cache).parent.mkdir(parents=True, exist_ok=True)
        partial = Path(cache).with_suffix(".part.npz")
        names = sorted(known)
        np.savez(partial, tags=np.array(names), vectors=np.stack([known[n] for n in names]))
        partial.replace(cache)
    return {t: known[t] for t in tags}


def closest_tags(description: np.ndarray, vectors: dict[str, np.ndarray], count: int,
                 blacklist: set[str] = frozenset()) -> list[str]:
    """The tags that say most nearly what the description says."""
    scored = sorted(((float(v @ description), t) for t, v in vectors.items()
                     if t.lower() not in blacklist and not META_TAGS.match(t)), reverse=True)
    return [t for _, t in scored[:count]]


def searches_for(tags: list[str], count: int) -> list[list[str]]:
    """What to ask the sites: the two closest tags together - narrower -
    then each tag alone. Two tags, because Danbooru allows no more without
    an account."""
    searches = [tags[:2]] if len(tags) >= 2 else []
    searches += [[t] for t in tags]
    return searches[:count]
