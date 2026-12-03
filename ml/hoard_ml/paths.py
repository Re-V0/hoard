# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Where things live. The window passes every place it uses (HOARD_DB,
HOARD_CACHE, HOARD_CONFIG, HOARD_BLAIRQT), so both halves agree; the
defaults below are for running it by hand, and are where the window's Qt
would put them: XDG folders on Linux, AppData on Windows. The tests set
HOARD_DB and HOARD_CACHE, so they never touch the real database."""

import ntpath
import os
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCHEMA = REPO_ROOT / "schema.sql"
# The sites B.LAIR_QT knows out of the box; the same file as its own.
BUILTIN_SOURCES = REPO_ROOT / "sources.json"


def windows() -> bool:
    return os.name == "nt"


def _xdg(name: str, fallback: str) -> Path:
    value = os.environ.get(name)
    return Path(value) if value else Path.home() / fallback


def _appdata(name: str, fallback: str) -> Path:
    """%APPDATA% (Roaming) or %LOCALAPPDATA% (Local)."""
    value = os.environ.get(name)
    return Path(value) if value else Path.home() / "AppData" / fallback


def database_path() -> Path:
    if os.environ.get("HOARD_DB"):
        return Path(os.environ["HOARD_DB"])
    if windows():
        return _appdata("APPDATA", "Roaming") / "hoard" / "hoard.sqlite3"
    return _xdg("XDG_DATA_HOME", ".local/share") / "hoard" / "hoard.sqlite3"


def cache_dir() -> Path:
    if os.environ.get("HOARD_CACHE"):
        return Path(os.environ["HOARD_CACHE"])
    if windows():
        return _appdata("LOCALAPPDATA", "Local") / "cache" / "hoard"
    return _xdg("XDG_CACHE_HOME", ".cache") / "hoard"


def config_dir() -> Path:
    """HOARD's own settings and sites."""
    if os.environ.get("HOARD_CONFIG"):
        return Path(os.environ["HOARD_CONFIG"])
    if windows():
        return _appdata("LOCALAPPDATA", "Local") / "hoard"
    return _xdg("XDG_CONFIG_HOME", ".config") / "hoard"


def file_text(path) -> str:
    """A file's path as HOARD stores it. On Windows in one form, with "\\"
    as Python writes it: B.LAIR_QT's (Qt's) have "/", and the same picture
    would be two. Elsewhere as it is: rows stored before stay found."""
    text = str(path)
    return ntpath.normpath(text) if windows() else text


def real_file_text(path) -> str:
    """file_text() of where a path leads: links followed and, on Windows,
    short names ("RUNNER~1") written out. A picture found in a folder and
    the same picture named by B.LAIR_QT another way are then one."""
    try:
        path = Path(path).resolve()
    except (OSError, RuntimeError):  # a loop of links: kept as it is named
        pass
    return file_text(path)


def qt_text(path) -> str:
    """A file's path as B.LAIR_QT stores it: on Windows with "/", as Qt
    writes it."""
    text = str(path)
    return ntpath.normpath(text).replace("\\", "/") if windows() else text


def read_only(path: Path) -> str:
    """An SQLite address of a database to read: a folder's name may hold
    the characters (?, #, %) an address gives a meaning."""
    return Path(path).absolute().as_uri() + "?mode=ro"


def model_dir() -> Path:
    return cache_dir() / "models"


def thumb_dir() -> Path:
    return cache_dir() / "thumbs"


def _blairqt_base(variable: str, fallback: str, flatpak_part: str) -> Path:
    """Where B.LAIR_QT keeps its data or settings: from inside HOARD's
    Flatpak the host's folder (HOST_XDG_*), else this system's, else
    B.LAIR_QT's own Flatpak's - the first holding a "blairqt" folder."""
    candidates = []
    if os.environ.get(f"HOST_{variable}"):
        candidates.append(Path(os.environ[f"HOST_{variable}"]))
    candidates += [_xdg(variable, fallback), Path.home() / ".var/app/io.gitlab.re_v0.blairqt" / flatpak_part]
    for base in candidates:
        if (base / "blairqt").is_dir():
            return base
    return candidates[0]


def blairqt_data() -> Path:
    """B.LAIR_QT's data folder: its library, theme and sites. On Windows
    its AppDataLocation, %APPDATA%\\blairqt\\blairqt."""
    if os.environ.get("HOARD_BLAIRQT"):
        return Path(os.environ["HOARD_BLAIRQT"])
    if windows():
        return _appdata("APPDATA", "Roaming") / "blairqt" / "blairqt"
    return _blairqt_base("XDG_DATA_HOME", ".local/share", "data") / "blairqt" / "blairqt"


# B.LAIR_QT's files. Only saving.py writes - to the library, as B.LAIR_QT does.
def blairqt_library() -> Path:
    return blairqt_data() / "library.sqlite3"


def blairqt_settings() -> Path | None:
    """Its settings file; None on Windows, where B.LAIR_QT keeps them in
    the registry (library.blairqt_blacklist reads them there)."""
    if windows():
        return None
    return _blairqt_base("XDG_CONFIG_HOME", ".config", "config") / "blairqt" / "blairqt.conf"


def blairqt_custom_sources() -> Path:
    return blairqt_data() / "custom_sources.json"


def custom_sources() -> Path:
    """HOARD's own sites, in B.LAIR_QT's format."""
    return config_dir() / "custom_sources.json"


def originals_dir() -> Path:
    """Originals fetched to be copied; "save" moves them instead of
    downloading again."""
    return cache_dir() / "originals"
