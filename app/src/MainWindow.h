// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "PinStore.h"

#include <QMainWindow>
#include <QSet>
#include <QStringList>
#include <QVector>

class QLabel;
class QPlainTextEdit;
class QProcess;
class QToolButton;
class MasonryView;

// The window: the board, what it shows ("for you", the library, the liked
// ones, "more like this"), and the buttons that run the Python half.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QString &databasePath, QWidget *parent = nullptr);

    // What the board shows; for the tests.
    enum class Mode { Feed, Library, Liked, Similar };
    Mode mode() const { return m_view.mode; }
    MasonryView *board() const { return m_board; }
    PinStore &store() { return m_store; }

public slots:
    void showFeed();
    void showLibrary();
    void showLiked();
    void showSimilar(int pinIndex);
    void goBack();
    void reload();
    // Runs one or more commands of `python3 -m pinfeed_ml` in a row.
    void runPython(const QStringList &commands);

private:
    struct View {
        Mode mode = Mode::Feed;
        int pin = -1; // for Similar
    };

    void display(const View &view, bool remember);
    void openMenu(int pinIndex, const QPoint &globalPos);
    void judge(int pinIndex, int verdict);
    void runNextPython();
    QString describe(const Pin &pin) const;

    PinStore m_store;
    QString m_databasePath;
    MasonryView *m_board;
    QLabel *m_title;
    QToolButton *m_backButton;
    QPlainTextEdit *m_log;
    View m_view;
    QVector<View> m_history;
    QSet<QString> m_blacklist;
    QProcess *m_python = nullptr;
    QStringList m_pythonQueue;
};
