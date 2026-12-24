/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QAbstractButton>
#include <QRegularExpression>
#include <QWidget>

namespace DetailPagePresentation {
// 只收起功能名后面的括号说明，保留完整说明供鼠标悬停阅读。
inline void compactSwitchDescriptions(QWidget* page)
{
    const QRegularExpression annotation(QStringLiteral("[（(]"));
    for (auto* button : page->findChildren<QAbstractButton*>()) {
        const auto full = button->text();
        const auto match = annotation.match(full);
        if (!match.hasMatch() || match.capturedStart() == 0) continue;
        button->setToolTip(full);
        button->setText(full.left(match.capturedStart()).trimmed());
    }
}
}
