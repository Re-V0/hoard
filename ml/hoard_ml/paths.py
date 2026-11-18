# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Where things live. HOARD_DB and HOARD_CACHE override the defaults,
so the tests (and experiments) never touch the real database."""

import os
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCHEMA = REPO_ROOT / "schema.sql"
# The sites B.LAIR_QT knows out of the box; the same file as its own.
BUILTIN_SOURCES = REPO_ROOT / "sources.json"


def _xdg(name: str, fallback: str) -> Path:
    value = os.environ.get(name)
    return Path(value) if value else Path.home() / fallback


def database_path() -> Path:
    if os.environ.get("HOARD_DB"):
        return Path(os.environ["HOARD_DB"])
    return _xdg("XDG_DATA_HOME", ".local/share") / "hoard" / "hoard.sqlite3"


def cache_dir() -> Path:
    if os.environ.get("HOARD_CACHE"):
        return Path(os.environ["HOARD_CACHE"])
    return _xdg("XDG_CACHE_HOME", ".cache") / "hoard"


def model_dir() -> Path:
    return cache_dir() / "models"


def thumb_dir() -> Path:
    return cache_dir() / "thumbs"


# B.LAIR_QT's files, read and never written.
def blairqt_library() -> Path:
    return _xdg("XDG_DATA_HOME", ".local/share") / "blairqt" / "blairqt" / "library.sqlite3"


def blairqt_settings() -> Path:
    return _xdg("XDG_CONFIG_HOME", ".config") / "blairqt" / "blairqt.conf"


def blairqt_custom_sources() -> Path:
    return _xdg("XDG_DATA_HOME", ".local/share") / "blairqt" / "blairqt" / "custom_sources.json"


def custom_sources() -> Path:
    """HOARD's own sites, in B.LAIR_QT's format."""
    return _xdg("XDG_CONFIG_HOME", ".config") / "hoard" / "custom_sources.json"


def originals_dir() -> Path:
    """Originals fetched to be copied; "save" moves them instead of
    downloading again."""
    return cache_dir() / "originals"
