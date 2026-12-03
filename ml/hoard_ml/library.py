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
import re
import sqlite3
import urllib.parse
from pathlib import Path

from PIL import Image

from . import db as pindb
from . import paths

IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp"}


def is_image(path: str | Path) -> bool:
    return Path(path).suffix.lower() in IMAGE_EXTENSIONS


def under(path: str | Path, folders) -> bool:
    """Whether a file lies in one of the folders (or their subfolders), by
    the names given or by where symbolic links lead."""
    if not folders:
        return False
    # normcase: Windows' names are the same in either case and either slash.
    texts = {os.path.normcase(p) for p in (os.path.abspath(str(path)), os.path.realpath(str(path)))}
    for folder in folders:
        for root in {os.path.normcase(p) for p in (os.path.abspath(str(folder)), os.path.realpath(str(folder)))}:
            if any(text == root or text.startswith(root.rstrip(os.sep) + os.sep) for text in texts):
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
    source = sqlite3.connect(paths.read_only(library), uri=True, timeout=30)
    added = skipped = 0
    seen = set()
    try:
        # The file's address names it by its hash on most sites: what tells a
        # copy from another site without CLIP. Older libraries may lack it.
        columns = {row[1] for row in source.execute("PRAGMA table_info(posts)")}
        address = "file_url" if "file_url" in columns else "NULL"
        rows = source.execute(
            f"SELECT source, post_id, file_path, post_page_url, tags, rating, {address} FROM posts ORDER BY id").fetchall()
    finally:
        source.close()
    for site, post_id, file_path, post_url, tags, rating, file_url in rows:
        file_path = paths.file_text(file_path)
        if not is_image(file_path) or not Path(file_path).exists() or under(file_path, exclude):
            skipped += 1
            continue
        seen.add(file_path)
        if pindb.add_image(db, kind="library", source=site, post_id=post_id, local_path=file_path,
                           post_url=post_url, tags=tags or "", rating=rating or "", file_url=file_url or None):
            added += 1
        elif promote(db, site, post_id, file_path):
            # Downloaded in B.LAIR_QT while it was a candidate here.
            added += 1
        else:
            adopt(db, site, post_id, file_path, post_url, tags or "", rating or "", file_url or "")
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


def adopt(db, site: str, post_id: str, file_path: str, post_url: str, tags: str, rating: str,
          file_url: str = "") -> None:
    """What B.LAIR_QT says of a picture known already: one first found in a
    folder gets its site, post and tags; one B.LAIR_QT has moved keeps its
    verdict under its new place; one imported before HOARD kept addresses
    gets its file's."""
    db.execute("UPDATE images SET source = ?, post_id = ?, post_url = ?, tags = ?, rating = ?, guessed_tags = ''"
               " WHERE local_path = ? AND source = 'folder'"
               " AND NOT EXISTS (SELECT 1 FROM images AS other WHERE other.source = ? AND other.post_id = ?)",
               (site, post_id, post_url, tags, rating, file_path, site, post_id))
    if file_url:
        db.execute("UPDATE images SET file_url = ? WHERE kind = 'library' AND source = ? AND post_id = ?"
                   " AND (file_url IS NULL OR file_url = '')", (file_url, site, post_id))
    row = db.execute("SELECT id, local_path FROM images WHERE kind = 'library' AND source = ? AND post_id = ?",
                     (site, post_id)).fetchone()
    if row and row[1] != file_path and (not (row[1] and Path(row[1]).exists()) or _same_file(row[1], file_path)):
        # Moved, or the same file written another way ("//", "\\"): kept as
        # B.LAIR_QT has it now, so that it counts as covered by it.
        db.execute("UPDATE OR IGNORE images SET local_path = ? WHERE id = ?", (file_path, row[0]))


def _same_file(a: str, b: str) -> bool:
    try:
        return os.path.samefile(a, b)
    except OSError:
        return False


def shown_size(image: Image.Image) -> tuple[int, int]:
    """A picture's size as it is shown: a camera's may lie on its side."""
    width, height = image.size
    try:
        turned = image.getexif().get(0x0112, 1) in (5, 6, 7, 8)
    except Exception:  # a broken EXIF block says nothing
        turned = False
    return (height, width) if turned else (width, height)


def measure(db) -> int:
    """The sizes of library pictures not known yet, so that their cards have
    their shape. Reads the files' headers only."""
    sizes = []
    for image_id, local_path in db.execute("SELECT id, local_path FROM images WHERE kind = 'library'"
                                           " AND (width = 0 OR height = 0)").fetchall():
        try:
            with Image.open(local_path) as image:
                sizes.append((*shown_size(image), image_id))
        except Exception:  # not readable: shown as a square, if at all
            continue
    db.executemany("UPDATE images SET width = ?, height = ? WHERE id = ?", sizes)
    db.commit()
    return len(sizes)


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


def import_folder(db, folder: Path, exclude=(), seen: set[str] | None = None) -> int:
    """Adds the images of a folder and its subfolders, without tags; hidden
    files and folders, and excluded folders, are left out. The files it took
    are added to `seen`."""
    added = 0
    folder = Path(folder)
    if under(folder, exclude):
        return 0
    for root, dirs, files in os.walk(folder):
        dirs[:] = sorted(d for d in dirs if not d.startswith(".") and not under(os.path.join(root, d), exclude))
        for name in sorted(files):
            path = Path(root) / name
            if name.startswith(".") or not is_image(path):
                continue
            file_path = paths.file_text(path.resolve())
            if seen is not None:
                seen.add(file_path)
            if pindb.add_image(db, kind="library", source="folder", local_path=file_path):
                added += 1
    db.commit()
    return added


_INI_ESCAPE = re.compile(r"\\(x[0-9a-fA-F]{1,4}|[0-7]{1,3}|.)", re.DOTALL)
_INI_LETTERS = {"a": "\a", "b": "\b", "f": "\f", "n": "\n", "r": "\r", "t": "\t", "v": "\v"}


def _ini_unescape(text: str) -> str:
    def one(match):
        code = match.group(1)
        if code[0] == "x" and len(code) > 1:
            return chr(int(code[1:], 16))
        if code[0] in "01234567":
            return chr(int(code, 8))
        return _INI_LETTERS.get(code, code)
    return _INI_ESCAPE.sub(one, text)


def _qsettings_list(value: str) -> list[str]:
    """A QStringList as QSettings writes it into an INI file: commas between,
    quotes around what holds one, backslashes before what is not ASCII."""
    value = value.strip()
    if not value or value == "@Invalid()":
        return []
    parts, part, quoted, i = [], "", False, 0
    while i < len(value):
        c = value[i]
        if c == "\\" and i + 1 < len(value):
            part += value[i:i + 2]
            i += 2
            continue
        if c == '"':
            quoted = not quoted
        elif c == "," and not quoted:
            parts.append(part)
            part = ""
        else:
            part += c
        i += 1
    parts.append(part)
    return [p for p in (_ini_unescape(p.strip()) for p in parts) if p]


def _registry_list(value) -> list[str]:
    """A QStringList as QSettings keeps it in the Windows registry: a
    REG_MULTI_SZ, or one REG_SZ (empty: "@Invalid()")."""
    if isinstance(value, (list, tuple)):
        return [str(v) for v in value if str(v)]
    if isinstance(value, str) and value and value != "@Invalid()":
        return [value]
    return []


def _blairqt_registry(winreg=None) -> tuple[list[str], dict[str, list[str]]]:
    """B.LAIR_QT's blacklists where it keeps them on Windows:
    HKEY_CURRENT_USER\\Software\\blairqt\\blairqt (QSettings' native format)."""
    if winreg is None:
        import winreg
    base = "Software\\blairqt\\blairqt\\"
    every, per_source = [], {}
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, base + "blacklist") as key:
            every = _registry_list(winreg.QueryValueEx(key, "global")[0])
    except OSError:
        pass
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, base + "blacklistPerSource") as key:
            index = 0
            while True:
                try:
                    name, value, _ = winreg.EnumValue(key, index)
                except OSError:
                    break
                per_source[name] = _registry_list(value)
                index += 1
    except OSError:
        pass
    return every, per_source


def _blairqt_ini(settings: Path) -> tuple[list[str], dict[str, list[str]]]:
    parser = configparser.RawConfigParser(strict=False, delimiters=("=",))
    parser.optionxform = str
    try:
        parser.read(settings, encoding="utf-8")
    except (configparser.Error, OSError, UnicodeDecodeError) as error:
        # Going on without it would fetch what the user blocks.
        raise ValueError(f"B.LAIR_QT's settings cannot be read ({settings}): {error}") from error
    every = _qsettings_list(parser.get("blacklist", "global")) if parser.has_option("blacklist", "global") else []
    per_source = {}
    if parser.has_section("blacklistPerSource"):
        per_source = {key: _qsettings_list(value) for key, value in parser.items("blacklistPerSource")}
    return every, per_source


def blairqt_blacklist(source: str, settings: Path | None = None, winreg=None) -> set[str]:
    """B.LAIR_QT's global blacklist plus the one for this source: from its
    settings file, or on Windows from the registry."""
    settings = Path(settings) if settings else paths.blairqt_settings()
    if settings is None:
        every, per_source = _blairqt_registry(winreg)
    elif settings.exists():
        every, per_source = _blairqt_ini(settings)
    else:
        return set()
    tags = set(every)
    for key, value in per_source.items():
        # B.LAIR_QT percent-encodes a site's name, and QSettings the key.
        once = urllib.parse.unquote(key)
        if source in (key, once, urllib.parse.unquote(once)):
            tags |= set(value)
    return {t.lower() for t in tags}
