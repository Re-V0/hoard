// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "Library.h"
#include "MainWindow.h"
#include "PinStore.h"

#include <QApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

namespace {

// English is in the source; other languages come as translations built
// into the binary. "" follows the system's languages, in order.
void installTranslations(QApplication &app, const QString &chosen)
{
    const QLocale locale = chosen.isEmpty() ? QLocale::system() : QLocale(chosen);
    auto *own = new QTranslator(&app);
    if (own->load(locale, QStringLiteral("hoard"), QStringLiteral("_"), QStringLiteral(":/i18n"))) {
        app.installTranslator(own);
        // Qt's own texts too: the buttons of message boxes and dialogs.
        auto *qt = new QTranslator(&app);
        if (qt->load(locale, QStringLiteral("qtbase"), QStringLiteral("_"),
                     QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
            app.installTranslator(qt);
    }
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    // No organisation: the data folder is ~/.local/share/hoard, the same
    // one the Python half uses.
    QCoreApplication::setApplicationName(QStringLiteral("hoard"));
    QCoreApplication::setApplicationVersion(QStringLiteral(HOARD_VERSION));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("HOARD"));
    // The app ID, so the desktop shell finds the .desktop file and the icon.
    QGuiApplication::setDesktopFileName(QString::fromLatin1(Library::kAppId));
    installTranslations(app, Library::language());

    MainWindow window(PinStore::defaultPath());
    window.show();
    return app.exec();
}
