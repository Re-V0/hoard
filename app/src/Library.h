// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>
#include <QStringList>

// Where HOARD's pictures come from and where its other files live. By
// default the library is B.LAIR_QT's; without B.LAIR_QT the user points to
// a folder, and that choice is kept in HOARD's settings.
namespace Library {

inline constexpr char kAppId[] = "io.gitlab.re_v0.Hoard";

// B.LAIR_QT's library database, where B.LAIR_QT keeps it. Only read.
QString blairqtDatabase();
// HOARD's own settings: ~/.config/hoard/hoard.conf.
QString settingsPath();
// The CLIP weights the Python half downloads.
QString cacheDirectory();
QString modelFile();
// The Python package: next to an installed binary, else the source tree.
QString mlDirectory();

struct Source {
    enum class Kind { Missing, Blairqt, Folder };
    Kind kind = Kind::Missing;
    QString path;

    // The arguments of `python3 -m hoard_ml` that import it.
    QStringList importCommand() const;
    QString describe() const;
};

// The folder the user chose; else B.LAIR_QT's library, if it is there.
Source source();
// An empty folder goes back to B.LAIR_QT's library.
void setFolder(const QString &folder);

// Where "Save to the library" puts originals: the folder the user chose for
// it; else B.LAIR_QT's download folder, while B.LAIR_QT is there; else the
// library folder; else ~/Pictures/HOARD. Saved pictures go into B.LAIR_QT's
// library whichever folder they are in.
QString saveFolder();
void setSaveFolder(const QString &folder);
bool hasOwnSaveFolder();
// B.LAIR_QT's download folder, from its settings (only read).
QString blairqtDownloadFolder();
QString blairqtSettings();
// The arguments of `python3 -m hoard_ml save` for a picture.
QStringList saveCommand(qint64 imageId);

// The language of the interface: "" follows the system, else "en" or "pl".
QString language();
void setLanguage(const QString &code);

} // namespace Library
