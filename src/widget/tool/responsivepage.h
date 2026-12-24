/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QLayout>
#include <QScrollArea>
#include <QWidget>

namespace ResponsivePage {
// 详情内容可滚动，页面的最小宽度不能反向挤压联系人侧栏。
inline void apply(QWidget* page, QScrollArea* scroll)
{
    if (!page || !scroll) return;
    if (page->layout()) page->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    page->setMinimumWidth(0);
    page->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    scroll->setMinimumWidth(0);
    scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setProperty("qtoxFixedScrollPolicies", true);
}
}
