# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""What the user already has: B.LAIR_QT's library, or any folder of images.

Importing only reads B.LAIR_QT's files: its database is opened read-only
and its settings are parsed as text. The one writer is saving.py, which adds
a picture saved from the board to B.LAIR_QT's library as B.LAIR_QT itself
would.
"""

import configparser
import os
import sqlite3
from pathlib import Path

from . import db as pindb
from . import paths

IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp"}


def is_image(path: str | Path) -> bool:
    return Path(path).suffix.lower() in IMAGE_EXTENSIONS


def under(path: str | Path, folders) -> bool:
    """Whether a file lies in one of the folders (or their subfolders)."""
    text = os.path.abspath(str(path))
    for folder in folders:
        root = os.path.abspath(str(folder))
        if text == root or text.startswith(root.rstrip(os.sep) + os.sep):
            return True
    return False


def import_blairqt(db, library: Path | None = None, exclude=()) -> tuple[int, int]:
    """Adds every downloaded image of B.LAIR_QT's library that still exists
    and is not in an excluded folder. Videos are left out: there is no
    frame to embed without a decoder. Returns (added, skipped)."""
    added, skipped, _ = import_blairqt_seen(db, library, exclude)
    return added, skipped


def import_blairqt_seen(db, library: Path | None = None, exclude=()) -> tuple[int, int, set[str]]:
    """import_blairqt(), and the files of B.LAIR_QT's library it took."""
    library = Path(library) if library else paths.blairqt_library()
    source = sqlite3.connect(f"file:{library}?mode=ro", uri=True)
    added = skipped = 0
    seen = set()
    try:
        rows = source.execute(
            "SELECT source, post_id, file_path, post_page_url, tags, rating FROM posts ORDER BY id").fetchall()
    finally:
        source.close()
    for site, post_id, file_path, post_url, tags, rating in rows:
        if not is_image(file_path) or not Path(file_path).exists() or under(file_path, exclude):
            skipped += 1
            continue
        seen.add(file_path)
        if pindb.add_image(db, kind="library", source=site, post_id=post_id, local_path=file_path,
                           post_url=post_url, tags=tags or "", rating=rating or ""):
            added += 1
        elif promote(db, site, post_id, file_path):
            # Downloaded in B.LAIR_QT while it was a candidate here.
            added += 1
    db.commit()
    return added, skipped, seen


def promote(db, site: str, post_id: str, file_path: str) -> bool:
    """A candidate whose post is now a file of the library becomes part of
    the library; its vector, made from the preview, stays."""
    cursor = db.execute(
        "UPDATE images SET kind = 'library', local_path = ? WHERE kind = 'candidate' AND source = ? AND post_id = ?"
        " AND NOT EXISTS (SELECT 1 FROM images AS other WHERE other.local_path = ?)",
        (file_path, site, post_id, file_path))
    return cursor.rowcount > 0


def prune_missing(db) -> int:
    """Forgets library pictures whose files are gone - deleted in B.LAIR_QT
    or in the folder. Their vectors and verdicts go with them."""
    return reconcile(db, None, (), ())


def reconcile(db, covered: set[str] | None, roots, exclude) -> int:
    """Forgets library pictures that are no longer the user's library: files
    that are gone, files in an excluded folder, and - when `covered` is
    given - files that neither came from B.LAIR_QT's library (`covered`)
    nor lie in one of `roots` (the library's folders, the folder pictures
    are saved to). The files themselves are never touched."""
    gone = []
    for image_id, local_path in db.execute("SELECT id, local_path FROM images WHERE kind = 'library'"):
        if not local_path or not Path(local_path).exists() or under(local_path, exclude):
            gone.append(image_id)
        elif covered is not None and local_path not in covered and not under(local_path, roots):
            gone.append(image_id)
    db.executemany("DELETE FROM images WHERE id = ?", [(i,) for i in gone])
    db.commit()
    return len(gone)


def import_folder(db, folder: Path, exclude=()) -> int:
    """Adds the images of a folder and its subfolders, without tags; hidden
    files and folders, and excluded folders, are left out."""
    added = 0
    folder = Path(folder)
    for root, dirs, files in os.walk(folder):
        dirs[:] = sorted(d for d in dirs if not d.startswith(".") and not under(os.path.join(root, d), exclude))
        for name in sorted(files):
            path = Path(root) / name
            if name.startswith(".") or not is_image(path):
                continue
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
