// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "MainWindow.h"
#include "Library.h"
#include "MasonryView.h"
#include "Ranker.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScrollBar>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace {

constexpr int kSimilarCount = 60;
constexpr int kUndoMs = 8000;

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

} // namespace

MainWindow::MainWindow(const QString &databasePath, QWidget *parent)
    : QMainWindow(parent),
      m_databasePath(databasePath),
      m_board(new MasonryView(this)),
      m_title(new QLabel(this)),
      m_backButton(new QToolButton(this)),
      m_undoButton(new QToolButton(this)),
      m_undoTimer(new QTimer(this)),
      m_log(new QPlainTextEdit(this))
{
    setWindowTitle(QStringLiteral("HOARD"));
    setWindowIcon(QIcon::fromTheme(QString::fromLatin1(Library::kAppId),
                                   QIcon(QStringLiteral(":/icons/io.gitlab.re_v0.Hoard.svg"))));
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
    })->setToolTip(tr("Adds what is new in the library, searches Danbooru for your most typical "
                      "tags, makes the vectors and trains the model again"));
    toolbar->addAction(tr("Learn again"), this, [this]() { runPython({{QStringLiteral("train")}}); })
        ->setToolTip(tr("Trains the taste model on what you keep, like and turn down"));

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
    menuButton->setObjectName(QStringLiteral("primaryMenu"));
    menuButton->setIcon(QIcon::fromTheme(QStringLiteral("open-menu-symbolic"), QIcon::fromTheme(QStringLiteral("open-menu"))));
    if (menuButton->icon().isNull())
        menuButton->setText(QStringLiteral("☰"));
    menuButton->setToolTip(tr("Main menu"));
    menuButton->setPopupMode(QToolButton::InstantPopup);
    auto *primary = new QMenu(menuButton);
    primary->addAction(tr("Synchronise with the library"), this, &MainWindow::synchronize);
    primary->addSeparator();
    primary->addAction(tr("Library folder…"), this, &MainWindow::chooseLibraryFolder);
    QAction *blairqt = primary->addAction(tr("Use B.LAIR_QT's library"), this, &MainWindow::useBlairqtLibrary);
    blairqt->setCheckable(true);
    primary->addAction(tr("Folder for saved pictures…"), this, &MainWindow::chooseSaveFolder);
    QAction *saveToBlairqt = primary->addAction(tr("Save into B.LAIR_QT's download folder"), this, [this]() {
        Library::setSaveFolder({});
        statusBar()->showMessage(tr("Saving into %1").arg(QDir::toNativeSeparators(Library::saveFolder())));
    });
    saveToBlairqt->setCheckable(true);
    primary->addSeparator();
    QMenu *languages = primary->addMenu(tr("Language"));
    auto *languageGroup = new QActionGroup(languages);
    const QList<QPair<QString, QString>> choices{
        {QString(), tr("As the system")}, {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("pl"), QStringLiteral("Polski")}};
    for (const auto &[code, name] : choices) {
        QAction *choice = languages->addAction(name, this, [this, code]() { chooseLanguage(code); });
        choice->setCheckable(true);
        choice->setData(code);
        languageGroup->addAction(choice);
    }
    primary->addSeparator();
    primary->addAction(tr("About HOARD"), this, &MainWindow::showAbout);
    connect(primary, &QMenu::aboutToShow, this, [blairqt, saveToBlairqt, languageGroup]() {
        const bool hasBlairqt = QFileInfo(Library::blairqtDatabase()).isFile();
        blairqt->setEnabled(hasBlairqt);
        blairqt->setChecked(Library::source().kind == Library::Source::Kind::Blairqt);
        saveToBlairqt->setEnabled(hasBlairqt);
        saveToBlairqt->setChecked(hasBlairqt && !Library::hasOwnSaveFolder());
        for (QAction *choice : languageGroup->actions())
            choice->setChecked(choice->data().toString() == Library::language());
    });
    menuButton->setMenu(primary);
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

    connect(m_board, &MasonryView::pinActivated, this, &MainWindow::showSimilar);
    connect(m_board, &MasonryView::pinAction, this, &MainWindow::act);
    connect(m_board, &MasonryView::pinMenuRequested, this, &MainWindow::openMenu);

    if (!m_store.open(databasePath)) {
        statusBar()->showMessage(tr("Cannot open the database %1: %2").arg(databasePath, m_store.lastError()));
        return;
    }
    m_blacklist = Ranker::blairqtBlacklist(QStringLiteral("Danbooru"));
    showFeed();
    // Once the window is up: the library for the first time, or what
    // changed in it since.
    QTimer::singleShot(0, this, &MainWindow::firstStart);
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
    const Library::Source source = Library::source();
    if (source.kind != Library::Source::Kind::Missing && QFileInfo(Library::modelFile()).isFile())
        runPython({source.importCommand(), {QStringLiteral("embed")}}, false);
}

QList<QStringList> MainWindow::plan(bool fetchCandidates)
{
    Library::Source source = Library::source();
    if (source.kind == Library::Source::Kind::Missing) {
        const QString folder = askForFolder ? askForFolder() : QString();
        if (folder.isEmpty()) {
            statusBar()->showMessage(tr("Without a library there is nothing to learn from - choose a folder in the menu."));
            return {};
        }
        Library::setFolder(folder);
        source = Library::source();
    }
    QList<QStringList> commands{source.importCommand()};
    if (fetchCandidates)
        commands.append({QStringLiteral("fetch")});
    if (!QFileInfo(Library::modelFile()).isFile()) {
        if (!askToDownloadModel || !askToDownloadModel()) {
            statusBar()->showMessage(tr("Without the CLIP model pictures have no vectors - there is nothing to compare."));
            return {};
        }
        commands.append({QStringLiteral("fetch-model")});
    }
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

void MainWindow::chooseLibraryFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Library folder"), QDir::homePath());
    if (folder.isEmpty())
        return;
    Library::setFolder(folder);
    synchronize();
}

void MainWindow::useBlairqtLibrary()
{
    Library::setFolder({});
    synchronize();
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
    Library::setLanguage(code);
    const auto answer = QMessageBox::question(this, tr("Language"),
        tr("The language changes when HOARD starts again. Restart it now?"));
    if (answer == QMessageBox::Yes) {
        QProcess::startDetached(QCoreApplication::applicationFilePath(), QCoreApplication::arguments().mid(1));
        QCoreApplication::quit();
    }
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
                   "and finds more like them on Danbooru.</p>"
                   "<p>© 2026 re-v0 · Mozilla Public License 2.0</p>")
                    .arg(QStringLiteral(HOARD_VERSION)));
    box.setInformativeText(modelNotice()
        + tr("<p>The suggestions are previews from Danbooru; the pictures belong to their artists. "
             "HOARD adds the pictures you save to B.LAIR_QT's library and otherwise only reads it. "
             "Full licence notes: NOTICE.md.</p>"
             "<p>Library: %1<br>Saved pictures go to: %2</p>")
              .arg(Library::source().describe().toHtmlEscaped(),
                   QDir::toNativeSeparators(Library::saveFolder()).toHtmlEscaped()));
    box.exec();
}

QString MainWindow::describe(const Pin &pin) const
{
    return pin.postId.isEmpty() ? QFileInfo(pin.localPath).fileName()
                                : pin.source + QStringLiteral(" #") + pin.postId;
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
        m_title->setText(tr("For you"));
        empty = tr("Nothing to show yet.\n\nClick “Find new” to look for pictures like the ones in your library.");
        statusBar()->showMessage(m_store.taste().isValid()
            ? tr("%n suggestion(s); taste model, interests: %1", nullptr, int(items.size())).arg(m_store.interests().rows())
            : tr("%n suggestion(s); the taste model is not trained yet", nullptr, int(items.size())));
        break;
    }
    case Mode::Library:
        for (int i = 0; i < pins.size(); ++i) {
            if (pins.at(i).isLibrary())
                items.append(i);
        }
        m_title->setText(tr("Library"));
        empty = tr("The library is empty.\n\nHOARD takes pictures from B.LAIR_QT's library, "
                   "and without it from a folder you choose in the menu.");
        statusBar()->showMessage(tr("%n picture(s)", nullptr, int(items.size())));
        break;
    case Mode::Liked:
        for (int i = 0; i < pins.size(); ++i) {
            if (pins.at(i).verdict > 0)
                items.append(i);
        }
        m_title->setText(tr("Liked"));
        empty = tr("Nothing liked yet. Point at a picture and click ♥ (or press L).");
        statusBar()->showMessage(tr("%n liked", nullptr, int(items.size())));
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
        m_title->setText(tr("Like: %1").arg(describe(pin)));
        statusBar()->showMessage(tr("First the picture you clicked, then the most alike"));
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
        statusBar()->showMessage(tr("This picture has no vector yet - “Find new” makes it."));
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

void MainWindow::reload(bool keepPlace)
{
    const int scroll = m_board->verticalScrollBar()->value();
    // A picture shown as "like this" keeps its view if it is still there.
    const qint64 similarId = m_view.mode == Mode::Similar ? m_store.pins().at(m_view.pin).id : 0;
    // Pin indices change with the reload: the history would point elsewhere.
    m_store.reload();
    m_history.clear();
    m_blacklist = Ranker::blairqtBlacklist(QStringLiteral("Danbooru"));
    View view{m_view.mode, -1};
    if (view.mode == Mode::Similar) {
        view.pin = m_store.indexOfId(similarId);
        if (view.pin < 0 || m_store.pins().at(view.pin).vectorRow < 0)
            view = {Mode::Feed, -1};
    }
    display(view, false);
    if (keepPlace)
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
    if (verdict < 0 && !m_store.pins().at(pinIndex).isLibrary())
        m_board->removePin(pinIndex);
    else if (verdict <= 0 && m_view.mode == Mode::Liked)
        m_board->removePin(pinIndex);
    else
        m_board->refreshPin(pinIndex);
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
    const int index = m_store.indexOfId(m_undoId);
    m_undoId = 0;
    if (index < 0 || !m_store.setVerdict(index, m_undoVerdict))
        return;
    const QVector<View> history = m_history;
    reload(true);
    m_history = history;
    m_backButton->setEnabled(!m_history.isEmpty());
    statusBar()->showMessage(tr("It is back."));
}

void MainWindow::save(int pinIndex)
{
    const Pin &pin = m_store.pins().at(pinIndex);
    if (pin.isLibrary() || pin.postId.isEmpty())
        return;
    runPython({Library::saveCommand(pin.id)}, false);
    statusBar()->showMessage(tr("Saving %1 into %2…").arg(describe(pin), QDir::toNativeSeparators(Library::saveFolder())));
}

void MainWindow::copyPicture(int pinIndex)
{
    const Pin &pin = m_store.pins().at(pinIndex);
    QImageReader reader(pin.imagePath());
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull()) {
        statusBar()->showMessage(tr("Could not read %1").arg(QDir::toNativeSeparators(pin.imagePath())));
        return;
    }
    auto *data = new QMimeData;
    data->setImageData(image);
    if (!pin.localPath.isEmpty())
        data->setUrls({QUrl::fromLocalFile(pin.localPath)});
    data->setText(pin.postUrl.isEmpty() ? pin.localPath : pin.postUrl);
    QGuiApplication::clipboard()->setMimeData(data);
    statusBar()->showMessage(pin.localPath.isEmpty()
        ? tr("Copied the preview (%1 × %2); “Save to the library” gets the original").arg(image.width()).arg(image.height())
        : tr("Copied the picture (%1 × %2)").arg(image.width()).arg(image.height()), 4000);
}

void MainWindow::openMenu(int pinIndex, const QPoint &globalPos)
{
    const Pin pin = m_store.pins().at(pinIndex);
    QMenu menu(this);
    if (pin.verdict <= 0)
        menu.addAction(tr("Like"), this, [this, pinIndex]() { judge(pinIndex, 1); })->setShortcut(Qt::Key_L);
    if (pin.verdict >= 0 && !pin.isLibrary())
        menu.addAction(tr("Not for me"), this, [this, pinIndex]() { judge(pinIndex, -1); })->setShortcut(Qt::Key_X);
    if (pin.verdict != 0)
        menu.addAction(tr("Take back the verdict"), this, [this, pinIndex]() { judge(pinIndex, 0); });
    menu.addAction(tr("More like this"), this, [this, pinIndex]() { showSimilar(pinIndex); });
    menu.addSeparator();
    if (!pin.isLibrary() && !pin.postId.isEmpty())
        menu.addAction(tr("Save to the library"), this, [this, pinIndex]() { save(pinIndex); })->setShortcut(Qt::Key_S);
    menu.addAction(tr("Copy the picture"), this, [this, pinIndex]() { copyPicture(pinIndex); })->setShortcut(QKeySequence::Copy);
    if (!pin.postUrl.isEmpty()) {
        menu.addAction(tr("Copy the post's address"), this, [url = pin.postUrl]() {
            QGuiApplication::clipboard()->setText(url);
        });
    }
    if (!pin.localPath.isEmpty()) {
        menu.addAction(tr("Copy the file's path"), this, [path = pin.localPath]() {
            QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path));
        });
    }
    menu.addSeparator();
    if (!pin.postUrl.isEmpty()) {
        menu.addAction(tr("Open the post in the browser"), this, [url = pin.postUrl]() {
            QDesktopServices::openUrl(QUrl(url));
        });
    }
    if (!pin.localPath.isEmpty()) {
        menu.addAction(tr("Open the file"), this, [path = pin.localPath]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
        menu.addAction(tr("Show in the folder"), this, [path = pin.localPath]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
        });
    }
    if (!pin.tags.isEmpty()) {
        menu.addSeparator();
        QAction *tags = menu.addAction(pin.tags.left(120) + (pin.tags.size() > 120 ? QStringLiteral("…") : QString()));
        tags->setEnabled(false);
    }
    menu.exec(globalPos);
}

void MainWindow::runPython(const QList<QStringList> &commands, bool showLog)
{
    if (pythonHook) {
        pythonHook(commands);
        return;
    }
    m_pythonQueue.append(commands);
    if (showLog) {
        if (QDockWidget *dock = findChild<QDockWidget *>(QStringLiteral("mlLogDock")))
            dock->show();
    }
    if (!m_python)
        runNextPython();
}

void MainWindow::runNextPython()
{
    if (m_pythonQueue.isEmpty()) {
        reload(true);
        return;
    }
    const QStringList arguments = m_pythonQueue.takeFirst();
    const QString command = arguments.join(QLatin1Char(' '));
    m_python = new QProcess(this);
    m_python->setWorkingDirectory(Library::mlDirectory());
    m_python->setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // The Python half writes into the database this window reads.
    env.insert(QStringLiteral("HOARD_DB"), m_databasePath);
    env.insert(QStringLiteral("HOARD_CACHE"), Library::cacheDirectory());
    env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    m_python->setProcessEnvironment(env);
    connect(m_python, &QProcess::readyRead, this, [this]() {
        m_log->appendPlainText(QString::fromUtf8(m_python->readAll()).trimmed());
    });
    connect(m_python, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            m_log->appendPlainText(tr("python3 could not be started: %1").arg(m_python->errorString()));
    });
    connect(m_python, &QProcess::finished, this, [this, arguments](int code, QProcess::ExitStatus status) {
        m_python->deleteLater();
        m_python = nullptr;
        const bool saving = arguments.value(0) == QLatin1String("save");
        if (status != QProcess::NormalExit || code != 0) {
            // A failed save does not stop what waits behind it.
            if (!saving)
                m_pythonQueue.clear();
            statusBar()->showMessage(saving ? tr("Saving failed - details in the ML log.")
                                            : tr("“%1” failed - details in the ML log.").arg(arguments.value(0)));
            if (QDockWidget *dock = findChild<QDockWidget *>(QStringLiteral("mlLogDock")))
                dock->show();
            if (m_pythonQueue.isEmpty())
                reload(true);
            else
                runNextPython();
            return;
        }
        if (saving)
            statusBar()->showMessage(tr("Saved to the library."), 4000);
        else if (m_pythonQueue.isEmpty())
            statusBar()->showMessage(tr("Done."), 4000);
        runNextPython();
    });
    m_log->appendPlainText(QStringLiteral("$ python3 -m hoard_ml ") + command);
    if (arguments.value(0) != QLatin1String("save"))
        statusBar()->showMessage(tr("Python: %1…").arg(arguments.value(0)));
    m_python->start(QStringLiteral("python3"), QStringList{QStringLiteral("-m"), QStringLiteral("hoard_ml")} + arguments);
}
