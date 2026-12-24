// Copyright (C) 2016 The Qt Company Ltd.
// Copyright © 2026 The TokTok team.
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR BSD-3-Clause

#include "flowlayout.h"

#include <QWidget>
//! [1]
FlowLayout::FlowLayout(QWidget* parent, int margin, int hSpacing, int vSpacing)
    : QLayout(parent)
    , m_hSpace(hSpacing)
    , m_vSpace(vSpacing)
{
    setContentsMargins(margin, margin, margin, margin);
}

FlowLayout::FlowLayout(int margin, int hSpacing, int vSpacing)
    : m_hSpace(hSpacing)
    , m_vSpace(vSpacing)
{
    setContentsMargins(margin, margin, margin, margin);
}
//! [1]

//! [2]
FlowLayout::~FlowLayout()
{
    QLayoutItem* item;
    while ((item = takeAt(0)) != nullptr)
        delete item;
}
//! [2]

//! [3]
void FlowLayout::addItem(QLayoutItem* item)
{
    itemList.append(item);
}

void FlowLayout::setCentered(bool centered)
{
    m_centered = centered;
    invalidate();
}

void FlowLayout::setFillRows(bool fill)
{
    m_fillRows = fill;
    invalidate();
}

void FlowLayout::setEqualWidthColumns(int maximum)
{
    m_equalColumns = qMax(0, maximum);
    invalidate();
}
//! [3]

//! [4]
int FlowLayout::horizontalSpacing() const
{
    if (m_hSpace >= 0) {
        return m_hSpace;
    }
    return smartSpacing(QStyle::PM_LayoutHorizontalSpacing);
}

int FlowLayout::verticalSpacing() const
{
    if (m_vSpace >= 0) {
        return m_vSpace;
    }
    return smartSpacing(QStyle::PM_LayoutVerticalSpacing);
}
//! [4]

//! [5]
int FlowLayout::count() const
{
    return itemList.size();
}

QLayoutItem* FlowLayout::itemAt(int index) const
{
    return itemList.value(index);
}

QLayoutItem* FlowLayout::takeAt(int index)
{
    if (index >= 0 && index < itemList.size())
        return itemList.takeAt(index);
    return nullptr;
}
//! [5]

//! [6]
Qt::Orientations FlowLayout::expandingDirections() const
{
    return {};
}
//! [6]

//! [7]
bool FlowLayout::hasHeightForWidth() const
{
    return true;
}

int FlowLayout::heightForWidth(int width) const
{
    const int height = doLayout(QRect(0, 0, width, 0), true);
    return height;
}
//! [7]

//! [8]
void FlowLayout::setGeometry(const QRect& rect)
{
    QLayout::setGeometry(rect);
    doLayout(rect, false);
}

QSize FlowLayout::sizeHint() const
{
    return minimumSize();
}

QSize FlowLayout::minimumSize() const
{
    QSize size;
    for (const QLayoutItem* item : std::as_const(itemList))
        size = size.expandedTo(item->minimumSize());

    const QMargins margins = contentsMargins();
    size += QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
    return size;
}
//! [8]

//! [9]
int FlowLayout::doLayout(const QRect& rect, bool testOnly) const
{
    if (m_equalColumns > 0) {
        const auto margins = contentsMargins();
        const QRect area = rect.marginsRemoved(margins);
        const int gap = qMax(0, spacing() >= 0 ? spacing() : horizontalSpacing());
        const int rowGap = qMax(0, spacing() >= 0 ? spacing() : verticalSpacing());
        QList<QLayoutItem*> items;
        int preferred = 1;
        for (auto* item : itemList) {
            if (item->isEmpty()) continue;
            items.append(item);
            preferred = qMax(preferred, qMax(item->sizeHint().width(), item->minimumSize().width()));
        }
        if (items.isEmpty()) return margins.top() + margins.bottom();
        const int columns = qMin(static_cast<int>(items.size()),
            qBound(1, (qMax(0, area.width()) + gap) / (preferred + gap), m_equalColumns));
        int y = area.y();
        for (int start = 0; start < items.size(); start += columns) {
            int height = 0;
            for (int column = 0; column < columns && start + column < items.size(); ++column) {
                const int width = qMax(0, (area.width() - (columns - 1) * gap) / columns);
                auto* item = items[start + column];
                height = qMax(height, item->hasHeightForWidth() ? item->heightForWidth(width) : item->sizeHint().height());
            }
            for (int column = 0; column < columns && start + column < items.size(); ++column) {
                const int left = area.x() + column * (area.width() + gap) / columns;
                const int right = column + 1 == columns ? area.right() + 1
                    : area.x() + (column + 1) * (area.width() + gap) / columns - gap;
                if (!testOnly) items[start + column]->setGeometry(QRect(left, y, qMax(0, right - left), height));
            }
            y += height + rowGap;
        }
        return y - rect.y() - rowGap + margins.bottom();
    }
    if (m_centered || m_fillRows) {
        const auto margins = contentsMargins();
        const QRect area = rect.marginsRemoved(margins);
        const int gap = qMax(0, horizontalSpacing());
        const int rowGap = qMax(0, verticalSpacing());
        QList<QLayoutItem*> row;
        int used = 0, height = 0, y = area.y();
        auto flush = [&] {
            int x = area.x() + (m_centered ? qMax(0, (area.width() - used) / 2) : 0);
            QList<QSize> sizes;
            height = 0;
            for (auto* item : std::as_const(row)) {
                QSize size = item->sizeHint();
                if (m_fillRows && item == row.last()
                    && item->expandingDirections().testFlag(Qt::Horizontal))
                    size.setWidth(qMax(size.width(), area.width() - used + size.width()));
                if (item->hasHeightForWidth()) size.setHeight(item->heightForWidth(size.width()));
                height = qMax(height, size.height());
                sizes.append(size);
            }
            int index = 0;
            for (auto* item : std::as_const(row)) {
                const QSize size = sizes[index++];
                if (!testOnly) item->setGeometry(QRect(QPoint(x, y), size));
                x += size.width() + gap;
            }
            y += height + rowGap;
            row.clear(); used = 0; height = 0;
        };
        for (auto* item : std::as_const(itemList)) {
            if (item->isEmpty()) continue;
            const QSize size = item->sizeHint();
            if (!row.isEmpty() && used + gap + size.width() > area.width()) flush();
            used += (row.isEmpty() ? 0 : gap) + size.width();
            height = qMax(height, size.height());
            row.append(item);
        }
        if (!row.isEmpty()) flush();
        return qMax(margins.top(), y - rect.y() - rowGap) + margins.bottom();
    }
    int left;
    int top;
    int right;
    int bottom;
    getContentsMargins(&left, &top, &right, &bottom);
    const QRect effectiveRect = rect.adjusted(+left, +top, -right, -bottom);
    int x = effectiveRect.x();
    int y = effectiveRect.y();
    int lineHeight = 0;
    //! [9]

    //! [10]
    for (QLayoutItem* item : std::as_const(itemList)) {
        const QWidget* wid = item->widget();
        int spaceX = horizontalSpacing();
        if (spaceX == -1)
            spaceX = wid->style()->layoutSpacing(QSizePolicy::PushButton, QSizePolicy::PushButton,
                                                 Qt::Horizontal);
        int spaceY = verticalSpacing();
        if (spaceY == -1)
            spaceY = wid->style()->layoutSpacing(QSizePolicy::PushButton, QSizePolicy::PushButton,
                                                 Qt::Vertical);
        //! [10]
        //! [11]
        int nextX = x + item->sizeHint().width() + spaceX;
        if (nextX - spaceX > effectiveRect.right() && lineHeight > 0) {
            x = effectiveRect.x();
            y = y + lineHeight + spaceY;
            nextX = x + item->sizeHint().width() + spaceX;
            lineHeight = 0;
        }

        if (!testOnly)
            item->setGeometry(QRect(QPoint(x, y), item->sizeHint()));

        x = nextX;
        lineHeight = qMax(lineHeight, item->sizeHint().height());
    }
    return y + lineHeight - rect.y() + bottom;
}
//! [11]
//! [12]
int FlowLayout::smartSpacing(QStyle::PixelMetric pm) const
{
    QObject* parent = this->parent();
    if (parent == nullptr) {
        return -1;
    }
    if (parent->isWidgetType()) {
        auto* pw = static_cast<QWidget*>(parent);
        return pw->style()->pixelMetric(pm, nullptr, pw);
    }
    return static_cast<QLayout*>(parent)->spacing();
}
//! [12]
