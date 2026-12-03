# Copyright (c) 2026 re-v0
# Portions: Copyright (c) 2021 OpenAI (MIT, see LICENSES/MIT-OpenAI-CLIP.txt)
# SPDX-License-Identifier: MPL-2.0 AND MIT
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""The image half of OpenAI's CLIP, written out here so that it runs on any
PyTorch, on the CPU, in float32, without the clip package.

CLIP turns an image into 512 numbers such that similar-looking images get
similar numbers. This is the vision transformer; the text half (search by
description) is in clip_text.py.

The layers and the preprocessing follow CLIP's clip/model.py and clip.py
(github.com/openai/CLIP, MIT); NOTICE.md says more, with what OpenAI's model
card asks of its use. The weights are OpenAI's ViT-B/32 release (MIT licence). They are fetched
once by `python3 -m hoard_ml fetch-model` and checked against the
SHA-256 that is part of their official address.

OpenAI ships them as a TorchScript archive. torch.jit.load would read it,
but runs the archive's code to do so and is not supported from Python 3.14
on; read_torchscript_weights() reads only the numbers, with a pickle reader
that refuses anything but tensors and plain module objects.
"""

import hashlib
import io
import pickle
import urllib.request
import zipfile
from collections import OrderedDict
from pathlib import Path

import numpy as np
import torch
from PIL import Image
from torch import nn

from . import USER_AGENT, paths

MODEL_NAME = "clip-vit-b32"
MODEL_URL = ("https://openaipublic.azureedge.net/clip/models/"
             "40d365715913c9da98579312b702a82c18be219cc2a73407c4526f58eba950af/ViT-B-32.pt")
MODEL_SHA256 = "40d365715913c9da98579312b702a82c18be219cc2a73407c4526f58eba950af"
MODEL_FILE = "ViT-B-32.pt"

INPUT_SIZE = 224
# CLIP sees every picture at the size of a Danbooru preview: a candidate is
# one already, and a picture of the library is made into one first, so that
# the taste model compares what is in the pictures, not how sharp they are.
PREVIEW_SIZE = 360
PREVIEW_JPEG_QUALITY = 85
MEAN = np.array([0.48145466, 0.4578275, 0.40821073], dtype=np.float32)
STD = np.array([0.26862954, 0.26130258, 0.27577711], dtype=np.float32)


class QuickGELU(nn.Module):
    def forward(self, x):
        return x * torch.sigmoid(1.702 * x)


class ResidualAttentionBlock(nn.Module):
    def __init__(self, width: int, heads: int, attn_mask: torch.Tensor | None = None):
        super().__init__()
        self.attn = nn.MultiheadAttention(width, heads)
        # The text half's tokens see only those before them; images see all.
        self.attn_mask = attn_mask
        self.ln_1 = nn.LayerNorm(width)
        self.mlp = nn.Sequential(OrderedDict([
            ("c_fc", nn.Linear(width, width * 4)),
            ("gelu", QuickGELU()),
            ("c_proj", nn.Linear(width * 4, width)),
        ]))
        self.ln_2 = nn.LayerNorm(width)

    def forward(self, x):
        y = self.ln_1(x)
        mask = None if self.attn_mask is None else self.attn_mask.to(dtype=x.dtype)
        x = x + self.attn(y, y, y, need_weights=False, attn_mask=mask)[0]
        return x + self.mlp(self.ln_2(x))


class Transformer(nn.Module):
    def __init__(self, width: int, layers: int, heads: int, attn_mask: torch.Tensor | None = None):
        super().__init__()
        self.resblocks = nn.Sequential(*[ResidualAttentionBlock(width, heads, attn_mask) for _ in range(layers)])

    def forward(self, x):
        return self.resblocks(x)


class VisionTransformer(nn.Module):
    """Cuts the image into patches, lets every patch look at every other
    through the transformer, and reads the result off one extra token."""

    def __init__(self, resolution: int, patch: int, width: int, layers: int, heads: int, output_dim: int):
        super().__init__()
        self.conv1 = nn.Conv2d(3, width, kernel_size=patch, stride=patch, bias=False)
        scale = width ** -0.5
        self.class_embedding = nn.Parameter(scale * torch.randn(width))
        self.positional_embedding = nn.Parameter(scale * torch.randn((resolution // patch) ** 2 + 1, width))
        self.ln_pre = nn.LayerNorm(width)
        self.transformer = Transformer(width, layers, heads)
        self.ln_post = nn.LayerNorm(width)
        self.proj = nn.Parameter(scale * torch.randn(width, output_dim))

    def forward(self, x):
        x = self.conv1(x)                                  # [n, width, grid, grid]
        x = x.reshape(x.shape[0], x.shape[1], -1).permute(0, 2, 1)  # [n, patches, width]
        cls = self.class_embedding + torch.zeros(x.shape[0], 1, x.shape[-1], dtype=x.dtype)
        x = torch.cat([cls, x], dim=1) + self.positional_embedding
        x = self.ln_pre(x)
        x = self.transformer(x.permute(1, 0, 2)).permute(1, 0, 2)
        return self.ln_post(x[:, 0, :]) @ self.proj


def vision_from_state_dict(state: dict) -> VisionTransformer:
    """Builds the vision transformer that fits CLIP's weights and loads them."""
    visual = {k[len("visual."):]: v.float() for k, v in state.items() if k.startswith("visual.")}
    width = visual["conv1.weight"].shape[0]
    patch = visual["conv1.weight"].shape[-1]
    grid = round((visual["positional_embedding"].shape[0] - 1) ** 0.5)
    layers = len({k.split(".")[2] for k in visual if k.startswith("transformer.resblocks.")})
    model = VisionTransformer(patch * grid, patch, width, layers, width // 64, visual["proj"].shape[1])
    model.load_state_dict(visual)
    return model.eval()


def model_path() -> Path:
    return paths.model_dir() / MODEL_FILE


def sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def fetch_model(progress=print) -> Path:
    """Downloads the weights once; a file that does not match the checksum
    is deleted rather than used."""
    target = model_path()
    if target.exists() and sha256_of(target) == MODEL_SHA256:
        return target
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = target.with_suffix(".part")
    progress(f"downloading {MODEL_URL}")
    request = urllib.request.Request(MODEL_URL, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(request, timeout=60) as response, open(partial, "wb") as out:
        total = int(response.headers.get("Content-Length", 0))
        done = 0
        while chunk := response.read(1 << 20):
            out.write(chunk)
            done += len(chunk)
            if total and done % (32 << 20) < (1 << 20):
                progress(f"  {done >> 20} / {total >> 20} MB")
    if sha256_of(partial) != MODEL_SHA256:
        partial.unlink()
        raise RuntimeError("the downloaded model does not match its checksum; deleted")
    partial.replace(target)  # rename() fails on Windows when target exists
    return target


# The storages a TorchScript archive keeps its tensors in.
_STORAGE_DTYPES = {
    "FloatStorage": np.float32, "HalfStorage": np.float16, "DoubleStorage": np.float64,
    "LongStorage": np.int64, "IntStorage": np.int32, "BoolStorage": np.bool_,
}


class _ScriptObject:
    """A module of the archive: its attributes and nothing else. Pickle
    fills __dict__ from the archive's state; no code of the archive runs."""


class _StorageType:
    def __init__(self, name: str):
        self.dtype = _STORAGE_DTYPES[name]


def _rebuild_tensor(storage, offset, size, stride, *_):
    return torch.from_numpy(storage).as_strided(tuple(size), tuple(stride), offset)


class _WeightsUnpickler(pickle.Unpickler):
    """Only what a TorchScript archive of weights needs. Any other global -
    a function the pickle would call, a class it would build - stops the
    reading before it runs."""

    def __init__(self, data: bytes, archive: zipfile.ZipFile, prefix: str):
        super().__init__(io.BytesIO(data))
        self.archive = archive
        self.prefix = prefix
        self.storages: dict[str, np.ndarray] = {}

    def find_class(self, module, name):
        if module.startswith("__torch__.") or module == "__torch__":
            return type(name, (_ScriptObject,), {})
        if module == "collections" and name == "OrderedDict":
            return OrderedDict
        if module == "torch._utils" and name == "_rebuild_tensor_v2":
            return _rebuild_tensor
        if module == "torch" and name in _STORAGE_DTYPES:
            return _StorageType(name)
        raise pickle.UnpicklingError(f"refusing {module}.{name} in the model file")

    def persistent_load(self, pid):
        kind, storage_type, key, _location, _numel = pid
        if kind != "storage" or not isinstance(storage_type, _StorageType):
            raise pickle.UnpicklingError(f"unexpected reference {pid!r} in the model file")
        if key not in self.storages:
            raw = self.archive.read(f"{self.prefix}/data/{key}")
            self.storages[key] = np.frombuffer(raw, dtype=storage_type.dtype).copy()
        return self.storages[key]


def _collect_tensors(obj, prefix: str, out: dict) -> None:
    for name, value in vars(obj).items():
        if isinstance(value, torch.Tensor):
            out[prefix + name] = value
        elif isinstance(value, _ScriptObject):
            _collect_tensors(value, f"{prefix}{name}.", out)


def read_torchscript_weights(path: Path) -> dict[str, torch.Tensor]:
    """Every tensor of a TorchScript archive, named as its state_dict()
    names it ("visual.conv1.weight", ...)."""
    with zipfile.ZipFile(path) as archive:
        pickles = [n for n in archive.namelist() if n.endswith("/data.pkl") and n.count("/") == 1]
        if len(pickles) != 1:
            raise ValueError(f"{path} is not a TorchScript archive")
        prefix = pickles[0].split("/")[0]
        root = _WeightsUnpickler(archive.read(pickles[0]), archive, prefix).load()
    if not isinstance(root, _ScriptObject):
        raise ValueError(f"{path} holds no module")
    weights: dict[str, torch.Tensor] = {}
    _collect_tensors(root, "", weights)
    return weights


def load_model(path: Path | None = None) -> VisionTransformer:
    path = Path(path) if path else model_path()
    if not path.exists():
        raise FileNotFoundError(f"{path} is missing; run: python3 -m hoard_ml fetch-model")
    return vision_from_state_dict(read_torchscript_weights(path))


def preprocess(image: Image.Image) -> np.ndarray:
    """What CLIP was trained on: the shorter side scaled to 224 (bicubic),
    the middle 224x224 cut out, colours normalised. Returns [3, 224, 224]."""
    image = image.convert("RGB")
    w, h = image.size
    # As torchvision's Resize(224) computes it: the longer side truncated.
    if w <= h:
        size = (INPUT_SIZE, int(INPUT_SIZE * h / w))
    else:
        size = (int(INPUT_SIZE * w / h), INPUT_SIZE)
    image = image.resize(size, Image.Resampling.BICUBIC)
    left = int(round((size[0] - INPUT_SIZE) / 2.0))
    top = int(round((size[1] - INPUT_SIZE) / 2.0))
    image = image.crop((left, top, left + INPUT_SIZE, top + INPUT_SIZE))
    pixels = np.asarray(image, dtype=np.float32) / 255.0
    return ((pixels - MEAN) / STD).transpose(2, 0, 1)


def as_preview(image: Image.Image) -> Image.Image:
    """The picture as a Danbooru preview shows it: within 360x360 pixels,
    saved as a JPEG. A picture that small already is only re-encoded."""
    image = image.convert("RGB")
    image.thumbnail((PREVIEW_SIZE, PREVIEW_SIZE), Image.Resampling.LANCZOS)
    buffer = io.BytesIO()
    image.save(buffer, "JPEG", quality=PREVIEW_JPEG_QUALITY)
    buffer.seek(0)
    with Image.open(buffer) as preview:
        preview.load()
        return preview.copy()


def open_image(path: Path) -> Image.Image:
    """The first frame of an animation, fully loaded so the file is closed."""
    with Image.open(path) as image:
        image.seek(0)
        image.load()
        return image.copy()


@torch.inference_mode()
def embed(model: nn.Module, images: list[Image.Image], batch_size: int = 16) -> np.ndarray:
    """L2-normalised vectors, one row per image."""
    rows = []
    for start in range(0, len(images), batch_size):
        batch = np.stack([preprocess(i) for i in images[start:start + batch_size]])
        rows.append(model(torch.from_numpy(batch)).numpy())
    out = np.concatenate(rows) if rows else np.zeros((0, 0), dtype=np.float32)
    return out / np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-12)
