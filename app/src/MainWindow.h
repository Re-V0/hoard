// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "MasonryView.h"
#include "PinStore.h"

#include <QList>
#include <QMainWindow>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <functional>

class QLabel;
class QPlainTextEdit;
class QProcess;
class QTimer;
class QToolButton;

// The window of HOARD: the board, what it shows ("for you", the library,
// the liked ones, "more like this"), and the buttons that run the Python half.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QString &databasePath, QWidget *parent = nullptr);

    // What the board shows; for the tests.
    enum class Mode { Feed, Library, Liked, Similar };
    Mode mode() const { return m_view.mode; }
    MasonryView *board() const { return m_board; }
    PinStore &store() { return m_store; }

    // What it takes to bring the board up to date: the library's import,
    // with fetchCandidates new pictures from Danbooru, then vectors and
    // training. Asks for a folder when there is no B.LAIR_QT library, and
    // before downloading CLIP; empty when the user said no.
    QList<QStringList> plan(bool fetchCandidates);
    // The questions plan() asks, replaceable for the tests.
    std::function<QString()> askForFolder;
    std::function<bool()> askToDownloadModel;
    // Commands are handed here instead of to Python when set; for the tests.
    std::function<void(const QList<QStringList> &)> pythonHook;

    // What a card's buttons and keys do.
    void act(int pinIndex, MasonryView::CardAction action);
    // Takes back the last "not for me", if it is recent.
    void undo();
    // The picture on the clipboard: its pixels, its file and its address.
    void copyPicture(int pinIndex);

public slots:
    void showFeed();
    void showLibrary();
    void showLiked();
    void showSimilar(int pinIndex);
    void goBack();
    // Reads the database again; keepPlace keeps the board where it was.
    void reload(bool keepPlace = true);
    // Runs commands of `python3 -m hoard_ml` in a row, each one its
    // arguments; while others run, they wait their turn.
    void runPython(const QList<QStringList> &commands, bool showLog = true);
    void synchronize();
    void chooseLibraryFolder();
    void useBlairqtLibrary();
    void chooseSaveFolder();
    void showAbout();

private:
    struct View {
        Mode mode = Mode::Feed;
        int pin = -1; // for Similar
    };

    void display(const View &view, bool remember);
    void openMenu(int pinIndex, const QPoint &globalPos);
    void judge(int pinIndex, int verdict);
    void save(int pinIndex);
    void runNextPython();
    void firstStart();
    void offerUndo(const QString &message);
    void chooseLanguage(const QString &code);
    QString describe(const Pin &pin) const;

    PinStore m_store;
    QString m_databasePath;
    MasonryView *m_board;
    QLabel *m_title;
    QToolButton *m_backButton;
    QToolButton *m_undoButton;
    QTimer *m_undoTimer;
    QPlainTextEdit *m_log;
    View m_view;
    QVector<View> m_history;
    QSet<QString> m_blacklist;
    QProcess *m_python = nullptr;
    QList<QStringList> m_pythonQueue;
    // The last "not for me": the picture's id and what it was before.
    qint64 m_undoId = 0;
    int m_undoVerdict = 0;
};
