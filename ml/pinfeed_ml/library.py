# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""What the user already has: B.LAIR_QT's library, or any folder of images.

B.LAIR_QT's files are only read: its database is opened read-only and its
settings are parsed as text, never through Qt, which could write them back.
"""

import configparser
import sqlite3
from pathlib import Path

from . import db as pindb
from . import paths

IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp"}


def is_image(path: str | Path) -> bool:
    return Path(path).suffix.lower() in IMAGE_EXTENSIONS


def import_blairqt(db, library: Path | None = None) -> tuple[int, int]:
    """Adds every downloaded image of B.LAIR_QT's library that still exists.
    Videos are left out: there is no frame to embed without a decoder.
    Returns (added, skipped)."""
    library = Path(library) if library else paths.blairqt_library()
    source = sqlite3.connect(f"file:{library}?mode=ro", uri=True)
    added = skipped = 0
    try:
        rows = source.execute(
            "SELECT source, post_id, file_path, post_page_url, tags, rating FROM posts ORDER BY id").fetchall()
    finally:
        source.close()
    for site, post_id, file_path, post_url, tags, rating in rows:
        if not is_image(file_path) or not Path(file_path).exists():
            skipped += 1
            continue
        if pindb.add_image(db, kind="library", source=site, post_id=post_id, local_path=file_path,
                           post_url=post_url, tags=tags or "", rating=rating or ""):
            added += 1
    db.commit()
    return added, skipped


def import_folder(db, folder: Path) -> int:
    """Adds the images of a folder and its subfolders, without tags."""
    added = 0
    for path in sorted(Path(folder).rglob("*")):
        if path.is_file() and is_image(path) and not path.name.startswith("."):
            if pindb.add_image(db, kind="library", source="folder", local_path=str(path.resolve())):
                added += 1
    db.commit()
    return added


def _qsettings_list(value: str) -> list[str]:
    """A QStringList as QSettings writes it into an INI file."""
    value = value.strip()
    if not value or value == "@Invalid()":
        return []
    parts = [p.strip() for p in value.split(",")]
    return [p.strip('"') for p in parts if p.strip('"')]


def blairqt_blacklist(source: str, settings: Path | None = None) -> set[str]:
    """B.LAIR_QT's global blacklist plus the one for this source."""
    settings = Path(settings) if settings else paths.blairqt_settings()
    if not settings.exists():
        return set()
    parser = configparser.RawConfigParser(strict=False)
    parser.optionxform = str
    parser.read(settings, encoding="utf-8")
    tags = set()
    if parser.has_option("blacklist", "global"):
        tags |= set(_qsettings_list(parser.get("blacklist", "global")))
    if parser.has_section("blacklistPerSource"):
        for key, value in parser.items("blacklistPerSource"):
            if key == source or key.replace("%20", " ") == source:
                tags |= set(_qsettings_list(value))
    return {t.lower() for t in tags}
