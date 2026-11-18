// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "Library.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QSettings>
#include <QStandardPaths>

namespace Library {

namespace {

const QString kFolderKey = QStringLiteral("library/folder");
const QString kSaveFolderKey = QStringLiteral("library/saveFolder");
const QString kLanguageKey = QStringLiteral("language");

void store(const QString &key, const QString &value)
{
    QDir().mkpath(QFileInfo(settingsPath()).absolutePath());
    QSettings s(settingsPath(), QSettings::IniFormat);
    if (value.isEmpty())
        s.remove(key);
    else
        s.setValue(key, value);
    s.sync();
}

QSettings settings()
{
    return QSettings(settingsPath(), QSettings::IniFormat);
}

} // namespace

QString blairqtDatabase()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/blairqt/blairqt/library.sqlite3");
}

QString settingsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/hoard/hoard.conf");
}

QString cacheDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/hoard");
}

QString modelFile()
{
    return cacheDirectory() + QStringLiteral("/models/ViT-B-32.pt");
}

QString mlDirectory()
{
    const QString override = qEnvironmentVariable("HOARD_ML_DIR");
    if (!override.isEmpty())
        return override;
    // Installed: <prefix>/bin/hoard and <prefix>/share/hoard/ml.
    const QString installed = QDir(QCoreApplication::applicationDirPath())
                                  .absoluteFilePath(QStringLiteral("../share/hoard/ml"));
    if (QFileInfo(installed + QStringLiteral("/hoard_ml/__main__.py")).isFile())
        return QDir::cleanPath(installed);
    return QStringLiteral(HOARD_ML_DIR);
}

QStringList Source::importCommand() const
{
    switch (kind) {
    case Kind::Blairqt:
        return {QStringLiteral("import-library"), QStringLiteral("--blairqt"), path};
    case Kind::Folder:
        return {QStringLiteral("import-library"), QStringLiteral("--folder"), path};
    case Kind::Missing:
        break;
    }
    return {};
}

QString Source::describe() const
{
    switch (kind) {
    case Kind::Blairqt:
        return QObject::tr("B.LAIR_QT's library");
    case Kind::Folder:
        return QObject::tr("the folder %1").arg(QDir::toNativeSeparators(path));
    case Kind::Missing:
        break;
    }
    return QObject::tr("no library");
}

Source source()
{
    const QString folder = settings().value(kFolderKey).toString();
    if (!folder.isEmpty())
        return {Source::Kind::Folder, folder};
    const QString blairqt = blairqtDatabase();
    if (QFileInfo(blairqt).isFile())
        return {Source::Kind::Blairqt, blairqt};
    return {};
}

void setFolder(const QString &folder)
{
    store(kFolderKey, folder.isEmpty() ? QString() : QDir::cleanPath(folder));
}

QString blairqtSettings()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/blairqt/blairqt.conf");
}

QString blairqtDownloadFolder()
{
    // Read-only use of QSettings: it writes back only what was changed.
    const QSettings blairqt(blairqtSettings(), QSettings::IniFormat);
    QString folder = blairqt.value(QStringLiteral("downloadDir")).toString();
    if (folder.startsWith(QLatin1String("~/")))
        folder = QDir::homePath() + folder.mid(1);
    if (folder.isEmpty())
        folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + QStringLiteral("/blairqt");
    return QDir::cleanPath(folder);
}

QString saveFolder()
{
    const QString chosen = settings().value(kSaveFolderKey).toString();
    if (!chosen.isEmpty())
        return chosen;
    if (QFileInfo(blairqtDatabase()).isFile())
        return blairqtDownloadFolder();
    const Source library = source();
    if (library.kind == Source::Kind::Folder)
        return library.path;
    return QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + QStringLiteral("/HOARD");
}

void setSaveFolder(const QString &folder)
{
    store(kSaveFolderKey, folder.isEmpty() ? QString() : QDir::cleanPath(folder));
}

bool hasOwnSaveFolder()
{
    return !settings().value(kSaveFolderKey).toString().isEmpty();
}

QStringList saveCommand(qint64 imageId)
{
    QStringList command{QStringLiteral("save"), QString::number(imageId), QStringLiteral("--folder"), saveFolder()};
    if (QFileInfo(blairqtDatabase()).isFile())
        command << QStringLiteral("--blairqt") << blairqtDatabase();
    else
        command << QStringLiteral("--no-blairqt");
    return command;
}

QString language()
{
    return settings().value(kLanguageKey).toString();
}

void setLanguage(const QString &code)
{
    store(kLanguageKey, code);
}

} // namespace Library
