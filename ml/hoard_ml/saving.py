# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Saving a candidate into the library: its original file, downloaded into
a folder under the name B.LAIR_QT gives it (Danbooru_<id>.<ext>), and a row
in B.LAIR_QT's library, written the way B.LAIR_QT's LibraryDatabase writes
one. B.LAIR_QT reads its database on every library search, so the picture
shows up there too; HOARD reads it back on every import.
"""

import json
import re
import sqlite3
from pathlib import Path

from . import boorus
from . import db as pindb

# The version of B.LAIR_QT's library schema this writes (its kSchemaVersion).
BLAIRQT_SCHEMA = 2
_UNSAFE = re.compile(r'[\\/:*?"<>|\s]')


class SaveError(Exception):
    pass


def file_name(source: str, post_id: str, ext: str) -> str:
    """B.LAIR_QT's DownloadManager names files this way."""
    if not ext or len(ext) > 5:
        ext = "jpg"
    return f"{_UNSAFE.sub('_', source)}_{_UNSAFE.sub('_', post_id)}.{_UNSAFE.sub('_', ext)}"


def post_details(post_id: str) -> dict:
    post = json.loads(boorus.get(f"{boorus.BASE}/posts/{post_id}.json", boorus.API))
    if not post.get("file_url"):
        raise SaveError(f"post {post_id} has no file to download (removed, or for logged-in users only)")
    return post


def blairqt_row(post: dict, path: Path) -> dict:
    preview = ""
    for variant in post.get("media_asset", {}).get("variants", []) or []:
        if variant.get("type") == "180x180":
            preview = variant.get("url", "")
    return {
        "source": boorus.SITE, "post_id": str(post["id"]), "file_path": str(path),
        "file_url": post.get("file_url", ""), "preview_url": preview or post.get("preview_file_url", ""),
        "rating": post.get("rating", ""), "score": int(post.get("score") or 0),
        "width": int(post.get("image_width") or 0), "height": int(post.get("image_height") or 0),
        "source_url": post.get("source", ""), "post_page_url": f"{boorus.BASE}/posts/{post['id']}",
        "tags": post.get("tag_string", ""), "downloaded_at": pindb.now(),
    }


def open_blairqt(path: Path) -> sqlite3.Connection:
    # A long timeout: B.LAIR_QT may be writing at the same moment.
    con = sqlite3.connect(path, timeout=30, isolation_level=None)
    version = con.execute("PRAGMA user_version").fetchone()[0]
    if version != BLAIRQT_SCHEMA:
        con.close()
        raise SaveError(f"B.LAIR_QT's library has schema {version}, HOARD knows {BLAIRQT_SCHEMA}; "
                        "not writing to it")
    return con


def known_in_blairqt(path: Path, source: str, post_id: str) -> str | None:
    """The file of a post B.LAIR_QT already has, if it is still there."""
    con = sqlite3.connect(f"file:{path}?mode=ro", uri=True, timeout=30)
    try:
        for (file_path,) in con.execute("SELECT file_path FROM posts WHERE source = ? AND post_id = ?",
                                        (source, post_id)):
            if Path(file_path).exists():
                return file_path
    finally:
        con.close()
    return None


def register_in_blairqt(path: Path, row: dict) -> None:
    """LibraryDatabase::addOrUpdatePost: an upsert on file_path and the tag
    index rebuilt for the row, in one transaction."""
    con = open_blairqt(path)
    try:
        con.execute("BEGIN IMMEDIATE")
        con.execute(
            "INSERT INTO posts (source, post_id, file_path, file_url, preview_url, rating, score,"
            " width, height, source_url, post_page_url, tags, downloaded_at)"
            " VALUES (:source, :post_id, :file_path, :file_url, :preview_url, :rating, :score,"
            " :width, :height, :source_url, :post_page_url, :tags, :downloaded_at)"
            " ON CONFLICT(file_path) DO UPDATE SET"
            " source=excluded.source, post_id=excluded.post_id, file_url=excluded.file_url,"
            " preview_url=excluded.preview_url, rating=excluded.rating, score=excluded.score,"
            " width=excluded.width, height=excluded.height, source_url=excluded.source_url,"
            " post_page_url=excluded.post_page_url, tags=excluded.tags, downloaded_at=excluded.downloaded_at",
            row)
        (row_id,) = con.execute("SELECT id FROM posts WHERE file_path = ?", (row["file_path"],)).fetchone()
        con.execute("DELETE FROM post_tags WHERE post_id = ?", (row_id,))
        con.executemany("INSERT OR IGNORE INTO post_tags (post_id, tag) VALUES (?, ?)",
                        [(row_id, tag) for tag in row["tags"].split()])
        con.execute("COMMIT")
    except BaseException:
        if con.in_transaction:
            con.execute("ROLLBACK")
        raise
    finally:
        con.close()


def download(url: str, target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = target.with_name(target.name + ".part")
    try:
        partial.write_bytes(boorus.get(url, boorus.IMAGES))
        partial.rename(target)
    finally:
        partial.unlink(missing_ok=True)


def save(db, image_id: int, folder: Path, blairqt: Path | None) -> tuple[Path, bool]:
    """Saves a candidate. Returns the file and whether B.LAIR_QT's library
    got it. A post B.LAIR_QT already has is not downloaded again."""
    row = db.execute("SELECT kind, source, post_id FROM images WHERE id = ?", (image_id,)).fetchone()
    if row is None:
        raise SaveError(f"no image {image_id}")
    kind, source, post_id = row
    if kind == "library":
        raise SaveError("it is in the library already")
    if source != boorus.SITE or not post_id:
        raise SaveError(f"only {boorus.SITE} posts can be saved")

    if blairqt:
        open_blairqt(blairqt).close()  # a schema it does not know stops it before any download
    existing = known_in_blairqt(blairqt, source, post_id) if blairqt else None
    registered = False
    if existing:
        path = Path(existing)
        post = None
    else:
        post = post_details(post_id)
        path = Path(folder).resolve() / file_name(source, post_id, post.get("file_ext", ""))
        if not path.exists():
            download(post["file_url"], path)
        if blairqt:
            register_in_blairqt(blairqt, blairqt_row(post, path))
            registered = True

    update = {"id": image_id, "path": str(path)}
    sets = "kind = 'library', local_path = :path"
    if post:
        update |= {"tags": post.get("tag_string", ""), "rating": post.get("rating", ""),
                   "width": int(post.get("image_width") or 0), "height": int(post.get("image_height") or 0)}
        sets += ", tags = :tags, rating = :rating, width = :width, height = :height"
    db.execute(f"UPDATE images SET {sets} WHERE id = :id", update)
    db.commit()
    return path, registered
