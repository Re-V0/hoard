# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Originals: fetched to be copied in full size, or saved into the library.

Saving puts the file into a folder under the name B.LAIR_QT gives it
(<Site>_<id>.<ext>) and adds a row to B.LAIR_QT's library, written the way
B.LAIR_QT's LibraryDatabase writes one. B.LAIR_QT reads its database on
every library search, so the picture shows up there too; HOARD reads it
back on every import.
"""

import json
import shutil
import sqlite3
import urllib.parse
from pathlib import Path

from . import boorus
from . import db as pindb
from . import paths
from . import sources as sites

# The version of B.LAIR_QT's library schema this writes (its kSchemaVersion).
BLAIRQT_SCHEMA = 2


class SaveError(Exception):
    pass


def file_name(source: str, post_id: str, ext: str) -> str:
    """B.LAIR_QT's DownloadManager names files this way."""
    ext = boorus._UNSAFE.sub("_", ext or "")
    if not ext or len(ext) > 5:
        ext = "jpg"
    return f"{boorus.file_stem(source, post_id)}.{ext}"


def _danbooru_details(post_id: str) -> tuple[str, dict, dict]:
    """A Danbooru candidate fetched before HOARD kept file addresses."""
    post = json.loads(boorus.get(f"{boorus.BASE}/posts/{post_id}.json", boorus.API))
    if not isinstance(post, dict) or not post.get("file_url"):
        raise SaveError(f"post {post_id} has no file to download (removed, or for logged-in users only)")
    meta = {"score": int(post.get("score") or 0), "width": int(post.get("image_width") or 0),
            "height": int(post.get("image_height") or 0), "source_url": post.get("source", ""),
            "ext": post.get("file_ext", "")}
    extra = {"tags": post.get("tag_string", ""), "rating": post.get("rating", ""),
             "post_url": f"{boorus.BASE}/posts/{post_id}"}
    return post["file_url"], meta, extra


def candidate(db, image_id: int) -> dict:
    row = db.execute("SELECT kind, source, post_id, file_url, meta, post_url, tags, rating, local_path"
                     " FROM images WHERE id = ?", (image_id,)).fetchone()
    if row is None:
        raise SaveError(f"no image {image_id}")
    info = dict(zip(("kind", "source", "post_id", "file_url", "meta", "post_url", "tags", "rating", "local_path"),
                    row))
    try:
        info["meta"] = json.loads(info["meta"] or "{}")
    except ValueError:
        info["meta"] = {}
    info["extra"] = {}
    if info["kind"] != "library" and not info["file_url"]:
        if info["source"] == boorus.SITE and info["post_id"]:
            info["file_url"], info["meta"], info["extra"] = _danbooru_details(info["post_id"])
        else:
            raise SaveError("the address of the original is not known; find it again with “Find new”")
    if not isinstance(info["meta"], dict):
        info["meta"] = {}
    if info["file_url"] and not info["meta"].get("ext"):
        info["meta"]["ext"] = Path(urllib.parse.urlparse(info["file_url"]).path).suffix.lstrip(".")
    return info


def download(url: str, target: Path, source: str = "") -> None:
    """A file of a site, with the site's own headers. A page in its place -
    a login, an error the server calls a success - is not kept as a picture."""
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = target.with_name(target.name + ".part")
    try:
        headers = sites.find(source).headers(boorus.USER_AGENT, url)
    except sites.SourceError:  # a site removed since
        headers = None
    try:
        data = boorus.get(url, boorus.limiter_for(url, "images"), headers)
        if data.lstrip()[:1] in (b"", b"<", b"{"):
            raise SaveError("the site sent a page instead of the picture")
        partial.write_bytes(data)
        partial.replace(target)  # rename() fails on Windows when target exists
    finally:
        partial.unlink(missing_ok=True)


def original(db, image_id: int) -> Path:
    """The full-size file of a picture: the library's own file, or the
    original of a suggestion, downloaded once into the cache."""
    info = candidate(db, image_id)
    if info["kind"] == "library":
        return Path(info["local_path"])
    target = paths.originals_dir() / file_name(info["source"], info["post_id"], info["meta"].get("ext", ""))
    if not target.exists():
        download(info["file_url"], target, info["source"])
    return target


# --- B.LAIR_QT's library -------------------------------------------------

def blairqt_row(info: dict, path: Path) -> dict:
    meta = info["meta"]
    return {
        "source": info["source"], "post_id": str(info["post_id"]), "file_path": paths.qt_text(path),
        "file_url": info["file_url"] or "", "preview_url": meta.get("preview_url", ""),
        "rating": info["extra"].get("rating", info["rating"] or ""), "score": int(meta.get("score") or 0),
        "width": int(meta.get("width") or 0), "height": int(meta.get("height") or 0),
        "source_url": meta.get("source_url", ""),
        "post_page_url": info["post_url"] or info["extra"].get("post_url", ""),
        "tags": info["extra"].get("tags", info["tags"] or ""), "downloaded_at": pindb.now(),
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
    con = sqlite3.connect(paths.read_only(path), uri=True, timeout=30)
    try:
        for (file_path,) in con.execute("SELECT file_path FROM posts WHERE source = ? AND post_id = ?",
                                        (source, post_id)):
            if Path(file_path).exists():
                return paths.real_file_text(file_path)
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


def _make_room(db, image_id: int, path: str) -> None:
    """An import running beside this may have found the new file in the
    library's folder already, as a picture from nowhere: this is it."""
    db.execute("DELETE FROM images WHERE local_path = ? AND id != ? AND source = 'folder'", (path, image_id))


def save(db, image_id: int, folder: Path, blairqt: Path | None) -> tuple[Path, bool]:
    """Saves a suggestion into the library. Returns the file and whether
    B.LAIR_QT's library got it. A post B.LAIR_QT already has is not
    downloaded again, nor one already fetched to be copied."""
    row = db.execute("SELECT kind, source, post_id FROM images WHERE id = ?", (image_id,)).fetchone()
    if row is None:
        raise SaveError(f"no image {image_id}")
    kind, source, post_id = row
    if kind == "library":
        raise SaveError("it is in the library already")
    if blairqt:
        open_blairqt(blairqt).close()  # a schema it does not know stops it before any download

    existing = known_in_blairqt(blairqt, source, post_id) if blairqt else None
    if existing:
        _make_room(db, image_id, existing)
        db.execute("UPDATE images SET kind = 'library', local_path = ? WHERE id = ?", (existing, image_id))
        db.commit()
        return Path(existing), False

    info = candidate(db, image_id)
    path = Path(folder).resolve() / file_name(source, post_id, info["meta"].get("ext", ""))
    if not path.exists():
        # By way of the cache: what is cut off half-way stays there, not in
        # the user's folder.
        cached = paths.originals_dir() / path.name
        if not cached.exists():
            download(info["file_url"], cached, source)
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.move(cached, path)
    registered = False
    if blairqt:
        register_in_blairqt(blairqt, blairqt_row(info, path))
        registered = True

    update = {"id": image_id, "path": paths.file_text(path), "file_url": info["file_url"],
              "meta": json.dumps(info["meta"])}
    sets = "kind = 'library', local_path = :path, file_url = :file_url, meta = :meta"
    if info["extra"]:
        update |= {"tags": info["extra"]["tags"], "rating": info["extra"]["rating"]}
        sets += ", tags = :tags, rating = :rating"
    _make_room(db, image_id, paths.file_text(path))
    db.execute(f"UPDATE images SET {sets} WHERE id = :id", update)
    db.commit()
    return path, registered
