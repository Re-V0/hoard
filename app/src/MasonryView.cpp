// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "MasonryView.h"

#include <QContextMenuEvent>
#include <QFutureWatcher>
#include <QImage>
#include <QImageReader>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QtConcurrent/QtConcurrent>
#include <algorithm>

namespace {

constexpr int kRadius = 14;
// Pictures this far below the viewport are loaded before they come into view.
constexpr int kPreloadPx = 800;
// Above this many pictures in memory, those off screen are dropped.
constexpr int kMaxPictures = 400;

QImage loadScaled(const QString &path, const QSize &size)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize full = reader.size();
    if (full.isValid() && !full.isEmpty()) {
        // Scaled to cover the card; what overflows is cut off when drawn.
        reader.setScaledSize(full.scaled(size, Qt::KeepAspectRatioByExpanding));
    }
    QImage image = reader.read();
    if (image.isNull())
        return {};
    if (image.size() != size) {
        image = image.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        image = image.copy((image.width() - size.width()) / 2, (image.height() - size.height()) / 2,
                           size.width(), size.height());
    }
    return image;
}

} // namespace

namespace Masonry {

Layout place(const QVector<QSize> &sizes, int width, int columnWidth, int gap)
{
    Layout layout;
    layout.columns = std::max(1, (width - gap) / (columnWidth + gap));
    // The columns share the whole width.
    layout.columnWidth = std::max(40, (width - gap * (layout.columns + 1)) / layout.columns);
    QVector<int> bottoms(layout.columns, gap);
    for (const QSize &size : sizes) {
        double aspect = 1.0;
        if (size.width() > 0 && size.height() > 0)
            aspect = std::clamp(double(size.height()) / size.width(), kMinAspect, kMaxAspect);
        const int column = int(std::min_element(bottoms.begin(), bottoms.end()) - bottoms.begin());
        const int x = gap + column * (layout.columnWidth + gap);
        const int height = int(layout.columnWidth * aspect + 0.5);
        layout.cards.append(QRect(x, bottoms[column], layout.columnWidth, height));
        bottoms[column] += height + gap;
    }
    layout.height = *std::max_element(bottoms.begin(), bottoms.end());
    return layout;
}

} // namespace Masonry

MasonryView::MasonryView(QWidget *parent)
    : QAbstractScrollArea(parent)
{
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setMouseTracking(true);
    verticalScrollBar()->setSingleStep(40);
}

void MasonryView::setItems(const QVector<Pin> *pins, const QVector<int> &items, const QString &emptyText)
{
    m_pins = pins;
    m_items = items;
    m_emptyText = emptyText;
    m_hovered = -1;
    // Pictures stay cached by pin id; only those of another size reload.
    ++m_generation;
    m_loading.clear();
    verticalScrollBar()->setValue(0);
    relayout();
}

void MasonryView::refreshPin(int pinIndex)
{
    const int item = int(m_items.indexOf(pinIndex));
    if (item >= 0)
        viewport()->update(cardRect(item));
}

void MasonryView::removePin(int pinIndex)
{
    const qsizetype item = m_items.indexOf(pinIndex);
    if (item < 0)
        return;
    m_items.removeAt(item);
    m_hovered = -1;
    relayout();
}

QRect MasonryView::cardRect(int item) const
{
    return m_layout.cards.at(item).translated(0, -verticalScrollBar()->value());
}

void MasonryView::relayout()
{
    QVector<QSize> sizes;
    sizes.reserve(m_items.size());
    for (const int index : std::as_const(m_items)) {
        const Pin &pin = m_pins->at(index);
        sizes.append(QSize(pin.width, pin.height));
    }
    const int oldWidth = m_layout.columnWidth;
    m_layout = Masonry::place(sizes, viewport()->width());
    if (m_layout.columnWidth != oldWidth)
        m_pictures.clear(); // every card changed size
    updateScrollBar();
    viewport()->update();
}

void MasonryView::updateScrollBar()
{
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, std::max(0, m_layout.height - viewport()->height()));
}

void MasonryView::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    if (m_pins)
        relayout();
}

void MasonryView::scrollContentsBy(int, int)
{
    viewport()->update();
}

int MasonryView::pinAt(const QPoint &viewportPos) const
{
    const QPoint content = viewportPos + QPoint(0, verticalScrollBar()->value());
    for (int item = 0; item < m_layout.cards.size(); ++item) {
        if (m_layout.cards.at(item).contains(content))
            return m_items.at(item);
    }
    return -1;
}

void MasonryView::requestPicture(int pinIndex, const QSize &size)
{
    const Pin &pin = m_pins->at(pinIndex);
    if (m_loading.contains(pin.id) || m_failed.contains(pin.id))
        return;
    m_loading.insert(pin.id);
    const qint64 id = pin.id;
    const int generation = m_generation;
    auto *watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, id, generation, size]() {
        const QImage image = watcher->result();
        watcher->deleteLater();
        if (generation != m_generation)
            return;
        m_loading.remove(id);
        if (image.isNull()) {
            m_failed.insert(id);
        } else {
            QPixmap pixmap = QPixmap::fromImage(image);
            pixmap.setDevicePixelRatio(devicePixelRatioF());
            m_pictures.insert(id, pixmap);
        }
        viewport()->update();
    });
    watcher->setFuture(QtConcurrent::run(loadScaled, pin.imagePath(), size));
}

void MasonryView::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(viewport()->rect(), palette().base());
    if (!m_pins || m_items.isEmpty()) {
        painter.setPen(palette().color(QPalette::PlaceholderText));
        painter.drawText(viewport()->rect(), Qt::AlignCenter | Qt::TextWordWrap, m_emptyText);
        return;
    }

    const int top = verticalScrollBar()->value();
    const QRect visible(0, top, viewport()->width(), viewport()->height());
    const QRect preload = visible.adjusted(0, 0, 0, kPreloadPx);
    const qreal ratio = devicePixelRatioF();
    QSet<qint64> needed;

    for (int item = 0; item < m_items.size(); ++item) {
        const QRect card = m_layout.cards.at(item);
        if (!card.intersects(preload))
            continue;
        const int pinIndex = m_items.at(item);
        const Pin &pin = m_pins->at(pinIndex);
        needed.insert(pin.id);
        const QSize pixels = card.size() * ratio;
        const auto found = m_pictures.constFind(pin.id);
        const bool fits = found != m_pictures.constEnd() && found->size() == pixels;
        if (!fits)
            requestPicture(pinIndex, pixels);
        if (!card.intersects(visible))
            continue;

        const QRect target = card.translated(0, -top);
        QPainterPath shape;
        shape.addRoundedRect(target, kRadius, kRadius);
        painter.save();
        painter.setClipPath(shape);
        if (found != m_pictures.constEnd()) {
            painter.drawPixmap(target, *found);
        } else {
            painter.fillRect(target, palette().alternateBase());
            if (m_failed.contains(pin.id)) {
                painter.setPen(palette().color(QPalette::PlaceholderText));
                painter.drawText(target, Qt::AlignCenter, tr("brak obrazu"));
            }
        }
        if (pinIndex == m_hovered)
            painter.fillRect(target, QColor(0, 0, 0, 60));
        painter.restore();

        // Badges: what is already kept, and what was liked.
        QStringList badges;
        if (pin.isLibrary())
            badges << tr("masz");
        if (pin.verdict > 0)
            badges << QStringLiteral("♥");
        if (!badges.isEmpty()) {
            const QString text = badges.join(QStringLiteral("  "));
            QFont font = painter.font();
            font.setBold(true);
            painter.setFont(font);
            const QRect box = QFontMetrics(font).boundingRect(text).adjusted(-8, -4, 8, 4);
            const QRect placed(target.right() - box.width() - 8, target.top() + 8, box.width(), box.height());
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0, 0, 0, 150));
            painter.drawRoundedRect(placed, placed.height() / 2.0, placed.height() / 2.0);
            painter.setPen(Qt::white);
            painter.drawText(placed, Qt::AlignCenter, text);
        }
    }

    if (m_pictures.size() > kMaxPictures) {
        for (auto it = m_pictures.begin(); it != m_pictures.end();) {
            if (needed.contains(it.key()))
                ++it;
            else
                it = m_pictures.erase(it);
        }
    }
}

void MasonryView::mouseMoveEvent(QMouseEvent *event)
{
    const int pin = pinAt(event->position().toPoint());
    if (pin != m_hovered) {
        m_hovered = pin;
        viewport()->setCursor(pin >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        viewport()->update();
    }
}

void MasonryView::leaveEvent(QEvent *event)
{
    QAbstractScrollArea::leaveEvent(event);
    m_hovered = -1;
    viewport()->update();
}

void MasonryView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const int pin = pinAt(event->position().toPoint());
        if (pin >= 0)
            emit pinActivated(pin);
    }
}

void MasonryView::contextMenuEvent(QContextMenuEvent *event)
{
    const int pin = pinAt(event->pos());
    if (pin >= 0)
        emit pinMenuRequested(pin, event->globalPos());
}
