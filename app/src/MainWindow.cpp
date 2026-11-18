// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "MainWindow.h"
#include "MasonryView.h"
#include "Ranker.h"

#include <QAction>
#include <QDesktopServices>
#include <QDockWidget>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProcess>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace {

constexpr int kSimilarCount = 60;

} // namespace

MainWindow::MainWindow(const QString &databasePath, QWidget *parent)
    : QMainWindow(parent),
      m_databasePath(databasePath),
      m_board(new MasonryView(this)),
      m_title(new QLabel(this)),
      m_backButton(new QToolButton(this)),
      m_log(new QPlainTextEdit(this))
{
    setWindowTitle(QStringLiteral("pinfeed"));
    resize(1280, 860);

    auto *toolbar = addToolBar(tr("Widok"));
    toolbar->setObjectName(QStringLiteral("mainToolbar"));
    toolbar->setMovable(false);
    m_backButton->setText(tr("← Wstecz"));
    m_backButton->setEnabled(false);
    connect(m_backButton, &QToolButton::clicked, this, &MainWindow::goBack);
    toolbar->addWidget(m_backButton);
    toolbar->addSeparator();
    toolbar->addAction(tr("Dla ciebie"), this, &MainWindow::showFeed);
    toolbar->addAction(tr("Biblioteka"), this, &MainWindow::showLibrary);
    toolbar->addAction(tr("Polubione"), this, &MainWindow::showLiked);
    toolbar->addSeparator();
    toolbar->addAction(tr("Pobierz nowe"), this, [this]() {
        runPython({QStringLiteral("fetch"), QStringLiteral("embed"), QStringLiteral("train")});
    })->setToolTip(tr("Szuka na Danbooru po twoich najbardziej charakterystycznych tagach, "
                      "liczy wektory nowych obrazów i uczy model od nowa"));
    toolbar->addAction(tr("Ucz ponownie"), this, [this]() { runPython({QStringLiteral("train")}); })
        ->setToolTip(tr("Uczy model gustu na tym, co masz, polubiłeś i odrzuciłeś"));
    toolbar->addAction(tr("Odśwież"), this, &MainWindow::reload);

    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 8, 0, 0);
    QFont titleFont = m_title->font();
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.4);
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    m_title->setContentsMargins(14, 0, 14, 0);
    layout->addWidget(m_title);
    layout->addWidget(m_board, 1);
    setCentralWidget(central);

    auto *logDock = new QDockWidget(tr("Log ML"), this);
    logDock->setObjectName(QStringLiteral("mlLogDock"));
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    logDock->setWidget(m_log);
    addDockWidget(Qt::BottomDockWidgetArea, logDock);
    logDock->hide();
    toolbar->addSeparator();
    toolbar->addAction(logDock->toggleViewAction());

    connect(m_board, &MasonryView::pinActivated, this, &MainWindow::showSimilar);
    connect(m_board, &MasonryView::pinMenuRequested, this, &MainWindow::openMenu);

    if (!m_store.open(databasePath)) {
        statusBar()->showMessage(tr("Nie można otworzyć bazy %1: %2").arg(databasePath, m_store.lastError()));
        return;
    }
    m_blacklist = Ranker::blairqtBlacklist(QStringLiteral("Danbooru"));
    showFeed();
}

QString MainWindow::describe(const Pin &pin) const
{
    const QString source = pin.postId.isEmpty() ? QFileInfo(pin.localPath).fileName()
                                                : pin.source + QStringLiteral(" #") + pin.postId;
    return source;
}

void MainWindow::display(const View &view, bool remember)
{
    if (remember && (m_view.mode != view.mode || m_view.pin != view.pin))
        m_history.append(m_view);
    m_view = view;
    m_backButton->setEnabled(!m_history.isEmpty());

    const QVector<Pin> &pins = m_store.pins();
    QVector<int> items;
    QString empty;
    switch (view.mode) {
    case Mode::Feed: {
        Ranker::FeedInput input;
        input.pins = &pins;
        input.vectors = &m_store.vectors();
        input.taste = &m_store.taste();
        input.interests = &m_store.interests();
        input.blacklist = m_blacklist;
        const QVector<Ranker::FeedItem> feed = Ranker::feed(input);
        for (const Ranker::FeedItem &item : feed)
            items.append(item.pin);
        m_title->setText(tr("Dla ciebie"));
        empty = tr("Nie ma jeszcze nic do pokazania.\n\n"
                   "Kliknij „Pobierz nowe”, żeby znaleźć obrazy podobne do twojej biblioteki.");
        statusBar()->showMessage(m_store.taste().isValid()
            ? tr("%1 propozycji; model gustu i %2 zainteresowań").arg(items.size()).arg(m_store.interests().rows())
            : tr("%1 propozycji; model gustu jeszcze nie wytrenowany").arg(items.size()));
        break;
    }
    case Mode::Library:
        for (int i = 0; i < pins.size(); ++i) {
            if (pins.at(i).isLibrary())
                items.append(i);
        }
        m_title->setText(tr("Biblioteka"));
        empty = tr("Biblioteka jest pusta. Zaimportuj ją: python3 -m pinfeed_ml import-library");
        statusBar()->showMessage(tr("%1 obrazów").arg(items.size()));
        break;
    case Mode::Liked:
        for (int i = 0; i < pins.size(); ++i) {
            if (pins.at(i).verdict > 0)
                items.append(i);
        }
        m_title->setText(tr("Polubione"));
        empty = tr("Nic jeszcze nie polubiłeś. Prawy klik na obrazie → „Lubię to”.");
        statusBar()->showMessage(tr("%1 polubionych").arg(items.size()));
        break;
    case Mode::Similar: {
        const Pin &pin = pins.at(view.pin);
        items.append(view.pin);
        const QVector<int> rows = Ranker::similar(m_store.vectors(), pin.vectorRow, kSimilarCount);
        for (const int row : rows) {
            const int index = m_store.pinOfRow(row);
            if (index >= 0 && pins.at(index).verdict >= 0 && !Ranker::isBlacklisted(pins.at(index), m_blacklist))
                items.append(index);
        }
        m_title->setText(tr("Podobne do: %1").arg(describe(pin)));
        statusBar()->showMessage(tr("Pierwszy jest kliknięty obraz, dalej od najbardziej podobnych"));
        break;
    }
    }
    m_board->setItems(&pins, items, empty);
}

void MainWindow::showFeed() { display({Mode::Feed, -1}, true); }
void MainWindow::showLibrary() { display({Mode::Library, -1}, true); }
void MainWindow::showLiked() { display({Mode::Liked, -1}, true); }

void MainWindow::showSimilar(int pinIndex)
{
    if (pinIndex < 0 || pinIndex >= m_store.pins().size())
        return;
    if (m_store.pins().at(pinIndex).vectorRow < 0) {
        statusBar()->showMessage(tr("Ten obraz nie ma jeszcze wektora - uruchom „Ucz ponownie” po embed."));
        return;
    }
    display({Mode::Similar, pinIndex}, true);
}

void MainWindow::goBack()
{
    if (m_history.isEmpty())
        return;
    const View previous = m_history.takeLast();
    display(previous, false);
}

void MainWindow::reload()
{
    // Pin indices change with the reload: the history would point elsewhere.
    m_store.reload();
    m_history.clear();
    m_blacklist = Ranker::blairqtBlacklist(QStringLiteral("Danbooru"));
    display({m_view.mode == Mode::Similar ? Mode::Feed : m_view.mode, -1}, false);
}

void MainWindow::judge(int pinIndex, int verdict)
{
    if (!m_store.setVerdict(pinIndex, verdict)) {
        statusBar()->showMessage(tr("Nie udało się zapisać: %1").arg(m_store.lastError()));
        return;
    }
    // "Not for me" leaves every view but the library; the rest just redraws.
    if (verdict < 0 && !m_store.pins().at(pinIndex).isLibrary())
        m_board->removePin(pinIndex);
    else if (verdict <= 0 && m_view.mode == Mode::Liked)
        m_board->removePin(pinIndex);
    else
        m_board->refreshPin(pinIndex);
    statusBar()->showMessage(verdict > 0 ? tr("Polubione. Model nauczy się tego przy „Ucz ponownie”.")
                             : verdict < 0 ? tr("Nie pokażę więcej. Model nauczy się tego przy „Ucz ponownie”.")
                                           : tr("Ocena cofnięta."));
}

void MainWindow::openMenu(int pinIndex, const QPoint &globalPos)
{
    const Pin pin = m_store.pins().at(pinIndex);
    QMenu menu(this);
    if (pin.verdict <= 0)
        menu.addAction(tr("Lubię to"), this, [this, pinIndex]() { judge(pinIndex, 1); });
    if (pin.verdict >= 0)
        menu.addAction(tr("Nie dla mnie"), this, [this, pinIndex]() { judge(pinIndex, -1); });
    if (pin.verdict != 0)
        menu.addAction(tr("Cofnij ocenę"), this, [this, pinIndex]() { judge(pinIndex, 0); });
    menu.addSeparator();
    menu.addAction(tr("Więcej takich"), this, [this, pinIndex]() { showSimilar(pinIndex); });
    if (!pin.postUrl.isEmpty()) {
        menu.addAction(tr("Otwórz post w przeglądarce"), this, [url = pin.postUrl]() {
            QDesktopServices::openUrl(QUrl(url));
        });
    }
    if (!pin.localPath.isEmpty()) {
        menu.addAction(tr("Otwórz plik"), this, [path = pin.localPath]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
    }
    if (!pin.tags.isEmpty()) {
        menu.addSeparator();
        QAction *tags = menu.addAction(pin.tags.left(120) + (pin.tags.size() > 120 ? QStringLiteral("…") : QString()));
        tags->setEnabled(false);
    }
    menu.exec(globalPos);
}

void MainWindow::runPython(const QStringList &commands)
{
    if (m_python) {
        statusBar()->showMessage(tr("Python jeszcze pracuje - poczekaj na koniec."));
        return;
    }
    m_pythonQueue = commands;
    if (QDockWidget *dock = findChild<QDockWidget *>(QStringLiteral("mlLogDock")))
        dock->show();
    runNextPython();
}

void MainWindow::runNextPython()
{
    if (m_pythonQueue.isEmpty()) {
        reload();
        statusBar()->showMessage(tr("Gotowe."));
        return;
    }
    const QString command = m_pythonQueue.takeFirst();
    m_python = new QProcess(this);
    m_python->setWorkingDirectory(QStringLiteral(PINFEED_ML_DIR));
    m_python->setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // The Python half writes into the database this window reads.
    env.insert(QStringLiteral("PINFEED_DB"), m_databasePath);
    env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    m_python->setProcessEnvironment(env);
    connect(m_python, &QProcess::readyRead, this, [this]() {
        m_log->appendPlainText(QString::fromUtf8(m_python->readAll()).trimmed());
    });
    connect(m_python, &QProcess::finished, this, [this, command](int code, QProcess::ExitStatus status) {
        m_python->deleteLater();
        m_python = nullptr;
        if (status != QProcess::NormalExit || code != 0) {
            m_pythonQueue.clear();
            statusBar()->showMessage(tr("„%1” nie powiodło się - szczegóły w logu ML.").arg(command));
            reload();
            return;
        }
        runNextPython();
    });
    m_log->appendPlainText(QStringLiteral("$ python3 -m pinfeed_ml ") + command);
    statusBar()->showMessage(tr("Python: %1...").arg(command));
    m_python->start(QStringLiteral("python3"), {QStringLiteral("-m"), QStringLiteral("pinfeed_ml"), command});
}
