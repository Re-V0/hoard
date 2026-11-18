# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""The image half of OpenAI's CLIP, written out here so that it runs on any
PyTorch, on the CPU, in float32, without the clip package.

CLIP turns an image into 512 numbers such that similar-looking images get
similar numbers. Only the vision transformer is needed for that; the text
half (search by description) is not here yet.

The weights are OpenAI's ViT-B/32 release (MIT licence). They are fetched
once by `python3 -m pinfeed_ml fetch-model` and checked against the
SHA-256 that is part of their official address.
"""

import hashlib
import urllib.request
from collections import OrderedDict
from pathlib import Path

import numpy as np
import torch
from PIL import Image
from torch import nn

from . import paths

MODEL_NAME = "clip-vit-b32"
MODEL_URL = ("https://openaipublic.azureedge.net/clip/models/"
             "40d365715913c9da98579312b702a82c18be219cc2a73407c4526f58eba950af/ViT-B-32.pt")
MODEL_SHA256 = "40d365715913c9da98579312b702a82c18be219cc2a73407c4526f58eba950af"
MODEL_FILE = "ViT-B-32.pt"

INPUT_SIZE = 224
MEAN = np.array([0.48145466, 0.4578275, 0.40821073], dtype=np.float32)
STD = np.array([0.26862954, 0.26130258, 0.27577711], dtype=np.float32)


class QuickGELU(nn.Module):
    def forward(self, x):
        return x * torch.sigmoid(1.702 * x)


class ResidualAttentionBlock(nn.Module):
    def __init__(self, width: int, heads: int):
        super().__init__()
        self.attn = nn.MultiheadAttention(width, heads)
        self.ln_1 = nn.LayerNorm(width)
        self.mlp = nn.Sequential(OrderedDict([
            ("c_fc", nn.Linear(width, width * 4)),
            ("gelu", QuickGELU()),
            ("c_proj", nn.Linear(width * 4, width)),
        ]))
        self.ln_2 = nn.LayerNorm(width)

    def forward(self, x):
        y = self.ln_1(x)
        x = x + self.attn(y, y, y, need_weights=False)[0]
        return x + self.mlp(self.ln_2(x))


class Transformer(nn.Module):
    def __init__(self, width: int, layers: int, heads: int):
        super().__init__()
        self.resblocks = nn.Sequential(*[ResidualAttentionBlock(width, heads) for _ in range(layers)])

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
    request = urllib.request.Request(MODEL_URL, headers={"User-Agent": "pinfeed/0.1"})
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
    partial.rename(target)
    return target


def load_model(path: Path | None = None) -> VisionTransformer:
    path = Path(path) if path else model_path()
    if not path.exists():
        raise FileNotFoundError(f"{path} is missing; run: python3 -m pinfeed_ml fetch-model")
    # OpenAI ships a TorchScript archive; only its weights are used.
    archive = torch.jit.load(str(path), map_location="cpu")
    return vision_from_state_dict(archive.state_dict())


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
