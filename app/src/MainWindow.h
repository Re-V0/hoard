// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "Library.h"
#include "MasonryView.h"
#include "PinStore.h"
#include "Ranker.h"

#include <QHash>

#include <QList>
#include <QMainWindow>
#include <QProcessEnvironment>
#include <QSet>
#include <QStringList>
#include <QVector>
#include <QStringDecoder>

#include <functional>

class QAction;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QCheckBox;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;
class QToolButton;

// The window of HOARD: the board, a page at a time, what it shows ("for
// you", the library, the liked ones, "more like this"), and the buttons
// that run the Python half.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QString &databasePath, QWidget *parent = nullptr);
    // Stops what Python is doing for this window first: a QProcess deleted
    // while running finishes - and would run the next job - in the middle
    // of the window's destruction.
    ~MainWindow() override;

    // What the board shows; for the tests.
    enum class Mode { Feed, Library, Liked, Similar, Search, Tag };
    Mode mode() const { return m_view.mode; }
    int page() const { return m_view.page; }
    int pageCount() const;
    // Every picture of the view, on all its pages (indices into the store).
    const QVector<int> &allItems() const { return m_allItems; }
    MasonryView *board() const { return m_board; }
    PinStore &store() { return m_store; }
    static constexpr int kPageSize = 50;

    // What it takes to bring the board up to date: the library's import,
    // with fetchCandidates new pictures from the chosen sites, then vectors
    // and training. Asks for a folder when there is no library, and before
    // downloading CLIP; empty when the user said no.
    QList<QStringList> plan(bool fetchCandidates);
    // The questions plan() asks, replaceable for the tests.
    std::function<QString()> askForFolder;
    std::function<bool()> askToDownloadModel;
    std::function<bool()> askToDownloadVocabulary;
    // Asks for support; the tests answer instead.
    std::function<Library::SupportAnswer()> askForSupport;
    // At a start: asks for support when it is time (Library::countStartAndAskForSupport).
    void offerSupport();
    // Commands are handed here instead of to Python when set; for the tests.
    std::function<void(const QList<QStringList> &)> pythonHook;

    // What a card's buttons and keys do.
    void act(int pinIndex, MasonryView::CardAction action);
    // Takes back the last "not for me", if it is recent.
    void undo();
    // The picture on the clipboard in full size: the file, or the original
    // of a suggestion (fetched first).
    void copyPicture(int pinIndex);
    // Puts a file on the clipboard: its pixels, the file and the address.
    bool copyFile(const QString &path, const QString &address);

    // A command of the Python half and what to do with its output.
    struct Job {
        QStringList arguments;
        std::function<void(bool ok, const QString &output)> done;
    };
    void runJob(const Job &job);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    // The language was changed: the program opens a new window in it.
    void languageChanged();

public slots:
    void showFeed();
    void showLibrary();
    void showLiked();
    void showSimilar(int pinIndex);
    // The pictures that fit a description (in English) best. The first
    // time, CLIP's text half reads it; the vector is kept for the session.
    void searchByDescription(const QString &text);
    void showDescription(const QString &text, const std::vector<float> &vector);
    // The pictures with a tag (their own or guessed), the best liked first.
    void showTag(const QString &tag);
    void goBack();
    void nextPage();
    void previousPage();
    void showPage(int page);
    // The next page of the view, under what is on the board. The endless
    // board does it by itself near its end; "Load more" and autoscroll do it
    // on pages too, as B.LAIR_QT's do.
    void loadMore();
    // Works out the view again; newDraw - Refresh - also draws the feed's
    // exploration anew.
    void refresh(bool newDraw = false);
    // Reads the database again and keeps the board as it is: the same
    // pictures in the same places, less those that are gone.
    void reload();
    // Runs commands of `python3 -m hoard_ml` in a row, each one its
    // arguments; while others run, they wait their turn. The view is worked
    // out again when they are done.
    void runPython(const QList<QStringList> &commands, bool showLog = true);
    void synchronize();
    void editLibrary();
    void editSites();
    void editBlacklist();
    void editClip();
    void chooseSaveFolder();
    void showAbout();

private:
    struct View {
        Mode mode = Mode::Feed;
        int pin = -1; // for Similar: an index into the store...
        qint64 pinId = 0; // ...and the picture's id, which outlives a reload
        int page = 0; // pages: the page; endless: how many parts are loaded, less one
        QString query; // for Search: the description; for Tag: the tag
        quint32 seed = 0; // for Similar: its draw, kept for going back
    };

    void display(const View &view, bool remember);
    // After the store is read again: the views' pictures found by id. False
    // when the picture is gone.
    bool rebind(View &view) const;
    void rebindHistory();
    void updatePager();
    // Shows m_allItems[from, end) on the board.
    void showRange(int from, int end);
    // Pages are moved through one at a time only while nothing appends:
    // neither the endless board nor autoscroll.
    void updatePageControlsEnabled();
    void autoscrollTick();
    void showStatus();
    void openMenu(int pinIndex, const QPoint &globalPos);
    void judge(int pinIndex, int verdict);
    void save(int pinIndex);
    // Two lanes, each with its own process and queue: the long jobs (import,
    // fetch, embed, train) and the quick ones (save, an original, the
    // vocabulary), so that a save does not wait for a fetch of minutes.
    enum Lane { Long = 0, Quick = 1 };
    static Lane laneFor(const QStringList &arguments);
    bool pythonBusy() const;
    void runNext(int lane);
    // python3 is not there: the job and all behind it fail.
    void couldNotStart(int lane, const Job &job);
    // The pictures of the view by id; their indices change with a reload.
    QVector<qint64> itemIds() const;
    QProcessEnvironment pythonEnvironment() const;
    // Descriptions go to a Python process that stays: the model loads once.
    void describe(const QString &text);
    bool startDescriber();
    void readDescriber();
    void firstStart();
    void offerUndo(const QString &message);
    void chooseLanguage(const QString &code);
    void buildMenu(QToolButton *button);
    QString describe(const Pin &pin) const;

    PinStore m_store;
    QString m_databasePath;
    MasonryView *m_board;
    QLabel *m_title;
    QToolButton *m_backButton;
    QToolButton *m_undoButton;
    QTimer *m_undoTimer;
    QWidget *m_pager;
    // Under the board, as in B.LAIR_QT: ◀ Page [n] of N ▶, endless
    // scrolling, Load more; below them autoscroll and its speed.
    QPushButton *m_previousButton;
    QPushButton *m_nextButton;
    QPushButton *m_moreButton;
    QSpinBox *m_pageSpin;
    QLabel *m_pageCountLabel;
    QCheckBox *m_endlessCheck;
    QPushButton *m_loadMoreButton;
    QCheckBox *m_autoscrollCheck;
    QSlider *m_autoscrollSpeed;
    QTimer *m_autoscrollTimer;
    // The part of m_allItems on the board: [m_from, m_shown).
    int m_from = 0;
    int m_shown = 0;
    QPlainTextEdit *m_log;
    View m_view;
    QVector<View> m_history;
    QVector<int> m_allItems;
    QString m_emptyText;
    Ranker::Blacklist m_blacklist;
    QLineEdit *m_searchBox;
    QAction *m_searchAction = nullptr;
    // Descriptions read this session, by their text.
    QHash<QString, std::vector<float>> m_descriptions;
    struct PythonLane {
        QProcess *process = nullptr;
        QList<Job> queue;
        QString output;
        // Letters of more than one byte may come in two parts.
        QStringDecoder decoder{QStringDecoder::Utf8};
        // Whether what ran since the queue was last empty changes the view.
        bool refreshAfter = false;
    };
    PythonLane m_lanes[2];
    QProcess *m_describer = nullptr;
    QByteArray m_describerOutput;
    QStringList m_describing; // sent to it, in order, not answered yet


    // The feed's draw (its exploration): new at every Refresh, the same in
    // between, so that saving or liking does not shuffle the board.
    quint32 m_feedSeed;
    // A language chosen while Python worked: changed when it is done.
    bool m_languagePending = false;
    // The last "not for me": the picture's id and what it was before.
    qint64 m_undoId = 0;
    // Pictures being saved, so that pressing S twice saves once.
    QSet<qint64> m_saving;
    int m_undoVerdict = 0;
};
