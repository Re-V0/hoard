# Goals

What HOARD is meant to do next. Nothing here has a date.

## A Windows port

Under way: a portable zip, built and checked by the `windows` job in
`.github/workflows/build.yml`. Done so far:

- **Python.** The window looks for `py -3` first on Windows (python.org's
  launcher), then `python` and `python3`; `HOARD_PYTHON` names another.
  Python speaks UTF-8 to the window (`PYTHONUTF8`).
- **B.LAIR_QT's settings** come from the registry there
  (`HKCU\Software\blairqt\blairqt`), in the window and in Python
  (`winreg`), and its files from `%APPDATA%\blairqt\blairqt`.
- **Paths.** The window tells Python every folder it uses; Python's own
  defaults are AppData's. Paths are stored in one form, so a picture
  written with "/" (Qt, B.LAIR_QT) and with "\" (Python) is one picture,
  and compared without case.
- **The zip**: hoard.exe with its icon, `ml\`, Qt (windeployqt), the
  Visual C++ runtime's installer and the licenses. The workflow unpacks
  it, runs the Python half from it and starts hoard.exe with the Qt
  installation hidden.

Still to do:

- Python is not in the zip: the user installs it and `numpy pillow`.
  An embeddable Python inside would spare that.
- Built and tested on Linux only so far: the `windows` job has not run
  yet, and no real Windows desktop has started it.
- A code-signing certificate for hoard.exe is a separate, later question.
