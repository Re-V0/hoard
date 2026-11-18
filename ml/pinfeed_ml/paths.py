# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Where things live. PINFEED_DB and PINFEED_CACHE override the defaults,
so the tests (and experiments) never touch the real database."""

import os
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCHEMA = REPO_ROOT / "schema.sql"


def _xdg(name: str, fallback: str) -> Path:
    value = os.environ.get(name)
    return Path(value) if value else Path.home() / fallback


def database_path() -> Path:
    if os.environ.get("PINFEED_DB"):
        return Path(os.environ["PINFEED_DB"])
    return _xdg("XDG_DATA_HOME", ".local/share") / "pinfeed" / "pins.sqlite3"


def cache_dir() -> Path:
    if os.environ.get("PINFEED_CACHE"):
        return Path(os.environ["PINFEED_CACHE"])
    return _xdg("XDG_CACHE_HOME", ".cache") / "pinfeed"


def model_dir() -> Path:
    return cache_dir() / "models"


def thumb_dir() -> Path:
    return cache_dir() / "thumbs"


# B.LAIR_QT's files, read and never written.
def blairqt_library() -> Path:
    return _xdg("XDG_DATA_HOME", ".local/share") / "blairqt" / "blairqt" / "library.sqlite3"


def blairqt_settings() -> Path:
    return _xdg("XDG_CONFIG_HOME", ".config") / "blairqt" / "blairqt.conf"
