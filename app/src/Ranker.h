// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "Pin.h"

#include <QHash>
#include <QSet>
#include <QStringList>
#include <QString>
#include <QVector>

#include <vector>

// The arithmetic behind the board. No Qt widgets, no database: everything
// here works on plain vectors and is tested on its own.
namespace Ranker {

// Vectors are L2-normalised, so this is their cosine similarity.
float dot(const float *a, const float *b, int dim);

// The k rows most similar to `row`, most similar first, `row` left out.
QVector<int> similar(const Matrix &vectors, int row, int k);
// The k rows closest to a vector of the same space (a description's).
QVector<int> nearest(const Matrix &vectors, const std::vector<float> &query, int k);

// Tags that keep a picture off the board: everywhere, and per site.
struct Blacklist {
    QSet<QString> global;
    QHash<QString, QSet<QString>> perSource;

    Blacklist() = default;
    // A plain set is a blacklist for every site.
    Blacklist(const QSet<QString> &tags) : global(tags) {}
    bool isEmpty() const { return global.isEmpty() && perSource.isEmpty(); }
    QSet<QString> forSource(const QString &source) const { return global + perSource.value(source); }
};

struct FeedItem {
    int pin = 0;          // index into the pins
    float score = 0.0f;   // what the order is based on
    int interest = -1;    // the nearest cluster, -1 without clusters
    bool exploration = false;
};

struct FeedInput {
    const QVector<Pin> *pins = nullptr;
    const Matrix *vectors = nullptr;
    const Taste *taste = nullptr;
    const Matrix *interests = nullptr;
    Blacklist blacklist;
    // A candidate this close to something already kept is the same picture
    // (another site, another size) and is left out - by CLIP's vectors
    // (pins' clipRow), when the add-on made them: two pictures with the same
    // tags are not the same picture.
    const Matrix *duplicates = nullptr;
    float duplicateThreshold = 0.95f;
    // Every n-th place goes to something the model is less sure about, so
    // the feed does not close in on what it already knows. 0 turns it off.
    int exploreEvery = 5;
    quint32 seed = 1;
};

// The "for you" order: candidates nobody has judged, without blacklisted
// tags and without copies of what is kept, ranked by the taste model and by
// closeness to the user's interests, taking turns between the interests.
QVector<FeedItem> feed(const FeedInput &input);

// The blacklist as B.LAIR_QT keeps it (global plus per source), read from
// its settings file. Empty when there is none.
QSet<QString> blairqtBlacklist(const QString &source, const QString &settingsPath = {});
// All of B.LAIR_QT's blacklist - global and every site's - plus `extra`
// tags for every site (HOARD's own).
Blacklist loadBlacklist(const QStringList &extra = {}, const QString &settingsPath = {});

bool isBlacklisted(const Pin &pin, const Blacklist &blacklist);

// The tags closest to a picture's tags in the tag network - its own left
// out - closest first. A rare tag weighs more than a common one, as in
// tagnet.py's picture_vector().
QStringList relatedTags(const TagNet &net, const QStringList &tags, int count);

} // namespace Ranker
