// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "Ranker.h"
#include "Library.h"

#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <map>
#include <random>

float Taste::score(const float *x) const
{
    float sum = bias;
    for (size_t i = 0; i < weights.size(); ++i)
        sum += weights[i] * x[i];
    return 1.0f / (1.0f + std::exp(-sum));
}

namespace Ranker {

float dot(const float *a, const float *b, int dim)
{
    float sum = 0.0f;
    for (int i = 0; i < dim; ++i)
        sum += a[i] * b[i];
    return sum;
}

QVector<int> similar(const Matrix &vectors, int row, int k)
{
    if (row < 0 || row >= vectors.rows() || k <= 0)
        return {};
    std::vector<std::pair<float, int>> scored;
    scored.reserve(size_t(vectors.rows()));
    const float *target = vectors.row(row);
    for (int r = 0; r < vectors.rows(); ++r) {
        if (r != row)
            scored.emplace_back(dot(target, vectors.row(r), vectors.dim), r);
    }
    const size_t keep = std::min(scored.size(), size_t(k));
    std::partial_sort(scored.begin(), scored.begin() + qsizetype(keep), scored.end(),
                      [](const auto &a, const auto &b) { return a.first > b.first; });
    QVector<int> rows;
    for (size_t i = 0; i < keep; ++i)
        rows.append(scored[i].second);
    return rows;
}

QVector<int> nearest(const Matrix &vectors, const std::vector<float> &query, int k)
{
    if (int(query.size()) != vectors.dim || k <= 0)
        return {};
    std::vector<std::pair<float, int>> scored;
    scored.reserve(size_t(vectors.rows()));
    for (int r = 0; r < vectors.rows(); ++r)
        scored.emplace_back(dot(query.data(), vectors.row(r), vectors.dim), r);
    const size_t keep = std::min(scored.size(), size_t(k));
    std::partial_sort(scored.begin(), scored.begin() + qsizetype(keep), scored.end(),
                      [](const auto &a, const auto &b) { return a.first > b.first; });
    QVector<int> rows;
    for (size_t i = 0; i < keep; ++i)
        rows.append(scored[i].second);
    return rows;
}

bool isBlacklisted(const Pin &pin, const Blacklist &blacklist)
{
    if (blacklist.isEmpty())
        return false;
    const QSet<QString> &global = blacklist.global;
    const auto site = blacklist.perSource.constFind(pin.source);
    const QStringList tags = pin.tags.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &tag : tags) {
        const QString lower = tag.toLower();
        if (global.contains(lower) || (site != blacklist.perSource.constEnd() && site->contains(lower)))
            return true;
    }
    return false;
}

QVector<FeedItem> feed(const FeedInput &input)
{
    const QVector<Pin> &pins = *input.pins;
    const Matrix &vectors = *input.vectors;
    const int dim = vectors.dim;

    const Matrix *same = input.duplicates && input.duplicates->rows() > 0 ? input.duplicates : nullptr;
    QVector<int> keptRows;
    for (const Pin &pin : pins) {
        if (same && pin.clipRow >= 0 && (pin.isLibrary() || pin.verdict > 0))
            keptRows.append(pin.clipRow);
    }
    const bool haveInterests = input.interests && input.interests->rows() > 0 && input.interests->dim == dim;
    const bool haveTaste = input.taste && input.taste->isValid() && int(input.taste->weights.size()) == dim;

    QVector<FeedItem> candidates;
    for (int i = 0; i < pins.size(); ++i) {
        const Pin &pin = pins.at(i);
        if (pin.isLibrary() || pin.verdict != 0 || pin.vectorRow < 0 || isBlacklisted(pin, input.blacklist))
            continue;
        const float *x = vectors.row(pin.vectorRow);

        bool duplicate = false;
        if (same && pin.clipRow >= 0) {
            const float *seen = same->row(pin.clipRow);
            for (const int kept : std::as_const(keptRows)) {
                if (dot(seen, same->row(kept), same->dim) >= input.duplicateThreshold) {
                    duplicate = true;
                    break;
                }
            }
        }
        if (duplicate)
            continue;

        FeedItem item;
        item.pin = i;
        float closeness = 0.0f;
        if (haveInterests) {
            float best = -2.0f;
            for (int c = 0; c < input.interests->rows(); ++c) {
                const float s = dot(x, input.interests->row(c), dim);
                if (s > best) {
                    best = s;
                    item.interest = c;
                }
            }
            closeness = best;
        }
        // Closeness to an interest and the taste score (0 to 1) both count.
        const float tasteScore = haveTaste ? input.taste->score(x) : 0.5f;
        item.score = 0.6f * tasteScore + 0.4f * closeness;
        candidates.append(item);
    }

    // One queue per interest, best first; the interests take turns.
    std::map<int, QVector<FeedItem>> queues;
    for (const FeedItem &item : std::as_const(candidates))
        queues[item.interest].append(item);
    for (auto &[interest, queue] : queues) {
        std::stable_sort(queue.begin(), queue.end(),
                         [](const FeedItem &a, const FeedItem &b) { return a.score > b.score; });
    }

    // The exploration picks come from the lower half of everything.
    QVector<FeedItem> byScore = candidates;
    std::stable_sort(byScore.begin(), byScore.end(),
                     [](const FeedItem &a, const FeedItem &b) { return a.score > b.score; });
    QVector<int> explorePool;
    for (qsizetype i = byScore.size() / 2; i < byScore.size(); ++i)
        explorePool.append(byScore.at(i).pin);
    std::mt19937 random(input.seed);
    std::shuffle(explorePool.begin(), explorePool.end(), random);

    QVector<FeedItem> order;
    QSet<int> placed;
    std::map<int, qsizetype> next;
    size_t turn = 0;
    auto takeFromInterests = [&]() -> bool {
        // Round-robin, skipping what exploration already placed.
        for (int round = 0; round < int(queues.size()); ++round) {
            auto it = queues.begin();
            std::advance(it, qsizetype(turn % queues.size()));
            ++turn;
            qsizetype &position = next[it->first];
            while (position < it->second.size() && placed.contains(it->second.at(position).pin))
                ++position;
            if (position < it->second.size()) {
                order.append(it->second.at(position));
                placed.insert(it->second.at(position).pin);
                ++position;
                return true;
            }
        }
        return false;
    };

    qsizetype explored = 0;
    while (order.size() < candidates.size()) {
        const bool exploreHere = input.exploreEvery > 0 && (order.size() + 1) % input.exploreEvery == 0;
        if (exploreHere) {
            while (explored < explorePool.size() && placed.contains(explorePool.at(explored)))
                ++explored;
            if (explored < explorePool.size()) {
                const int pin = explorePool.at(explored++);
                for (const FeedItem &item : std::as_const(candidates)) {
                    if (item.pin == pin) {
                        FeedItem copy = item;
                        copy.exploration = true;
                        order.append(copy);
                        placed.insert(pin);
                        break;
                    }
                }
                continue;
            }
        }
        if (!takeFromInterests())
            break;
    }
    return order;
}

QSet<QString> blairqtBlacklist(const QString &source, const QString &settingsPath)
{
    const QString path = settingsPath.isEmpty()
        ? Library::blairqtSettings()
        : settingsPath;
    // Read only: QSettings writes a file back only after setValue().
    const QSettings settings(path, QSettings::IniFormat);
    QSet<QString> tags;
    const auto add = [&tags](const QStringList &list) {
        for (const QString &tag : list) {
            if (!tag.trimmed().isEmpty())
                tags.insert(tag.trimmed().toLower());
        }
    };
    add(settings.value(QStringLiteral("blacklist/global")).toStringList());
    const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(source));
    add(settings.value(QStringLiteral("blacklistPerSource/") + encoded).toStringList());
    if (encoded != source)
        add(settings.value(QStringLiteral("blacklistPerSource/") + source).toStringList());
    return tags;
}

QStringList relatedTags(const TagNet &net, const QStringList &tags, int count)
{
    if (net.isEmpty() || count <= 0)
        return {};
    const int dim = net.vectors.dim;
    float most = 0.0f;
    for (const float c : net.counts)
        most = std::max(most, c);
    std::vector<float> picture(size_t(dim), 0.0f);
    QSet<int> own;
    for (const QString &tag : tags) {
        const int row = net.index.value(tag, -1);
        if (row < 0 || own.contains(row))
            continue;
        own.insert(row);
        const float weight = std::log((most + 1.0f) / (1.0f + net.counts[size_t(row)]));
        const float *v = net.vectors.row(row);
        for (int i = 0; i < dim; ++i)
            picture[size_t(i)] += weight * v[i];
    }
    if (own.isEmpty())
        return {};
    std::vector<std::pair<float, int>> scored;
    for (int r = 0; r < net.vectors.rows(); ++r) {
        if (!own.contains(r))
            scored.emplace_back(dot(picture.data(), net.vectors.row(r), dim), r);
    }
    const size_t keep = std::min(scored.size(), size_t(count));
    std::partial_sort(scored.begin(), scored.begin() + qsizetype(keep), scored.end(),
                      [](const auto &a, const auto &b) { return a.first > b.first; });
    QStringList found;
    for (size_t i = 0; i < keep; ++i)
        found.append(net.tags.at(scored[i].second));
    return found;
}

Blacklist loadBlacklist(const QStringList &extra, const QString &settingsPath)
{
    const QString path = settingsPath.isEmpty()
        ? Library::blairqtSettings()
        : settingsPath;
    QSettings settings(path, QSettings::IniFormat);
    Blacklist blacklist;
    const auto add = [](QSet<QString> &tags, const QStringList &list) {
        for (const QString &tag : list) {
            if (!tag.trimmed().isEmpty())
                tags.insert(tag.trimmed().toLower());
        }
    };
    add(blacklist.global, settings.value(QStringLiteral("blacklist/global")).toStringList());
    add(blacklist.global, extra);
    settings.beginGroup(QStringLiteral("blacklistPerSource"));
    for (const QString &key : settings.childKeys()) {
        QSet<QString> tags;
        add(tags, settings.value(key).toStringList());
        // QSettings gives keys back as written; B.LAIR_QT percent-encodes them.
        const QString source = QUrl::fromPercentEncoding(key.toUtf8());
        if (!tags.isEmpty())
            blacklist.perSource[source] += tags;
    }
    settings.endGroup();
    return blacklist;
}

} // namespace Ranker
