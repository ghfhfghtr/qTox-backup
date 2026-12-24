/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QObject>
#include <QPointer>
class QComboBox;
class QToolButton;
class Style;

// 可编辑下拉框的箭头独立于内部输入框绘制，保留原列表和键盘操作。
class ThemedComboArrow final : public QObject
{
public:
    static void apply(QComboBox* combo, Style& style);
protected:
    bool eventFilter(QObject*, QEvent*) override;
private:
    ThemedComboArrow(QComboBox* combo, Style& style);
    void refresh();
    QPointer<QComboBox> combo;
    QToolButton* button;
    Style& theme;
    bool updating = false;
};
