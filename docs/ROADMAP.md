# Goals

What HOARD is meant to do next. Nothing here has a date.

## A Windows port

HOARD runs on Linux only: Arch, Debian, Ubuntu and Fedora packages.
B.LAIR_QT already runs on Windows, so its users there have no HOARD. A
port, released as a zip like B.LAIR_QT's `windows-x64.zip`, needs:

- **Python.** The window starts `python3` in three places
  (`Library.cpp`, `MainWindow.cpp` twice). On Windows that name is
  usually missing, or is the Microsoft Store stub, which opens the Store
  instead of running anything. Look for `py -3` first, as B.LAIR_QT's
  plugins do (`BLAIRQT_PYTHON` there; `HOARD_PYTHON` here), and say
  clearly when no Python 3 is found. Bundling an embeddable Python with
  numpy and Pillow would spare the user installing one.
- **B.LAIR_QT's settings.** B.LAIR_QT keeps them through QSettings'
  native format, which on Windows is the registry
  (`HKCU\Software\blairqt\blairqt`), not a `blairqt.conf`. HOARD reads its
  blacklist, language and download folder from that file: in the window
  (`Ranker::loadBlacklist`, `Library::blairqtSetting`) and in Python
  (`library.blairqt_blacklist`). Both need to read the registry there.
  Python can do it with `winreg`, or the window can pass the lists on.
- **Paths in Python.** `paths.py` falls back to XDG folders
  (`~/.local/share`, `~/.cache`, `~/.config`), which are wrong on Windows.
  The window passes `HOARD_DB` and `HOARD_CACHE`, but not B.LAIR_QT's
  library, sites or HOARD's own `custom_sources.json`. Use `%APPDATA%` and
  `%LOCALAPPDATA%` the way QStandardPaths does, or have the window pass
  every path.
- **Paths in the database.** Library files are compared as text in
  places (`library.under`, `local_path` lookups). Windows paths need
  their separators and case evened out, or one picture becomes two.
- **Building it.** A `windows` job in `.github/workflows/build.yml`,
  using MSVC and Qt 6.8 as B.LAIR_QT's does, with `windeployqt` and the
  `ml/` package next to `hoard.exe`. Its tests run offscreen.
- **Signing.** The zip gets a `.sig` like the other packages. A
  code-signing certificate for the `.exe` is a separate, later question.

The CLIP add-on stays optional there too: PyTorch on Windows is a large
`pip install torch`, and HOARD works on tags without it.
