/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QObject>
#include <QPointer>
#include <QVector>
#include <QColor>

class QFrame;
class QWidget;
class Style;
class QSplitter;

// 共用分割线组件：消除原生线框留白，并覆盖相邻分隔把手，保留鼠标拖动。
class EdgeAlignedSeparator final : public QObject
{
public:
    static void apply(QFrame* frame, Style& style);
    static void applySidebarBoundary(QSplitter* splitter, Style& style);
    static void fillSidebarBackground(QSplitter* splitter, QWidget* surface,
                                      const QColor& top, const QColor& bottom, Style& style);
    ~EdgeAlignedSeparator() override;
protected:
    bool eventFilter(QObject*, QEvent*) override;
private:
    EdgeAlignedSeparator(QFrame* frame, Style& style);
    void sync();
    void updateColor();
    void watch(QWidget* widget);
    QPointer<QFrame> line;
    QPointer<QFrame> extension;
    QPointer<QWidget> handle;
    QVector<QPointer<QWidget>> watched;
    Style& theme;
    bool pending = false;
};
