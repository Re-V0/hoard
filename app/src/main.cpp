// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "MainWindow.h"
#include "PinStore.h"

#include <QApplication>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    // No organisation: the data folder is ~/.local/share/pinfeed, the same
    // one the Python half uses.
    QCoreApplication::setApplicationName(QStringLiteral("pinfeed"));
    QCoreApplication::setApplicationVersion(QStringLiteral(PINFEED_VERSION));

    MainWindow window(PinStore::defaultPath());
    window.show();
    return app.exec();
}
