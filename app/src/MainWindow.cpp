// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "MainWindow.h"
#include "Dialogs.h"
#include "Library.h"
#include "MasonryView.h"
#include "Ranker.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHash>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int kSimilarCount = 120;
constexpr int kSearchCount = 200;
constexpr int kExploreEvery = 5;
// Autoscroll moves the board every 40 ms, as in B.LAIR_QT.
constexpr int kAutoscrollIntervalMs = 40;
constexpr int kUndoMs = 8000;
constexpr int kTagsInMenu = 20;
constexpr int kRelatedInMenu = 8;

// Said before CLIP is downloaded and in "About": what the model is, whose
// it is and under which terms.
QString modelNotice()
{
    return MainWindow::tr(
        "<p>The likeness of pictures comes from <b>CLIP ViT-B/32</b> by OpenAI. CLIP's code and "
        "weights are under the MIT licence; HOARD does not contain them: it downloads the weights "
        "(338 MB) from OpenAI's server on first use and checks their SHA-256.</p>"
        "<p>According to its <a href=\"https://github.com/openai/CLIP/blob/main/model-card.md\">model "
        "card</a>, CLIP is a research model: OpenAI does not recommend deploying it in products, and "
        "rules out facial recognition and surveillance always. These are recommendations, not terms "
        "of the licence. It was tested mostly on photographs, not drawings, so it can be wrong. HOARD "
        "uses it only locally, to compare your pictures.</p>");
}

// Commands that leave the board's order alone.
bool keepsTheView(const QStringList &arguments)
{
    const QString command = arguments.value(0);
    return command == QLatin1String("save") || command == QLatin1String("original")
        || command == QLatin1String("describe") || command == QLatin1String("fetch-vocab");
}

} // namespace

MainWindow::MainWindow(const QString &databasePath, QWidget *parent)
    : QMainWindow(parent),
      m_databasePath(databasePath),
      m_board(new MasonryView(this)),
      m_title(new QLabel(this)),
      m_backButton(new QToolButton(this)),
      m_undoButton(new QToolButton(this)),
      m_undoTimer(new QTimer(this)),
      m_pager(new QWidget(this)),
      m_previousButton(new QPushButton(m_pager)),
      m_nextButton(new QPushButton(m_pager)),
      m_moreButton(new QPushButton(m_pager)),
      m_pageSpin(new QSpinBox(m_pager)),
      m_pageCountLabel(new QLabel(m_pager)),
      m_endlessCheck(new QCheckBox(m_pager)),
      m_loadMoreButton(new QPushButton(m_pager)),
      m_autoscrollCheck(new QCheckBox(m_pager)),
      m_autoscrollSpeed(new QSlider(Qt::Horizontal, m_pager)),
      m_autoscrollTimer(new QTimer(this)),
      m_log(new QPlainTextEdit(this)),
      m_searchBox(new QLineEdit(this)),
      m_feedSeed(QRandomGenerator::global()->generate())
{
    setWindowTitle(QStringLiteral("HOARD"));
    setWindowIcon(QIcon::fromTheme(QString::fromLatin1(Library::kAppId),
                                   QIcon(QStringLiteral(":/icons/io.github.re_v0.Hoard.svg"))));
    resize(1280, 860);

    auto *toolbar = addToolBar(tr("View"));
    toolbar->setObjectName(QStringLiteral("mainToolbar"));
    toolbar->setMovable(false);
    m_backButton->setText(tr("← Back"));
    m_backButton->setEnabled(false);
    m_backButton->setShortcut(QKeySequence::Back);
    connect(m_backButton, &QToolButton::clicked, this, &MainWindow::goBack);
    toolbar->addWidget(m_backButton);
    toolbar->addSeparator();
    toolbar->addAction(tr("For you"), this, &MainWindow::showFeed);
    toolbar->addAction(tr("Library"), this, &MainWindow::showLibrary);
    toolbar->addAction(tr("Liked"), this, &MainWindow::showLiked);
    toolbar->addSeparator();
    toolbar->addAction(tr("Find new"), this, [this]() {
        const QList<QStringList> commands = plan(true);
        if (!commands.isEmpty())
            runPython(commands);
    })->setToolTip(tr("Adds what is new in the library, searches the chosen sites for your most "
                      "typical tags, makes the vectors and trains the model again"));
    toolbar->addAction(tr("Learn again"), this, [this]() { runPython({{QStringLiteral("train")}}); })
        ->setToolTip(tr("Trains the taste model on what you keep, like and turn down"));
    QAction *refreshAction = toolbar->addAction(tr("Refresh"), this, [this]() { refresh(true); });
    refreshAction->setShortcut(QKeySequence::Refresh);
    refreshAction->setToolTip(tr("A new order of suggestions (F5)"));
    toolbar->addSeparator();
    m_searchBox->setObjectName(QStringLiteral("searchBox"));
    m_searchBox->setPlaceholderText(tr("Describe a picture…"));
    m_searchBox->setToolTip(tr("Finds the pictures that fit a description, among your library and the suggestions. "
                               "CLIP understands English best: “a girl reading in the rain”. (Ctrl+F)"));
    m_searchBox->setClearButtonEnabled(true);
    m_searchBox->setMinimumWidth(260);
    m_searchBox->setMaximumWidth(420);
    m_searchAction = toolbar->addWidget(m_searchBox);
    m_searchAction->setVisible(Library::clipEnabled());
    // Clicking into the box starts reading descriptions already.
    m_searchBox->installEventFilter(this);
    connect(m_searchBox, &QLineEdit::returnPressed, this, [this]() { searchByDescription(m_searchBox->text()); });
    auto *focusSearch = new QAction(this);
    focusSearch->setShortcut(QKeySequence::Find);
    connect(focusSearch, &QAction::triggered, m_searchBox, [this]() {
        m_searchBox->setFocus();
        m_searchBox->selectAll();
    });
    addAction(focusSearch);

    // The board, and under it the pages.
    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 8, 0, 0);
    QFont titleFont = m_title->font();
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.4);
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    // Descriptions, tags and sites' names are shown as they are.
    m_title->setTextFormat(Qt::PlainText);
    m_title->setContentsMargins(14, 0, 14, 0);
    layout->addWidget(m_title);
    layout->addWidget(m_board, 1);
    // The same controls as under B.LAIR_QT's gallery.
    auto *pagerLayout = new QVBoxLayout(m_pager);
    pagerLayout->setContentsMargins(14, 4, 14, 6);
    pagerLayout->setSpacing(4);
    m_pager->setObjectName(QStringLiteral("pager"));
    auto *pagesRow = new QHBoxLayout();
    m_previousButton->setObjectName(QStringLiteral("previousPage"));
    m_previousButton->setText(tr("◀ Previous"));
    m_previousButton->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageUp));
    m_nextButton->setObjectName(QStringLiteral("nextPage"));
    m_nextButton->setText(tr("Next ▶"));
    m_nextButton->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageDown));
    m_pageSpin->setObjectName(QStringLiteral("pageSpin"));
    m_pageSpin->setRange(1, 1);
    // A typed number counts when Enter is pressed or the box is left, not
    // at every digit.
    m_pageSpin->setKeyboardTracking(false);
    m_endlessCheck->setObjectName(QStringLiteral("endlessCheck"));
    m_endlessCheck->setText(tr("Endless scrolling"));
    m_endlessCheck->setToolTip(tr("One long board that grows while scrolling, instead of pages"));
    m_loadMoreButton->setObjectName(QStringLiteral("loadMore"));
    m_loadMoreButton->setText(tr("Load more"));
    m_loadMoreButton->setToolTip(tr("The next page under the ones on the board"));
    pagesRow->addWidget(m_previousButton);
    pagesRow->addWidget(new QLabel(tr("Page:"), m_pager));
    pagesRow->addWidget(m_pageSpin);
    pagesRow->addWidget(m_pageCountLabel);
    pagesRow->addWidget(m_nextButton);
    pagesRow->addSpacing(16);
    pagesRow->addWidget(m_endlessCheck);
    pagesRow->addStretch(1);
    pagesRow->addWidget(m_moreButton);
    pagesRow->addWidget(m_loadMoreButton);
    pagerLayout->addLayout(pagesRow);

    auto *autoscrollRow = new QHBoxLayout();
    m_autoscrollCheck->setObjectName(QStringLiteral("autoscrollCheck"));
    m_autoscrollCheck->setText(tr("Autoscroll"));
    m_autoscrollCheck->setToolTip(tr("Scrolls the board by itself and loads the next page at its end"));
    m_autoscrollSpeed->setObjectName(QStringLiteral("autoscrollSpeed"));
    m_autoscrollSpeed->setRange(1, 30);
    m_autoscrollSpeed->setValue(6);
    m_autoscrollSpeed->setFixedWidth(140);
    autoscrollRow->addWidget(m_autoscrollCheck);
    autoscrollRow->addWidget(new QLabel(tr("Speed:"), m_pager));
    autoscrollRow->addWidget(m_autoscrollSpeed);
    autoscrollRow->addStretch(1);
    pagerLayout->addLayout(autoscrollRow);

    m_autoscrollTimer->setInterval(kAutoscrollIntervalMs);
    connect(m_autoscrollTimer, &QTimer::timeout, this, &MainWindow::autoscrollTick);
    connect(m_previousButton, &QPushButton::clicked, this, &MainWindow::previousPage);
    connect(m_nextButton, &QPushButton::clicked, this, &MainWindow::nextPage);
    connect(m_pageSpin, &QSpinBox::valueChanged, this, [this](int value) {
        if (value - 1 != m_view.page)
            showPage(value - 1);
    });
    connect(m_endlessCheck, &QCheckBox::toggled, this, [this](bool on) {
        Library::setEndlessBoard(on);
        showPage(0);
    });
    connect(m_loadMoreButton, &QPushButton::clicked, this, &MainWindow::loadMore);
    connect(m_autoscrollCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (on)
            m_autoscrollTimer->start();
        else
            m_autoscrollTimer->stop();
        updatePageControlsEnabled();
    });
    connect(m_moreButton, &QPushButton::clicked, this, [this]() {
        if (m_view.mode != Mode::Feed && Library::suggestFrom().isEmpty()) {
            statusBar()->showMessage(tr("No site chosen: “Find new” only reads the library."));
            return;
        }
        if (m_view.mode == Mode::Search) {
            // The tags closest to the description, searched on the sites.
            if (!QFileInfo(Library::vocabFile()).isFile())
                return;
            runPython({Library::describedFetchCommand(m_view.query), {QStringLiteral("embed")},
                       {QStringLiteral("mark-copies")}});
            return;
        }
        if (m_view.mode == Mode::Tag) {
            runPython({Library::tagFetchCommand(m_view.query), {QStringLiteral("embed")},
                       {QStringLiteral("mark-copies")}});
            return;
        }
        const QList<QStringList> commands = plan(true);
        if (!commands.isEmpty())
            runPython(commands);
    });
    layout->addWidget(m_pager);
    setCentralWidget(central);

    auto *logDock = new QDockWidget(tr("ML log"), this);
    logDock->setObjectName(QStringLiteral("mlLogDock"));
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    logDock->setWidget(m_log);
    addDockWidget(Qt::BottomDockWidgetArea, logDock);
    logDock->hide();
    toolbar->addSeparator();
    toolbar->addAction(logDock->toggleViewAction());

    // "Undo" in the status bar for a while after "not for me".
    m_undoButton->setObjectName(QStringLiteral("undoButton"));
    m_undoButton->setText(tr("Undo"));
    m_undoButton->setShortcut(QKeySequence::Undo);
    m_undoButton->hide();
    statusBar()->addPermanentWidget(m_undoButton);
    connect(m_undoButton, &QToolButton::clicked, this, &MainWindow::undo);
    m_undoTimer->setSingleShot(true);
    m_undoTimer->setInterval(kUndoMs);
    connect(m_undoTimer, &QTimer::timeout, m_undoButton, &QWidget::hide);

    // The primary menu, at the end of the bar as in GNOME's apps.
    auto *spacer = new QWidget(toolbar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);
    auto *menuButton = new QToolButton(toolbar);
    buildMenu(menuButton);
    toolbar->addWidget(menuButton);

    askForFolder = [this]() {
        QMessageBox::information(this, tr("Where are your pictures?"),
            tr("There is no B.LAIR_QT library (%1).\n\nPoint to a folder of pictures you like: HOARD "
               "will learn your taste from them. The files are only read.")
                .arg(QDir::toNativeSeparators(Library::blairqtDatabase())));
        return QFileDialog::getExistingDirectory(this, tr("Library folder"), QDir::homePath());
    };
    askToDownloadModel = [this]() {
        QMessageBox box(QMessageBox::Question, tr("Download the CLIP model?"),
                        modelNotice() + tr("<p>Download 338 MB into %1 now?</p>")
                            .arg(QDir::toNativeSeparators(Library::cacheDirectory()).toHtmlEscaped()),
                        QMessageBox::Yes | QMessageBox::No, this);
        box.setTextFormat(Qt::RichText);
        box.setDefaultButton(QMessageBox::Yes);
        return box.exec() == QMessageBox::Yes;
    };
    askToDownloadVocabulary = [this]() {
        return QMessageBox::question(this, tr("Download CLIP's vocabulary?"),
                   tr("Reading a description needs CLIP's tokenizer vocabulary: 1.3 MB from OpenAI's repository "
                      "on GitHub, under the MIT licence, checked against its known checksum and kept in %1. "
                      "Download it now?").arg(QDir::toNativeSeparators(Library::cacheDirectory())))
            == QMessageBox::Yes;
    };

    askForSupport = [this]() {
        QMessageBox box(QMessageBox::NoIcon, tr("Support HOARD"),
                        tr("HOARD is free and made after hours. If you like it, you can buy its author a coffee."),
                        QMessageBox::NoButton, this);
        box.setIconPixmap(windowIcon().pixmap(64, 64));
        QPushButton *sure = box.addButton(tr("Sure"), QMessageBox::AcceptRole);
        QPushButton *later = box.addButton(tr("Later"), QMessageBox::RejectRole);
        QPushButton *never = box.addButton(tr("Never"), QMessageBox::DestructiveRole);
        box.setDefaultButton(sure);
        box.setEscapeButton(later);
        box.exec();
        if (box.clickedButton() == sure)
            return Library::SupportAnswer::Sure;
        return box.clickedButton() == never ? Library::SupportAnswer::Never : Library::SupportAnswer::Later;
    };

    // Queued: loading more makes the board longer, which checks again.
    connect(m_board, &MasonryView::nearEnd, this, [this]() {
        if (Library::endlessBoard())
            loadMore();
    }, Qt::QueuedConnection);
    connect(m_board, &MasonryView::pinActivated, this, &MainWindow::showSimilar);
    connect(m_board, &MasonryView::pinAction, this, &MainWindow::act);
    connect(m_board, &MasonryView::pinMenuRequested, this, &MainWindow::openMenu);

    if (!m_store.open(databasePath)) {
        statusBar()->showMessage(tr("Cannot open the database %1: %2").arg(databasePath, m_store.lastError()));
        return;
    }
    m_blacklist = Ranker::loadBlacklist(Library::ownBlacklist());
    showFeed();
    // Once the window is up: the library for the first time, or what
    // changed in it since.
    QTimer::singleShot(0, this, &MainWindow::firstStart);
}

void MainWindow::buildMenu(QToolButton *button)
{
    button->setObjectName(QStringLiteral("primaryMenu"));
    button->setIcon(QIcon::fromTheme(QStringLiteral("open-menu-symbolic"), QIcon::fromTheme(QStringLiteral("open-menu"))));
    if (button->icon().isNull())
        button->setText(QStringLiteral("☰"));
    button->setToolTip(tr("Main menu"));
    button->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(button);
    menu->addAction(tr("Synchronise with the library"), this, &MainWindow::synchronize);
    menu->addAction(tr("Library…"), this, &MainWindow::editLibrary);
    menu->addAction(tr("Sites…"), this, &MainWindow::editSites);
    menu->addAction(tr("Blacklist…"), this, &MainWindow::editBlacklist);
    menu->addAction(tr("CLIP add-on…"), this, &MainWindow::editClip);
    menu->addAction(tr("Folder for saved pictures…"), this, &MainWindow::chooseSaveFolder);
    QAction *saveToBlairqt = menu->addAction(tr("Save into B.LAIR_QT's download folder"), this, [this]() {
        Library::setSaveFolder({});
        statusBar()->showMessage(tr("Saving into %1").arg(QDir::toNativeSeparators(Library::saveFolder())));
    });
    saveToBlairqt->setCheckable(true);
    menu->addSeparator();

    QMenu *themes = menu->addMenu(tr("Theme"));
    themes->setObjectName(QStringLiteral("themeMenu"));
    auto *themeGroup = new QActionGroup(themes);
    auto addTheme = [this, themes, themeGroup](const QString &code, const QString &name) {
        QAction *choice = themes->addAction(name, this, [code]() { Library::setTheme(code); });
        choice->setCheckable(true);
        choice->setData(code);
        themeGroup->addAction(choice);
    };
    addTheme(QString(), tr("As the system"));
    addTheme(QStringLiteral("blairqt"), tr("As B.LAIR_QT"));
    themes->addSeparator();
    for (const QString &name : Library::themeNames())
        addTheme(name, name);

    QMenu *languages = menu->addMenu(tr("Language"));
    languages->setObjectName(QStringLiteral("languageMenu"));
    auto *languageGroup = new QActionGroup(languages);
    auto addLanguage = [this, languages, languageGroup](const QString &code, const QString &name) {
        QAction *choice = languages->addAction(name, this, [this, code]() { chooseLanguage(code); });
        choice->setCheckable(true);
        choice->setData(code);
        languageGroup->addAction(choice);
    };
    addLanguage(QString(), tr("As the system"));
    addLanguage(QStringLiteral("blairqt"), tr("As B.LAIR_QT"));
    languages->addSeparator();
    for (const auto &[code, name] : Library::languages())
        addLanguage(code, name);

    menu->addSeparator();
    menu->addAction(tr("About HOARD"), this, &MainWindow::showAbout);
    connect(menu, &QMenu::aboutToShow, this, [saveToBlairqt, themeGroup, languageGroup]() {
        const bool hasBlairqt = QFileInfo(Library::blairqtDatabase()).isFile();
        saveToBlairqt->setEnabled(hasBlairqt);
        saveToBlairqt->setChecked(hasBlairqt && !Library::hasOwnSaveFolder());
        for (QAction *choice : themeGroup->actions())
            choice->setChecked(choice->data().toString() == Library::theme());
        for (QAction *choice : languageGroup->actions())
            choice->setChecked(choice->data().toString() == Library::language());
    });
    button->setMenu(menu);
}

void MainWindow::offerSupport()
{
    if (!askForSupport)
        return;
    const Library::SupportAnswer answer = askForSupport();
    Library::answerSupport(answer);
    if (answer == Library::SupportAnswer::Sure)
        QDesktopServices::openUrl(QUrl(QString::fromLatin1(Library::kSupportUrl)));
}

void MainWindow::firstStart()
{
    bool hasLibrary = false;
    for (const Pin &pin : m_store.pins())
        hasLibrary = hasLibrary || pin.isLibrary();
    if (!hasLibrary) {
        const QList<QStringList> commands = plan(false);
        if (!commands.isEmpty())
            runPython(commands);
        return;
    }
    // Quietly: pictures B.LAIR_QT saved since, and files gone from it.
    const Library::Setup library = Library::setup();
    if (library.isEmpty())
        return;
    QList<QStringList> commands{library.importCommand()};
    if (Library::clipEnabled() && QFileInfo(Library::modelFile()).isFile())
        commands.append({QStringLiteral("embed")});
    // Suggestions that are copies of what B.LAIR_QT saved since.
    commands.append({QStringLiteral("mark-copies")});
    runPython(commands, false);
}

QList<QStringList> MainWindow::plan(bool fetchCandidates)
{
    Library::Setup library = Library::setup();
    if (library.isEmpty()) {
        const QString folder = askForFolder ? askForFolder() : QString();
        if (folder.isEmpty()) {
            statusBar()->showMessage(tr("Without a library there is nothing to learn from - choose one in the menu."));
            return {};
        }
        library.folders.append(folder);
        Library::setSetup(library);
    }
    QList<QStringList> commands{library.importCommand()};
    // Which tags go with the user's, from Danbooru: asked once per tag.
    // With no site chosen nothing is asked of any: "fetch" without a site
    // would take Danbooru.
    if (fetchCandidates && !Library::suggestFrom().isEmpty()) {
        commands.append(Library::learnTagsCommand());
        commands.append(Library::fetchCommand());
    }
    // CLIP's vectors only with the add-on; taste needs the tags alone.
    if (Library::clipEnabled() && QFileInfo(Library::modelFile()).isFile())
        commands.append({QStringLiteral("embed")});
    commands.append({QStringLiteral("train")});
    return commands;
}

void MainWindow::synchronize()
{
    const QList<QStringList> commands = plan(false);
    if (!commands.isEmpty())
        runPython(commands);
}

void MainWindow::editLibrary()
{
    LibraryDialog dialog(Library::setup(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    Library::setSetup(dialog.result());
    synchronize();
}

void MainWindow::editSites()
{
    SitesDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    Library::setSuggestFrom(dialog.chosen());
    statusBar()->showMessage(dialog.chosen().isEmpty()
        ? tr("No site chosen: “Find new” only reads the library.")
        : tr("Suggestions from: %1").arg(dialog.chosen().join(QStringLiteral(", "))));
}

void MainWindow::editClip()
{
    const Library::ClipState state = Library::clipState();
    QMessageBox box(this);
    box.setWindowTitle(tr("CLIP add-on"));
    box.setTextFormat(Qt::RichText);
    const auto yes = [](bool ok) { return ok ? QStringLiteral("✔") : QStringLiteral("✘"); };
    box.setText(tr("<p>HOARD learns your taste from tags. The CLIP add-on also lets it see the pictures: "
                   "“more like this” by how they look, searching by a description, tags for pictures from "
                   "folders, the same picture found on two sites.</p>"
                   "<p>%1 PyTorch<br>%2 the CLIP model (338 MB)<br>%3 the vocabulary for descriptions (1.3 MB)</p>"
                   "<p>The add-on is <b>%4</b>.</p>")
                    .arg(yes(state.torch), yes(state.model), yes(state.vocab),
                         Library::clipEnabled() ? tr("on") : tr("off")));
    box.setInformativeText(modelNotice());
    QPushButton *on = nullptr;
    QPushButton *off = nullptr;
    QPushButton *remove = nullptr;
    if (!Library::clipEnabled() || !state.model)
        on = box.addButton(tr("Turn on"), QMessageBox::AcceptRole);
    if (Library::clipEnabled())
        off = box.addButton(tr("Turn off"), QMessageBox::DestructiveRole);
    if (state.model || state.vocab)
        remove = box.addButton(tr("Remove its files"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Close);
    box.exec();

    if (box.clickedButton() == on && on) {
        if (!state.torch) {
            QMessageBox::information(this, tr("CLIP add-on"),
                tr("The add-on needs PyTorch for python3. On Arch: <b>sudo pacman -S python-pytorch</b> "
                   "(or python-pytorch-cuda); elsewhere: <b>pip install torch</b>. Then turn it on again."));
            return;
        }
        QList<QStringList> commands;
        if (!state.model) {
            if (!askToDownloadModel || !askToDownloadModel())
                return;
            commands.append({QStringLiteral("fetch-model")});
        }
        Library::setClipEnabled(true);
        m_searchAction->setVisible(true);
        commands.append({QStringLiteral("embed")});
        commands.append({QStringLiteral("train")});
        runPython(commands);
    } else if (box.clickedButton() == off && off) {
        Library::setClipEnabled(false);
        m_searchAction->setVisible(false);
        statusBar()->showMessage(tr("The CLIP add-on is off; HOARD works on tags."));
        refresh();
    } else if (box.clickedButton() == remove && remove) {
        const auto answer = QMessageBox::question(this, tr("CLIP add-on"),
            tr("Delete the CLIP model and vocabulary from %1? They can be downloaded again.")
                .arg(QDir::toNativeSeparators(Library::cacheDirectory())));
        if (answer != QMessageBox::Yes)
            return;
        QFile::remove(Library::modelFile());
        QFile::remove(Library::vocabFile());
        Library::setClipEnabled(false);
        m_searchAction->setVisible(false);
        statusBar()->showMessage(tr("The CLIP add-on's files are deleted; HOARD works on tags."));
    }
}

void MainWindow::editBlacklist()
{
    BlacklistDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    Library::setOwnBlacklist(dialog.ownTags());
    // What the new tags block leaves the board now.
    refresh();
    statusBar()->showMessage(tr("Blacklist saved: %n tag(s) of HOARD's own", nullptr, int(Library::ownBlacklist().size())));
}

void MainWindow::chooseSaveFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Folder for saved pictures"), Library::saveFolder());
    if (folder.isEmpty())
        return;
    Library::setSaveFolder(folder);
    statusBar()->showMessage(QFileInfo(Library::blairqtDatabase()).isFile()
        ? tr("Saving into %1, and into B.LAIR_QT's library").arg(QDir::toNativeSeparators(folder))
        : tr("Saving into %1").arg(QDir::toNativeSeparators(folder)));
}

void MainWindow::chooseLanguage(const QString &code)
{
    if (code == Library::language())
        return;
    const QString before = Library::effectiveLanguage();
    Library::setLanguage(code);
    if (Library::effectiveLanguage() == before)
        return;
    // A new window would end what Python is doing for this one.
    if (pythonBusy()) {
        m_languagePending = true;
        statusBar()->showMessage(tr("The language changes when the current task is done."));
        return;
    }
    QTimer::singleShot(0, this, &MainWindow::languageChanged);
}

void MainWindow::showAbout()
{
    QMessageBox box(this);
    box.setWindowTitle(tr("About HOARD"));
    box.setIconPixmap(windowIcon().pixmap(96, 96));
    box.setTextFormat(Qt::RichText);
    box.setText(tr("<h2>HOARD %1</h2>"
                   "<p><i>Heuristic Offline Affinity &amp; Recommendation Deck</i></p>"
                   "<p>A board of pictures that learns your taste from your B.LAIR_QT library "
                   "and finds more like them on booru sites.</p>"
                   "<p>© 2026 re-v0 · Mozilla Public License 2.0</p>")
                    .arg(QStringLiteral(HOARD_VERSION)));
    box.setInformativeText(modelNotice()
        + tr("<p>The suggestions are previews from the sites; the pictures belong to their artists. "
             "HOARD adds the pictures you save to B.LAIR_QT's library and otherwise only reads it. "
             "Full licence notes: NOTICE.md.</p>"
             "<p>Library: %1<br>Saved pictures go to: %2<br>Suggestions from: %3</p>")
              .arg(Library::setup().describe().toHtmlEscaped(),
                   QDir::toNativeSeparators(Library::saveFolder()).toHtmlEscaped(),
                   Library::suggestFrom().join(QStringLiteral(", ")).toHtmlEscaped()));
    box.exec();
}

QString MainWindow::describe(const Pin &pin) const
{
    return pin.postId.isEmpty() ? QFileInfo(pin.localPath).fileName()
                                : pin.source + QStringLiteral(" #") + pin.postId;
}

int MainWindow::pageCount() const
{
    return std::max(1, int((m_allItems.size() + kPageSize - 1) / kPageSize));
}

void MainWindow::display(const View &view, bool remember)
{
    if (remember && (m_view.mode != view.mode || m_view.pin != view.pin || m_view.query != view.query))
        m_history.append(m_view);
    m_view = view;
    if (m_view.mode == Mode::Similar)
        m_view.pinId = m_store.pins().at(m_view.pin).id;
    m_backButton->setEnabled(!m_history.isEmpty());

    const QVector<Pin> &pins = m_store.pins();
    QVector<int> items;
    switch (view.mode) {
    case Mode::Feed: {
        Ranker::FeedInput input;
        input.pins = &pins;
        input.vectors = &m_store.vectors();
        input.duplicates = Library::clipEnabled() ? &m_store.clipVectors() : nullptr;
        input.taste = &m_store.taste();
        input.interests = &m_store.interests();
        input.seed = m_feedSeed;
        input.blacklist = m_blacklist;
        const QVector<Ranker::FeedItem> feed = Ranker::feed(input);
        for (const Ranker::FeedItem &item : feed)
            items.append(item.pin);
        m_title->setText(tr("For you"));
        m_emptyText = tr("Nothing to show yet.\n\nClick “Find new” to look for pictures like the ones in your library.");
        break;
    }
    case Mode::Library:
        for (int i = 0; i < pins.size(); ++i) {
            if (pins.at(i).isLibrary())
                items.append(i);
        }
        m_title->setText(tr("Library"));
        m_emptyText = tr("The library is empty.\n\nHOARD takes pictures from B.LAIR_QT's library and the "
                         "folders you choose in ☰ → Library.");
        break;
    case Mode::Liked:
        for (int i = 0; i < pins.size(); ++i) {
            if (pins.at(i).verdict > 0)
                items.append(i);
        }
        m_title->setText(tr("Liked"));
        m_emptyText = tr("Nothing liked yet. Point at a picture and click ♥ (or press L).");
        break;
    case Mode::Similar: {
        const Pin &pin = pins.at(view.pin);
        items.append(view.pin);
        // What it looks like, with the CLIP add-on; else what its tags say.
        const bool byLook = pin.clipRow >= 0 && Library::clipEnabled();
        const QVector<int> rows = byLook ? Ranker::similar(m_store.clipVectors(), pin.clipRow, kSimilarCount, view.seed)
                                         : Ranker::similar(m_store.vectors(), pin.vectorRow, kSimilarCount, view.seed);
        QVector<int> near;
        for (const int row : rows) {
            const int index = byLook ? m_store.pinOfClipRow(row) : m_store.pinOfRow(row);
            if (index >= 0 && pins.at(index).verdict >= 0 && !pins.at(index).isCopy() && !Ranker::isBlacklisted(pins.at(index), m_blacklist))
                near.append(index);
        }
        // Every fifth place: a picture further away that shares at least a
        // quarter of this one's generic tags - the same kind of picture, not
        // more of the very same.
        const QVector<int> broader = Ranker::explore(pins, view.pin, near, Ranker::genericTags(pins), m_blacklist,
                                                     int(near.size() / (kExploreEvery - 1)), view.seed);
        items += Ranker::interleave(near, broader, kExploreEvery);
        m_title->setText(tr("Like: %1").arg(describe(pin)));
        break;
    }
    case Mode::Search: {
        const QVector<int> rows = Ranker::nearest(m_store.clipVectors(), m_descriptions.value(view.query), kSearchCount);
        for (const int row : rows) {
            const int index = m_store.pinOfClipRow(row);
            if (index >= 0 && pins.at(index).verdict >= 0 && !pins.at(index).isCopy() && !Ranker::isBlacklisted(pins.at(index), m_blacklist))
                items.append(index);
        }
        m_title->setText(tr("“%1”").arg(view.query));
        m_emptyText = tr("No picture has a vector yet - “Find new” makes them.");
        break;
    }
    case Mode::Tag: {
        // Own tags or guessed ones; the taste model orders them.
        std::vector<std::pair<float, int>> scored;
        for (int i = 0; i < pins.size(); ++i) {
            const Pin &pin = pins.at(i);
            if (pin.verdict < 0 || pin.isCopy() || Ranker::isBlacklisted(pin, m_blacklist))
                continue;
            const QString &tags = pin.tags.isEmpty() ? pin.guessedTags : pin.tags;
            if (!tags.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(view.query))
                continue;
            float score = pin.isLibrary() ? 1.0f : 0.5f;
            if (m_store.taste().isValid() && pin.vectorRow >= 0
                && int(m_store.taste().weights.size()) == m_store.vectors().dim)
                score = m_store.taste().score(m_store.vectors().row(pin.vectorRow));
            scored.emplace_back(score, i);
        }
        std::stable_sort(scored.begin(), scored.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        for (const auto &entry : scored)
            items.append(entry.second);
        m_title->setText(tr("Tag: %1").arg(view.query));
        m_emptyText = tr("Nothing here has this tag yet. “Look on the sites” searches for it.");
        break;
    }
    }
    m_allItems = items;
    showPage(view.page);
}

void MainWindow::showPage(int page)
{
    if (Library::endlessBoard()) {
        // "page" counts the parts loaded beyond the first.
        m_view.page = std::max(0, page);
        showRange(0, kPageSize * (m_view.page + 1));
    } else {
        m_view.page = std::clamp(page, 0, pageCount() - 1);
        showRange(m_view.page * kPageSize, (m_view.page + 1) * kPageSize);
    }
    showStatus();
}

void MainWindow::showRange(int from, int end)
{
    const int total = int(m_allItems.size());
    m_from = std::clamp(from, 0, total);
    m_shown = std::clamp(end, m_from, total);
    m_board->setItems(&m_store.pins(), m_allItems.mid(m_from, m_shown - m_from), m_emptyText);
    updatePager();
}

void MainWindow::loadMore()
{
    if (m_shown >= m_allItems.size())
        return;
    const int more = std::min(kPageSize, int(m_allItems.size()) - m_shown);
    m_board->appendItems(m_allItems.mid(m_shown, more));
    m_shown += more;
    // The page last loaded is the page the board is on.
    m_view.page = (m_shown - 1) / kPageSize;
    updatePager();
}

void MainWindow::updatePager()
{
    const bool endless = Library::endlessBoard();
    const int count = pageCount();
    const bool atEnd = m_shown >= m_allItems.size();

    // Set without signals: the settings or a test may have changed them.
    {
        const QSignalBlocker blockSpin(m_pageSpin);
        const QSignalBlocker blockEndless(m_endlessCheck);
        m_pageSpin->setRange(1, count);
        m_pageSpin->setValue(std::min(m_view.page + 1, count));
        m_endlessCheck->setChecked(endless);
    }
    m_pageCountLabel->setText(tr("of %1").arg(count));
    m_loadMoreButton->setEnabled(!atEnd);
    updatePageControlsEnabled();

    // At the end of the suggestions, or of what fits a description: more,
    // from the sites.
    m_moreButton->setText(m_view.mode == Mode::Feed ? tr("Find more") : tr("Look on the sites"));
    m_moreButton->setToolTip(m_view.mode == Mode::Search
        ? tr("Searches the chosen sites for the tags closest to the description and adds what fits")
        : m_view.mode == Mode::Tag ? tr("Searches the chosen sites for this tag")
                                   : tr("The end of the suggestions: look for new ones on the chosen sites"));
    m_moreButton->setVisible((m_view.mode == Mode::Feed || m_view.mode == Mode::Search || m_view.mode == Mode::Tag)
                             && atEnd);
}

void MainWindow::updatePageControlsEnabled()
{
    // The endless board and autoscroll keep appending pages to one board, so
    // a page number would describe nothing the user can see.
    const bool appending = Library::endlessBoard() || m_autoscrollCheck->isChecked();
    const int count = pageCount();
    m_pageSpin->setEnabled(!appending && count > 1);
    m_previousButton->setEnabled(!appending && m_from > 0);
    m_nextButton->setEnabled(!appending && m_shown < m_allItems.size());
    const QString hint = appending ? tr("Pages are inactive while endless scrolling or autoscroll is on.") : QString();
    m_pageSpin->setToolTip(hint.isEmpty() ? tr("Page %1 of %2").arg(m_view.page + 1).arg(count) : hint);
    m_previousButton->setToolTip(hint);
    m_nextButton->setToolTip(hint);
}

void MainWindow::autoscrollTick()
{
    QScrollBar *bar = m_board->verticalScrollBar();
    // At the end (or nothing to scroll yet): the next page, hands-free.
    if (bar->maximum() <= 0 || bar->value() >= bar->maximum()) {
        if (m_shown >= m_allItems.size()) {
            m_autoscrollCheck->setChecked(false);
            statusBar()->showMessage(tr("The end of the board - autoscroll stopped."));
            return;
        }
        loadMore();
        return;
    }
    bar->setValue(bar->value() + m_autoscrollSpeed->value());
}

void MainWindow::showStatus()
{
    const int total = int(m_allItems.size());
    switch (m_view.mode) {
    case Mode::Feed:
        if (!m_store.taste().isValid())
            statusBar()->showMessage(tr("%n suggestion(s); the taste model is not trained yet", nullptr, total));
        else if (m_store.taste().auc >= 0)
            statusBar()->showMessage(tr("%n suggestion(s); interests: %1; the taste model tells kept from not kept "
                                        "%2% of the time on pictures it did not learn from", nullptr, total)
                                         .arg(m_store.interests().rows())
                                         .arg(qRound(m_store.taste().auc * 100)));
        else
            statusBar()->showMessage(tr("%n suggestion(s); taste model, interests: %1", nullptr, total).arg(m_store.interests().rows()));
        break;
    case Mode::Library:
        statusBar()->showMessage(tr("%n picture(s)", nullptr, total));
        break;
    case Mode::Liked:
        statusBar()->showMessage(tr("%n liked", nullptr, total));
        break;
    case Mode::Similar:
        statusBar()->showMessage(tr("First the picture you clicked, then the most alike; every fifth is of the same "
                                    "kind but further away"));
        break;
    case Mode::Search:
        statusBar()->showMessage(tr("The pictures that fit the description best come first"));
        break;
    case Mode::Tag:
        statusBar()->showMessage(tr("%n picture(s) with this tag; “Look on the sites” finds more", nullptr, total));
        break;
    }
}

void MainWindow::nextPage()
{
    if (Library::endlessBoard())
        loadMore();
    else if (m_shown < m_allItems.size())
        showPage(m_view.page + 1);
}

void MainWindow::previousPage()
{
    // From pages loaded with "Load more", back to the one before the first.
    const int first = m_from / kPageSize;
    if (!Library::endlessBoard() && first > 0)
        showPage(first - 1);
}

void MainWindow::showFeed() { display({Mode::Feed, -1, 0, 0, {}, 0}, true); }
void MainWindow::showLibrary() { display({Mode::Library, -1, 0, 0, {}, 0}, true); }
void MainWindow::showLiked() { display({Mode::Liked, -1, 0, 0, {}, 0}, true); }

void MainWindow::showSimilar(int pinIndex)
{
    if (pinIndex < 0 || pinIndex >= m_store.pins().size())
        return;
    // As display() looks for them: by CLIP's vector only with the add-on on.
    const Pin &pin = m_store.pins().at(pinIndex);
    if (pin.vectorRow < 0 && (pin.clipRow < 0 || !Library::clipEnabled())) {
        statusBar()->showMessage(tr("This picture has no vector yet - “Find new” makes it."));
        return;
    }
    display({Mode::Similar, pinIndex, m_store.pins().at(pinIndex).id, 0, {}, QRandomGenerator::global()->generate()}, true);
}

void MainWindow::searchByDescription(const QString &input)
{
    const QString text = input.simplified();
    if (text.isEmpty())
        return;
    if (m_descriptions.contains(text)) {
        display({Mode::Search, -1, 0, 0, text, 0}, true);
        return;
    }
    if (!Library::clipEnabled() || !QFileInfo(Library::modelFile()).isFile()) {
        statusBar()->showMessage(tr("Searching by description needs the CLIP add-on (☰ → CLIP add-on)."));
        return;
    }
    const auto describeIt = [this, text]() { describe(text); };
    if (QFileInfo(Library::vocabFile()).isFile()) {
        describeIt();
        return;
    }
    if (!askToDownloadVocabulary || !askToDownloadVocabulary()) {
        statusBar()->showMessage(tr("Without CLIP's vocabulary a description cannot be read."));
        return;
    }
    statusBar()->showMessage(tr("Downloading CLIP's vocabulary…"));
    runJob({{QStringLiteral("fetch-vocab")}, [this, describeIt](bool ok, const QString &) {
                if (ok)
                    describeIt();
                else
                    statusBar()->showMessage(tr("Could not download CLIP's vocabulary - details in the ML log."), 5000);
            }});
}

void MainWindow::describe(const QString &text)
{
    if (pythonHook) {
        pythonHook({{QStringLiteral("describe"), text}});
        return;
    }
    if (!m_describer && !startDescriber()) {
        statusBar()->showMessage(tr("Could not read the description - details in the ML log."), 5000);
        return;
    }
    m_describing.append(text);
    m_describer->write(text.toUtf8() + '\n');
    statusBar()->showMessage(tr("Reading the description…"));
}

bool MainWindow::startDescriber()
{
    if (pythonHook || !Library::clipEnabled() || !QFileInfo(Library::modelFile()).isFile()
        || !QFileInfo(Library::vocabFile()).isFile())
        return false;
    m_describer = new QProcess(this);
    m_describer->setWorkingDirectory(Library::mlDirectory());
    m_describer->setProcessEnvironment(pythonEnvironment());
    connect(m_describer, &QProcess::readyReadStandardOutput, this, &MainWindow::readDescriber);
    connect(m_describer, &QProcess::readyReadStandardError, this, [this]() {
        m_log->appendPlainText(QString::fromUtf8(m_describer->readAllStandardError()).trimmed());
    });
    connect(m_describer, &QProcess::finished, this, [this]() {
        if (!m_describing.isEmpty())
            statusBar()->showMessage(tr("Could not read the description - details in the ML log."), 5000);
        m_describing.clear();
        m_describerOutput.clear();
        m_describer->deleteLater();
        m_describer = nullptr;
    });
    const QStringList python = Library::pythonCommand();
    const QStringList arguments = python.mid(1)
        + QStringList{QStringLiteral("-m"), QStringLiteral("hoard_ml"), QStringLiteral("describe"), QStringLiteral("--serve")};
    m_log->appendPlainText(QStringLiteral("$ ") + (QStringList{python.first()} + arguments).join(QLatin1Char(' ')));
    m_describer->start(python.first(), arguments);
    if (!m_describer->waitForStarted(5000)) {
        m_log->appendPlainText(tr("python3 could not be started: %1").arg(m_describer->errorString()));
        m_describer->deleteLater();
        m_describer = nullptr;
        return false;
    }
    return true;
}

void MainWindow::readDescriber()
{
    m_describerOutput += m_describer->readAllStandardOutput();
    qsizetype end;
    while ((end = m_describerOutput.indexOf('\n')) >= 0) {
        const QString line = QString::fromUtf8(m_describerOutput.left(end)).trimmed();
        m_describerOutput.remove(0, end + 1);
        if (line.startsWith(QLatin1String("vector: ")) && !m_describing.isEmpty()) {
            std::vector<float> vector;
            for (const QString &number : line.mid(8).split(QLatin1Char(' '), Qt::SkipEmptyParts))
                vector.push_back(number.toFloat());
            const QString text = m_describing.takeFirst();
            // Only the latest of several quick searches is shown.
            if (m_describing.isEmpty())
                showDescription(text, vector);
        } else if (line.startsWith(QLatin1String("error: ")) && !m_describing.isEmpty()) {
            m_describing.removeFirst();
            m_log->appendPlainText(line);
            statusBar()->showMessage(tr("Could not read the description - details in the ML log."), 5000);
        }
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_searchBox && event->type() == QEvent::FocusIn && !m_describer)
        startDescriber();
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::showTag(const QString &tag)
{
    if (!tag.isEmpty())
        display({Mode::Tag, -1, 0, 0, tag, 0}, true);
}

void MainWindow::showDescription(const QString &text, const std::vector<float> &vector)
{
    if (int(vector.size()) != m_store.clipVectors().dim && m_store.clipVectors().dim > 0) {
        statusBar()->showMessage(tr("The description does not fit the pictures' vectors."), 5000);
        return;
    }
    m_descriptions.insert(text, vector);
    display({Mode::Search, -1, 0, 0, text, 0}, true);
}

void MainWindow::goBack()
{
    if (m_history.isEmpty())
        return;
    const View previous = m_history.takeLast();
    display(previous, false);
}

bool MainWindow::rebind(View &view) const
{
    if (view.mode != Mode::Similar)
        return true;
    view.pin = m_store.indexOfId(view.pinId);
    if (view.pin < 0)
        return false;
    const Pin &pin = m_store.pins().at(view.pin);
    return pin.vectorRow >= 0 || pin.clipRow >= 0;
}

void MainWindow::rebindHistory()
{
    QVector<View> kept;
    for (View view : std::as_const(m_history)) {
        if (rebind(view))
            kept.append(view);
    }
    m_history = kept;
    m_backButton->setEnabled(!m_history.isEmpty());
}

void MainWindow::refresh(bool newDraw)
{
    // Refresh draws the feed anew; working the view out again after Python
    // has run keeps the draw, so the board does not reshuffle by itself.
    if (newDraw)
        m_feedSeed = QRandomGenerator::global()->generate();
    const QVector<qint64> before = itemIds();
    const int from = m_from;
    const int end = m_shown;
    const int scroll = m_board->verticalScrollBar()->value();
    m_store.reload();
    m_blacklist = Ranker::loadBlacklist(Library::ownBlacklist());
    View view{m_view.mode, -1, m_view.pinId, 0, m_view.query, m_view.seed};
    if (!rebind(view))
        view = {Mode::Feed, -1, 0, 0, {}, 0};
    // The endless board keeps as much loaded as it had.
    if (Library::endlessBoard())
        view.page = m_view.page;
    const int page = m_view.page;
    display(view, false);
    rebindHistory();
    // Nothing new (the quiet look at the library after the start): the board
    // stays where the user has got to.
    if (!newDraw && itemIds() == before) {
        m_view.page = page;
        showRange(from, end);
        m_board->verticalScrollBar()->setValue(scroll);
    }
}

QVector<qint64> MainWindow::itemIds() const
{
    QVector<qint64> ids;
    ids.reserve(m_allItems.size());
    for (const int index : std::as_const(m_allItems))
        ids.append(m_store.pins().at(index).id);
    return ids;
}

void MainWindow::reload()
{
    // The same pictures, by id: indices change with the reload.
    const QVector<qint64> ids = itemIds();
    const int scroll = m_board->verticalScrollBar()->value();
    const int from = m_from;
    const int end = m_shown;

    m_store.reload();
    QHash<qint64, int> indexOf;
    for (int i = 0; i < m_store.pins().size(); ++i)
        indexOf.insert(m_store.pins().at(i).id, i);
    m_allItems.clear();
    // The board's part moves with what is gone before and within it.
    int newFrom = 0;
    int newEnd = 0;
    for (int i = 0; i < ids.size(); ++i) {
        const int index = indexOf.value(ids.at(i), -1);
        if (index < 0)
            continue;
        m_allItems.append(index);
        if (i < from)
            ++newFrom;
        if (i < end)
            ++newEnd;
    }
    rebindHistory();
    if (!rebind(m_view)) {
        display({Mode::Feed, -1, 0, 0, {}, 0}, false);
        return;
    }
    showRange(newFrom, newEnd);
    showStatus();
    m_board->verticalScrollBar()->setValue(scroll);
}

void MainWindow::act(int pinIndex, MasonryView::CardAction action)
{
    if (pinIndex < 0 || pinIndex >= m_store.pins().size())
        return;
    const Pin &pin = m_store.pins().at(pinIndex);
    switch (action) {
    case MasonryView::CardAction::Like:
        judge(pinIndex, pin.verdict > 0 ? 0 : 1);
        break;
    case MasonryView::CardAction::Hide:
        judge(pinIndex, -1);
        break;
    case MasonryView::CardAction::Save:
        save(pinIndex);
        break;
    case MasonryView::CardAction::Copy:
        copyPicture(pinIndex);
        break;
    }
}

void MainWindow::judge(int pinIndex, int verdict)
{
    const int before = m_store.pins().at(pinIndex).verdict;
    if (!m_store.setVerdict(pinIndex, verdict)) {
        statusBar()->showMessage(tr("Could not save it: %1").arg(m_store.lastError()));
        return;
    }
    // "Not for me" leaves every view but the library; the rest just redraws.
    const bool leaves = (verdict < 0 && !m_store.pins().at(pinIndex).isLibrary())
        || (verdict <= 0 && m_view.mode == Mode::Liked);
    if (leaves) {
        const qsizetype at = m_allItems.indexOf(pinIndex);
        if (at >= 0 && at < m_from)
            --m_from;
        if (at >= 0 && at < m_shown)
            --m_shown;
        m_allItems.removeAll(pinIndex);
        m_board->removePin(pinIndex);
    } else {
        m_board->refreshPin(pinIndex);
    }
    if (verdict < 0) {
        m_undoId = m_store.pins().at(pinIndex).id;
        m_undoVerdict = before;
        offerUndo(tr("Hidden. The model learns it at “Learn again”."));
    } else {
        statusBar()->showMessage(verdict > 0 ? tr("Liked. The model learns it at “Learn again”.")
                                             : tr("Taken back."));
    }
}

void MainWindow::offerUndo(const QString &message)
{
    statusBar()->showMessage(message, kUndoMs);
    m_undoButton->show();
    m_undoTimer->start();
}

void MainWindow::undo()
{
    if (!m_undoId || m_undoButton->isHidden())
        return;
    m_undoButton->hide();
    m_undoTimer->stop();
    const qint64 id = m_undoId;
    m_undoId = 0;
    const int index = m_store.indexOfId(id);
    if (index < 0 || !m_store.setVerdict(index, m_undoVerdict))
        return;
    // Back where it was: worked out again, on the same page, history kept.
    const QVector<View> history = m_history;
    m_store.reload();
    View view = m_view;
    if (!rebind(view))
        view = {Mode::Feed, -1, 0, 0, {}, 0};
    display(view, false);
    m_history = history;
    rebindHistory();
    statusBar()->showMessage(tr("It is back."));
}

void MainWindow::save(int pinIndex)
{
    const Pin &pin = m_store.pins().at(pinIndex);
    if (pin.isLibrary() || pin.postId.isEmpty() || m_saving.contains(pin.id))
        return;
    const QString name = describe(pin);
    if (!pythonHook)
        m_saving.insert(pin.id);
    runJob({Library::saveCommand(pin.id), [this, name, id = pin.id](bool ok, const QString &) {
                m_saving.remove(id);
                statusBar()->showMessage(ok ? tr("Saved %1 to the library.").arg(name)
                                            : tr("Saving failed - details in the ML log."), 5000);
            }});
    statusBar()->showMessage(tr("Saving %1 into %2…").arg(name, QDir::toNativeSeparators(Library::saveFolder())));
}

bool MainWindow::copyFile(const QString &path, const QString &address)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    // A huge original is still copied whole: the clipboard is for the file.
    reader.setAllocationLimit(1024);
    const QImage image = reader.read();
    if (image.isNull()) {
        statusBar()->showMessage(tr("Could not read %1").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    auto *data = new QMimeData;
    data->setImageData(image);
    data->setUrls({QUrl::fromLocalFile(path)});
    data->setText(address.isEmpty() ? path : address);
    QGuiApplication::clipboard()->setMimeData(data);
    statusBar()->showMessage(tr("Copied the picture (%1 × %2)").arg(image.width()).arg(image.height()), 4000);
    return true;
}

void MainWindow::copyPicture(int pinIndex)
{
    const Pin pin = m_store.pins().at(pinIndex);
    if (!pin.localPath.isEmpty()) {
        copyFile(pin.localPath, pin.postUrl);
        return;
    }
    // A suggestion: its original, fetched into the cache once.
    statusBar()->showMessage(tr("Fetching the original of %1…").arg(describe(pin)));
    runJob({{QStringLiteral("original"), QString::number(pin.id)}, [this, address = pin.postUrl](bool ok, const QString &output) {
                const qsizetype at = output.lastIndexOf(QLatin1String("original: "));
                if (!ok || at < 0) {
                    statusBar()->showMessage(tr("Could not fetch the original - details in the ML log."), 5000);
                    return;
                }
                copyFile(output.mid(at + 10).section(QLatin1Char('\n'), 0, 0).trimmed(), address);
            }});
}

void MainWindow::openMenu(int pinIndex, const QPoint &globalPos)
{
    const Pin pin = m_store.pins().at(pinIndex);
    // Python may finish while the menu is open, and the pictures are read
    // anew: the one clicked is found again by its id.
    const auto withPin = [this, id = pin.id](const std::function<void(int)> &action) {
        return [this, id, action]() {
            const int index = m_store.indexOfId(id);
            if (index >= 0)
                action(index);
        };
    };
    QMenu menu(this);
    menu.addAction(pin.verdict > 0 ? tr("Unlike") : tr("Like"), this, withPin([this, liked = pin.verdict > 0](int index) {
        judge(index, liked ? 0 : 1);
    }))->setShortcut(Qt::Key_L);
    if (!pin.isLibrary()) {
        menu.addAction(pin.verdict < 0 ? tr("Show again") : tr("Hide"), this, withPin([this, hidden = pin.verdict < 0](int index) {
            judge(index, hidden ? 0 : -1);
        }))->setShortcut(Qt::Key_X);
    }
    menu.addAction(tr("Similar"), this, withPin([this](int index) { showSimilar(index); }));
    menu.addSeparator();
    if (!pin.isLibrary() && !pin.postId.isEmpty())
        menu.addAction(tr("Save"), this, withPin([this](int index) { save(index); }))->setShortcut(Qt::Key_S);
    menu.addAction(tr("Copy"), this, withPin([this](int index) { copyPicture(index); }))->setShortcut(QKeySequence::Copy);
    if (!pin.postUrl.isEmpty()) {
        menu.addAction(tr("Copy link"), this, [url = pin.postUrl]() { QGuiApplication::clipboard()->setText(url); });
    }
    if (!pin.localPath.isEmpty()) {
        menu.addAction(tr("Copy path"), this, [path = pin.localPath]() {
            QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path));
        });
    }
    menu.addSeparator();
    // The address comes from a site or a plugin: a web page, or nothing.
    const QUrl post(pin.postUrl);
    if (post.scheme() == QLatin1String("https") || post.scheme() == QLatin1String("http"))
        menu.addAction(tr("Open post"), this, [post]() { QDesktopServices::openUrl(post); });
    if (!pin.localPath.isEmpty()) {
        menu.addAction(tr("Open file"), this, [path = pin.localPath]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
        const QString folder = QFileInfo(pin.localPath).absolutePath();
        menu.addAction(tr("Open folder"), this, [folder]() { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
        menu.addAction(tr("Leave out this folder"), this, [this, folder]() {
            const auto answer = QMessageBox::question(this, tr("Leave out this folder"),
                tr("Leave %1 out of the library? HOARD forgets its pictures; the files stay.")
                    .arg(QDir::toNativeSeparators(folder)));
            if (answer != QMessageBox::Yes)
                return;
            Library::excludeFolder(folder);
            synchronize();
        })->setToolTip(QDir::toNativeSeparators(folder));
    }
    // Its tags and the tags that go with them: a click shows that tag.
    const QStringList ownTags = (pin.tags.isEmpty() ? pin.guessedTags : pin.tags).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList related = Ranker::relatedTags(m_store.tagNet(), ownTags, kRelatedInMenu);
    if (!ownTags.isEmpty() || !related.isEmpty()) {
        menu.addSeparator();
        QMenu *tagMenu = menu.addMenu(pin.tags.isEmpty() && !pin.guessedTags.isEmpty() ? tr("Tags (guessed)") : tr("Tags"));
        tagMenu->setObjectName(QStringLiteral("tagMenu"));
        tagMenu->setToolTipsVisible(true);
        // "&" in a menu underlines the letter after it.
        const auto label = [](QString tag) { return tag.replace(QLatin1Char('&'), QLatin1String("&&")); };
        for (const QString &tag : ownTags.mid(0, kTagsInMenu))
            tagMenu->addAction(label(tag), this, [this, tag]() { showTag(tag); });
        if (ownTags.size() > kTagsInMenu)
            tagMenu->addAction(tr("…and %n more", nullptr, int(ownTags.size() - kTagsInMenu)))->setEnabled(false);
        if (!related.isEmpty()) {
            tagMenu->addSection(tr("Related"));
            for (const QString &tag : related) {
                tagMenu->addAction(label(tag), this, [this, tag]() { showTag(tag); })
                    ->setToolTip(tr("Goes with this picture's tags; a click shows it, and the sites can be searched for it"));
            }
        }
    }
    menu.setToolTipsVisible(true);
    menu.exec(globalPos);
}

void MainWindow::runPython(const QList<QStringList> &commands, bool showLog)
{
    if (pythonHook) {
        pythonHook(commands);
        return;
    }
    if (showLog) {
        if (QDockWidget *dock = findChild<QDockWidget *>(QStringLiteral("mlLogDock")))
            dock->show();
    }
    for (const QStringList &arguments : commands)
        runJob({arguments, {}});
}

MainWindow::Lane MainWindow::laneFor(const QStringList &arguments)
{
    const QString command = arguments.value(0);
    return command == QLatin1String("save") || command == QLatin1String("original")
            || command == QLatin1String("fetch-vocab")
        ? Quick
        : Long;
}

bool MainWindow::pythonBusy() const
{
    for (const PythonLane &lane : m_lanes) {
        if (lane.process || !lane.queue.isEmpty())
            return true;
    }
    return false;
}

void MainWindow::runJob(const Job &job)
{
    if (pythonHook) {
        pythonHook({job.arguments});
        return;
    }
    const int lane = laneFor(job.arguments);
    m_lanes[lane].queue.append(job);
    if (!m_lanes[lane].process)
        runNext(lane);
}

MainWindow::~MainWindow()
{
    for (PythonLane &lane : m_lanes) {
        lane.queue.clear();
        if (QProcess *process = lane.process) {
            lane.process = nullptr;
            disconnect(process, nullptr, this, nullptr);
            process->kill();
            process->waitForFinished(3000);
        }
    }
    if (m_describer) {
        disconnect(m_describer, nullptr, this, nullptr);
        m_describer->kill();
        m_describer->waitForFinished(3000);
    }
}

QProcessEnvironment MainWindow::pythonEnvironment() const
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // The Python half writes into the database this window reads.
    env.insert(QStringLiteral("HOARD_DB"), m_databasePath);
    env.insert(QStringLiteral("HOARD_CACHE"), Library::cacheDirectory());
    // The rest of where things are, as the window finds them: on Windows
    // Python's own guesses (XDG folders) would be wrong.
    env.insert(QStringLiteral("HOARD_CONFIG"), QFileInfo(Library::customSitesPath()).absolutePath());
    env.insert(QStringLiteral("HOARD_BLAIRQT"), Library::blairqtDataFolder());
    env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    // The window reads and writes UTF-8; Windows' Python would otherwise
    // speak the console's code page on a pipe.
    env.insert(QStringLiteral("PYTHONUTF8"), QStringLiteral("1"));
    env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    return env;
}

void MainWindow::couldNotStart(int laneIndex, const Job &job)
{
    PythonLane &lane = m_lanes[laneIndex];
    m_log->appendPlainText(tr("python3 could not be started: %1").arg(lane.process->errorString()));
    if (QDockWidget *dock = findChild<QDockWidget *>(QStringLiteral("mlLogDock")))
        dock->show();
    lane.process->deleteLater();
    lane.process = nullptr;
    // Nor will what waits behind it.
    QList<Job> all{job};
    all += lane.queue;
    lane.queue.clear();
    statusBar()->showMessage(tr("“%1” failed - details in the ML log.").arg(job.arguments.value(0)));
    for (const Job &failed : std::as_const(all)) {
        if (failed.done)
            failed.done(false, {});
    }
    if (!lane.process)
        runNext(laneIndex);
}

void MainWindow::runNext(int laneIndex)
{
    PythonLane &lane = m_lanes[laneIndex];
    if (lane.queue.isEmpty()) {
        // What ran changed what the view would hold, or only details of it.
        if (lane.refreshAfter)
            refresh(false);
        else
            reload();
        lane.refreshAfter = false;
        if (m_languagePending && !pythonBusy()) {
            m_languagePending = false;
            QTimer::singleShot(0, this, &MainWindow::languageChanged);
        }
        return;
    }
    const Job job = lane.queue.takeFirst();
    if (!keepsTheView(job.arguments))
        lane.refreshAfter = true;
    lane.output.clear();
    lane.decoder.resetState();
    QProcess *process = new QProcess(this);
    lane.process = process;
    process->setWorkingDirectory(Library::mlDirectory());
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setProcessEnvironment(pythonEnvironment());
    connect(process, &QProcess::readyRead, this, [this, process, laneIndex]() {
        const QString text = m_lanes[laneIndex].decoder.decode(process->readAll());
        m_lanes[laneIndex].output += text;
        m_log->appendPlainText(text.trimmed());
    });
    // A process that did not start does not finish either. Queued: this may
    // come from within start().
    connect(process, &QProcess::errorOccurred, this, [this, process, job, laneIndex](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && m_lanes[laneIndex].process == process)
            couldNotStart(laneIndex, job);
    }, Qt::QueuedConnection);
    connect(process, &QProcess::finished, this, [this, process, job, laneIndex](int code, QProcess::ExitStatus status) {
        PythonLane &done = m_lanes[laneIndex];
        process->deleteLater();
        done.process = nullptr;
        const bool ok = status == QProcess::NormalExit && code == 0;
        const QString command = job.arguments.value(0);
        if (job.done) {
            job.done(ok, done.output);
        } else if (!ok) {
            statusBar()->showMessage(tr("“%1” failed - details in the ML log.").arg(command));
        } else if (done.queue.isEmpty() && !pythonBusy()) {
            statusBar()->showMessage(tr("Done."), 4000);
        }
        if (!ok) {
            if (QDockWidget *dock = findChild<QDockWidget *>(QStringLiteral("mlLogDock")))
                dock->show();
            // A failed step stops the steps behind it; saves and copies do
            // not, nor the optional ones: without PyTorch "embed" fails, and
            // "train" still has the tags; without Danbooru "learn-tags"
            // fails, and "fetch" still has the sites.
            const bool optional = command == QLatin1String("embed") || command == QLatin1String("learn-tags");
            if (!keepsTheView(job.arguments) && !optional) {
                done.queue.erase(std::remove_if(done.queue.begin(), done.queue.end(),
                                                [](const Job &waiting) { return !keepsTheView(waiting.arguments); }),
                                 done.queue.end());
            }
        }
        // What was done with the result may have started the next one.
        if (!m_lanes[laneIndex].process)
            runNext(laneIndex);
    });
    const QStringList python = Library::pythonCommand();
    const QStringList arguments = python.mid(1) + QStringList{QStringLiteral("-m"), QStringLiteral("hoard_ml")}
        + job.arguments;
    m_log->appendPlainText(QStringLiteral("$ ") + (QStringList{python.first()} + arguments).join(QLatin1Char(' ')));
    if (!keepsTheView(job.arguments))
        statusBar()->showMessage(tr("Python: %1…").arg(job.arguments.value(0)));
    process->start(python.first(), arguments);
}
