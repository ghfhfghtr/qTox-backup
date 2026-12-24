/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QObject>
#include <QPointer>
class QComboBox;
class QAbstractItemView;
class Style;
class QWidget;
class QAbstractItemModel;

// 设置下拉列表共用：按实际行高限制滚动范围，复用弹窗圆角组件。
class ComboPopupLayout final : public QObject
{
public:
    static void apply(QComboBox* combo, Style& style);
protected:
    bool eventFilter(QObject*, QEvent*) override;
private:
    ComboPopupLayout(QComboBox* combo, Style& style);
    void bindView();
    void schedule();
    void refresh();
    QPointer<QComboBox> combo;
    QPointer<QAbstractItemView> view;
    QPointer<QWidget> popup;
    QPointer<QAbstractItemModel> model;
    Style& theme;
    bool updating = false;
    bool pending = false;
};
