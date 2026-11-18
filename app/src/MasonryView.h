// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "Pin.h"

#include <QAbstractScrollArea>
#include <QHash>
#include <QPixmap>
#include <QRect>
#include <QSet>
#include <QSize>
#include <QVector>

// Where the cards go: columns of equal width, each card as tall as its
// picture's proportions make it, each placed in the column that is
// shortest so far - the Pinterest layout.
namespace Masonry {

struct Layout {
    QVector<QRect> cards;
    int columns = 0;
    int columnWidth = 0;
    int height = 0;
};

constexpr int kColumnWidth = 236;
constexpr int kGap = 14;
// A sliver or a tower would wreck the columns; proportions are kept between
// these (height / width).
constexpr double kMinAspect = 0.4;
constexpr double kMaxAspect = 2.5;

// sizes are the pictures' own; an empty size means unknown (a square).
Layout place(const QVector<QSize> &sizes, int width, int columnWidth = kColumnWidth, int gap = kGap);

} // namespace Masonry

// The board. Shows a list of pins in the masonry layout and loads their
// pictures off the GUI thread, at the size they are drawn at, only while
// they are on screen or about to be.
class MasonryView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit MasonryView(QWidget *parent = nullptr);

    // pins must outlive the view's use of them; items index into it.
    void setItems(const QVector<Pin> *pins, const QVector<int> &items, const QString &emptyText = {});
    const QVector<int> &items() const { return m_items; }
    // Repaints a card whose verdict changed.
    void refreshPin(int pinIndex);
    // Takes a card off the board.
    void removePin(int pinIndex);

    // The pin under a point of the viewport, or -1.
    int pinAt(const QPoint &viewportPos) const;
    const Masonry::Layout &layout() const { return m_layout; }

signals:
    void pinActivated(int pinIndex);
    void pinMenuRequested(int pinIndex, const QPoint &globalPos);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    void relayout();
    void updateScrollBar();
    void requestPicture(int pinIndex, const QSize &size);
    QRect cardRect(int item) const;

    const QVector<Pin> *m_pins = nullptr;
    QVector<int> m_items;
    QString m_emptyText;
    Masonry::Layout m_layout;
    // Pictures by pin id, at the size they were loaded for.
    QHash<qint64, QPixmap> m_pictures;
    QSet<qint64> m_loading;
    QSet<qint64> m_failed;
    int m_generation = 0;
    int m_hovered = -1;
};
