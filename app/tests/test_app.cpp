// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Tests of the C++ half: the layout, the ranking, the database as the
// Python half writes it, and the window driven offscreen. No network.
#include "MainWindow.h"
#include "MasonryView.h"
#include "PinStore.h"
#include "Ranker.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QScrollBar>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUuid>
#include <cmath>
#include <functional>
#include <iostream>
#include <random>

namespace {

int failures = 0;

void begin(const char *name)
{
    std::cout << "\n== " << name << "\n";
}

void check(const char *name, bool ok, const QString &detail = {})
{
    if (!ok)
        ++failures;
    std::cout << (ok ? "  pass  " : "  FAIL  ") << name;
    if (!detail.isEmpty())
        std::cout << "  [" << qPrintable(detail) << "]";
    std::cout << "\n";
}

bool waitFor(int ms, const std::function<bool()> &done)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

// A unit vector pointing mostly along `axis`, a little off in other ways.
std::vector<float> unit(int dim, int axis, float spread, std::mt19937 &random)
{
    std::normal_distribution<float> noise(0.0f, spread);
    std::vector<float> v(static_cast<size_t>(dim));
    for (int i = 0; i < dim; ++i)
        v[size_t(i)] = (i == axis ? 1.0f : 0.0f) + noise(random);
    float norm = 0.0f;
    for (float x : v)
        norm += x * x;
    norm = std::sqrt(norm);
    for (float &x : v)
        x /= norm;
    return v;
}

void testLayout()
{
    begin("Masonry layout");
    const auto layout = Masonry::place({QSize(100, 100), QSize(100, 200), QSize(100, 50), QSize(0, 0),
                                        QSize(100, 100)}, 3 * 236 + 4 * 14, 236, 14);
    check("three columns fit", layout.columns == 3, QString::number(layout.columns));
    check("the first row fills the columns left to right",
          layout.cards[0].x() == 14 && layout.cards[1].x() == 14 + 250 && layout.cards[2].x() == 14 + 500);
    check("heights follow the proportions", layout.cards[0].height() == 236 && layout.cards[1].height() == 472
              && layout.cards[2].height() == 118, QString::number(layout.cards[2].height()));
    check("the next card goes under the shortest column",
          layout.cards[3].x() == layout.cards[2].x() && layout.cards[3].y() == 14 + 118 + 14);
    check("an unknown size is a square", layout.cards[3].height() == 236);
    check("then under the next shortest", layout.cards[4].x() == layout.cards[0].x());
    // Columns end at 14+236+14+236+14 (two squares), 14+472+14, 14+118+14+236+14.
    check("the height covers the tallest column", layout.height == 514, QString::number(layout.height));

    const auto extreme = Masonry::place({QSize(100, 1000), QSize(1000, 10)}, 600, 236, 14);
    check("towers and slivers are clamped", extreme.cards[0].height() == int(extreme.columnWidth * 2.5 + 0.5)
              && extreme.cards[1].height() == int(extreme.columnWidth * 0.4 + 0.5));
    const auto narrow = Masonry::place({QSize(10, 10)}, 100, 236, 14);
    check("a narrow window still has one column", narrow.columns == 1 && narrow.columnWidth > 0);
}

// pins and vectors for the ranking tests: kept images along axes 0 and 1
// (two interests), candidates along 0, 1 and 2 (the third nobody keeps).
struct World {
    QVector<Pin> pins;
    Matrix vectors;
    Matrix interests;
    Taste taste;

    int add(const QString &kind, const std::vector<float> &v, const QString &tags = {})
    {
        Pin pin;
        pin.id = pins.size() + 1;
        pin.kind = kind;
        pin.tags = tags;
        pin.vectorRow = vectors.rows();
        if (vectors.dim == 0)
            vectors.dim = int(v.size());
        vectors.append(v.data());
        pins.append(pin);
        return int(pins.size() - 1);
    }
};

World makeWorld()
{
    World w;
    std::mt19937 random(7);
    const int dim = 16;
    for (int i = 0; i < 6; ++i)
        w.add(QStringLiteral("library"), unit(dim, 0, 0.05f, random));
    for (int i = 0; i < 3; ++i)
        w.add(QStringLiteral("library"), unit(dim, 1, 0.05f, random));
    for (int axis : {0, 1, 2}) {
        for (int i = 0; i < 6; ++i)
            w.add(QStringLiteral("candidate"), unit(dim, axis, 0.3f, random), QStringLiteral("axis_%1").arg(axis));
    }
    w.interests.dim = dim;
    for (int axis : {0, 1}) {
        std::vector<float> c(size_t(dim), 0.0f);
        c[size_t(axis)] = 1.0f;
        w.interests.append(c.data());
    }
    // A taste model that likes axis 0 and 1 and dislikes axis 2.
    w.taste.weights.assign(size_t(dim), 0.0f);
    w.taste.weights[0] = 4.0f;
    w.taste.weights[1] = 4.0f;
    w.taste.weights[2] = -4.0f;
    w.taste.bias = -1.0f;
    return w;
}

Ranker::FeedInput inputFor(const World &w)
{
    Ranker::FeedInput input;
    input.pins = &w.pins;
    input.vectors = &w.vectors;
    input.taste = &w.taste;
    input.interests = &w.interests;
    return input;
}

void testRanking()
{
    begin("Similar pictures and the feed");
    World w = makeWorld();

    const QVector<int> near = Ranker::similar(w.vectors, w.pins[0].vectorRow, 5);
    check("the most similar are the same kind", near.size() == 5 && near[0] < 6, QString::number(near.value(0)));
    check("the picture itself is not its own neighbour", !near.contains(w.pins[0].vectorRow));
    check("a row out of range gives nothing", Ranker::similar(w.vectors, 999, 5).isEmpty());

    Ranker::FeedInput input = inputFor(w);
    input.exploreEvery = 0;
    const QVector<Ranker::FeedItem> feed = Ranker::feed(input);
    bool onlyCandidates = true;
    for (const auto &item : feed)
        onlyCandidates = onlyCandidates && !w.pins[item.pin].isLibrary();
    check("only candidates are offered", onlyCandidates && feed.size() == 18, QString::number(feed.size()));
    check("the interests take turns", feed.size() > 2 && feed[0].interest != feed[1].interest);
    int firstDisliked = -1;
    for (int i = 0; i < feed.size(); ++i) {
        if (w.pins[feed[i].pin].tags == QLatin1String("axis_2")) {
            firstDisliked = i;
            break;
        }
    }
    check("what the taste model dislikes comes later", firstDisliked >= 8, QString::number(firstDisliked));

    // Judged pictures are not offered again.
    w.pins[9].verdict = -1;
    w.pins[10].verdict = 1;
    const auto afterVerdicts = Ranker::feed(inputFor(w));
    bool judgedLeft = false;
    for (const auto &item : afterVerdicts)
        judgedLeft = judgedLeft || item.pin == 9 || item.pin == 10;
    check("judged pictures leave the feed", !judgedLeft && afterVerdicts.size() == 16);

    // Exploration takes every fifth place, from the lower half.
    Ranker::FeedInput exploring = inputFor(w);
    exploring.exploreEvery = 5;
    const auto explored = Ranker::feed(exploring);
    check("every fifth is exploration", explored.size() >= 10 && explored[4].exploration && explored[9].exploration
              && !explored[0].exploration);
    QSet<int> unique;
    for (const auto &item : explored)
        unique.insert(item.pin);
    check("nothing is offered twice", unique.size() == explored.size());
    check("the same input gives the same order", Ranker::feed(exploring).size() == explored.size()
              && Ranker::feed(exploring)[3].pin == explored[3].pin);

    // A copy of something kept is not a suggestion.
    World copies = makeWorld();
    const std::vector<float> kept(copies.vectors.row(0), copies.vectors.row(0) + copies.vectors.dim);
    const int copy = copies.add(QStringLiteral("candidate"), kept);
    bool copyOffered = false;
    for (const auto &item : Ranker::feed(inputFor(copies)))
        copyOffered = copyOffered || item.pin == copy;
    check("a copy of a kept picture is left out", !copyOffered);

    // The blacklist, on tags, ignoring case.
    Ranker::FeedInput blocked = inputFor(w);
    blocked.blacklist = {QStringLiteral("axis_0")};
    bool blockedOffered = false;
    for (const auto &item : Ranker::feed(blocked))
        blockedOffered = blockedOffered || w.pins[item.pin].tags == QLatin1String("axis_0");
    check("blacklisted tags are left out", !blockedOffered);
    Pin upper;
    upper.tags = QStringLiteral("Axis_0 other");
    check("the blacklist ignores case", Ranker::isBlacklisted(upper, {QStringLiteral("axis_0")}));

    // No model and no interests yet: the feed still works.
    World bare = makeWorld();
    Taste none;
    Matrix noInterests;
    Ranker::FeedInput untrained = inputFor(bare);
    untrained.taste = &none;
    untrained.interests = &noInterests;
    check("without a model everything is still offered", Ranker::feed(untrained).size() == 18);

    Taste t;
    t.weights = {1.0f, 0.0f};
    t.bias = 0.0f;
    const float x[] = {0.0f, 1.0f};
    check("the taste score is a sigmoid", std::abs(t.score(x) - 0.5f) < 1e-6f);
}

void testBlacklistFile()
{
    begin("B.LAIR_QT's blacklist");
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("blairqt.conf"));
    QFile file(path);
    check("settings written", file.open(QIODevice::WriteOnly)
              && file.write("[blacklist]\nglobal=ai-generated, AI_art\n\n[blacklistPerSource]\nDanbooru=wip\n"
                            "Safebooru=other\n") > 0);
    file.close();
    const QSet<QString> tags = Ranker::blairqtBlacklist(QStringLiteral("Danbooru"), path);
    check("global and per source, lower case",
          tags == QSet<QString>{QStringLiteral("ai-generated"), QStringLiteral("ai_art"), QStringLiteral("wip")},
          QStringList(tags.begin(), tags.end()).join(QLatin1Char(',')));
    check("a missing file is no blacklist",
          Ranker::blairqtBlacklist(QStringLiteral("Danbooru"), dir.filePath(QStringLiteral("none.conf"))).isEmpty());
}

QByteArray blob(const std::vector<float> &values)
{
    return QByteArray(reinterpret_cast<const char *>(values.data()), qsizetype(values.size() * sizeof(float)));
}

// Fills a database the way the Python half does.
struct FakeMl {
    QString connection = QUuid::createUuid().toString();
    QSqlDatabase db;

    explicit FakeMl(const QString &path)
    {
        db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(path);
        db.open();
    }
    ~FakeMl()
    {
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
    }
    qint64 image(const QString &kind, const QString &path, int w, int h, const std::vector<float> &vector,
                 const QString &tags = {})
    {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("INSERT INTO images (kind, source, post_id, local_path, thumb_path, width, height,"
                                 " tags, added_at) VALUES (?, 'Danbooru', ?, ?, ?, ?, ?, ?, 'now')"));
        q.addBindValue(kind);
        q.addBindValue(QFileInfo(path).baseName());
        q.addBindValue(kind == QLatin1String("library") ? path : QVariant(QMetaType(QMetaType::QString)));
        q.addBindValue(kind == QLatin1String("candidate") ? path : QVariant(QMetaType(QMetaType::QString)));
        q.addBindValue(w);
        q.addBindValue(h);
        // As Python writes it: "" for no tags, never NULL.
        q.addBindValue(tags.isNull() ? QString(QLatin1String("")) : tags);
        if (!q.exec())
            check("fake image inserted", false, q.lastError().text());
        const qint64 id = q.lastInsertId().toLongLong();
        if (!vector.empty()) {
            q.prepare(QStringLiteral("INSERT INTO embeddings VALUES (?, 'clip-vit-b32', ?)"));
            q.addBindValue(id);
            q.addBindValue(blob(vector));
            if (!q.exec())
                check("fake vector inserted", false, q.lastError().text());
        }
        return id;
    }
};

QString picture(const QTemporaryDir &dir, const QString &name, const QSize &size, const QColor &colour)
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(colour);
    const QString path = dir.filePath(name);
    image.save(path);
    return path;
}

void testStore()
{
    begin("The database as the Python half writes it");
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("pins.sqlite3"));

    {
        PinStore empty;
        const bool opened = empty.open(path);
        check("a new database is created with the schema", opened, empty.lastError());
        check("and holds nothing", empty.pins().isEmpty() && !empty.taste().isValid());
    }

    {
        FakeMl ml(path);
        ml.image(QStringLiteral("library"), QStringLiteral("/kept.png"), 300, 400, {1.0f, 0.0f, 0.0f}, QStringLiteral("a b"));
        const qint64 candidate = ml.image(QStringLiteral("candidate"), QStringLiteral("/thumb.jpg"), 360, 270, {0.0f, 1.0f, 0.0f});
        ml.image(QStringLiteral("candidate"), QStringLiteral("/novector.jpg"), 100, 100, {});
        QSqlQuery q(ml.db);
        q.prepare(QStringLiteral("INSERT INTO taste VALUES ('clip-vit-b32', ?, 0.25, 1, 1, 'now')"));
        q.addBindValue(blob({0.5f, -0.5f, 0.0f}));
        q.exec();
        q.prepare(QStringLiteral("INSERT INTO clusters VALUES ('clip-vit-b32', 0, ?, 3)"));
        q.addBindValue(blob({1.0f, 0.0f, 0.0f}));
        q.exec();
        q.prepare(QStringLiteral("INSERT INTO feedback VALUES (?, 1, 'now')"));
        q.addBindValue(candidate);
        q.exec();
    }

    PinStore store;
    const bool reopened = store.open(path);
    check("it opens again", reopened, store.lastError());
    check("every image is read", store.pins().size() == 3, QString::number(store.pins().size()));
    if (store.pins().size() != 3)
        return;
    check("newest first", store.pins().first().localPath.isEmpty() && store.pins().last().localPath == QLatin1String("/kept.png"));
    check("vectors as numpy wrote them", store.vectors().dim == 3 && store.vectors().rows() == 2
              && store.vectors().row(store.pins().last().vectorRow)[0] == 1.0f);
    check("an image without a vector has no row", store.pins().first().vectorRow == -1);
    check("rows lead back to pins", store.pinOfRow(store.pins().last().vectorRow) == 2);
    check("the taste model is read", store.taste().isValid() && store.taste().bias == 0.25f
              && store.taste().weights[1] == -0.5f);
    check("and the interests", store.interests().rows() == 1 && store.interests().dim == 3);
    check("a like is read", store.pins().at(1).verdict == 1);
    check("width and height are read", store.pins().last().width == 300 && store.pins().last().height == 400);

    check("a verdict is written", store.setVerdict(2, -1) && store.pins().at(2).verdict == -1);
    check("and cleared", store.setVerdict(1, 0) && store.pins().at(1).verdict == 0);
    PinStore again;
    again.open(path);
    check("and both last", again.pins().at(2).verdict == -1 && again.pins().at(1).verdict == 0);
}

void testWindow()
{
    begin("The window, offscreen");
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("pins.sqlite3"));
    {
        PinStore create;
        create.open(path);
    }
    std::mt19937 random(3);
    {
        FakeMl ml(path);
        for (int i = 0; i < 6; ++i) {
            ml.image(QStringLiteral("library"), picture(dir, QStringLiteral("k%1.png").arg(i), QSize(60, 80), Qt::red),
                     60, 80, unit(8, 0, 0.05f, random));
        }
        for (int i = 0; i < 10; ++i) {
            ml.image(QStringLiteral("candidate"), picture(dir, QStringLiteral("c%1.png").arg(i), QSize(80, 60), Qt::blue),
                     80, 60, unit(8, i % 2, 0.3f, random), i == 3 ? QStringLiteral("blocked_tag") : QString());
        }
    }

    // B.LAIR_QT's blacklist, in the test-mode config folder.
    const QString blairqtConf = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/blairqt/blairqt.conf");
    QDir().mkpath(QFileInfo(blairqtConf).absolutePath());
    QFile conf(blairqtConf);
    check("test blacklist written", conf.open(QIODevice::WriteOnly) && conf.write("[blacklist]\nglobal=blocked_tag\n") > 0);
    conf.close();

    MainWindow window(path);
    window.resize(1000, 800);
    window.show();
    MasonryView *board = window.board();
    check("it opens on the feed", window.mode() == MainWindow::Mode::Feed);
    check("with every candidate but the blacklisted one", board->items().size() == 9,
          QString::number(board->items().size()));
    check("laid out in columns", board->layout().columns >= 3, QString::number(board->layout().columns));
    const bool painted = waitFor(3000, [board]() { return !board->grab().isNull(); });
    check("it paints", painted);

    const int first = board->items().first();
    window.showSimilar(first);
    check("a click shows similar pictures", window.mode() == MainWindow::Mode::Similar
              && board->items().first() == first && board->items().size() == 15, QString::number(board->items().size()));
    bool blockedShown = false;
    for (const int index : board->items())
        blockedShown = blockedShown || window.store().pins().at(index).tags == QLatin1String("blocked_tag");
    check("the blacklist applies there too", !blockedShown);
    window.goBack();
    check("and back returns to the feed", window.mode() == MainWindow::Mode::Feed);

    window.showLibrary();
    check("the library shows what is kept", board->items().size() == 6);
    window.showLiked();
    check("nothing liked yet", board->items().isEmpty());

    window.showFeed();
    const int disliked = board->items().first();
    QMetaObject::invokeMethod(&window, [&window, disliked]() {
        window.store().setVerdict(disliked, -1);
    });
    window.reload();
    check("\"not for me\" leaves the feed", !board->items().contains(disliked) && board->items().size() == 8);
    QFile::remove(blairqtConf);
    check("a hit test finds the card under a point",
          board->pinAt(board->layout().cards.first().center()) == board->items().first());
}

} // namespace

int main(int argc, char **argv)
{
    // Unbuffered: a crash still shows the last check that ran.
    std::cout << std::unitbuf;
    // Settings and config in a throwaway place: the real B.LAIR_QT
    // blacklist must not decide what the tests see.
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("pinfeed-tests"));
    testLayout();
    testRanking();
    testBlacklistFile();
    testStore();
    testWindow();
    std::cout << (failures ? "\nFAILED checks: " : "\nall checks passed: ") << failures << "\n";
    return failures == 0 ? 0 : 1;
}
