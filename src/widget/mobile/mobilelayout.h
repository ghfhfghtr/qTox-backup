/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QWidget>
#include <QLayout>
// 手机宿主由屏幕和父布局分配尺寸，隐藏页的桌面尺寸不能反向撑大它。
namespace MobileLayout {
inline void constrainToParent(QWidget* host)
{
    if(!host)return;
    host->setProperty("qtoxManagedGeometryStyle",true);
    host->setMinimumSize(0,0);host->setMaximumSize(QWIDGETSIZE_MAX,QWIDGETSIZE_MAX);
    host->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
    if(host->layout())host->layout()->setSizeConstraint(QLayout::SetNoConstraint);
}
}
