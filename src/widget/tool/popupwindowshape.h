/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QObject>
#include <QPointer>
#include <QSize>
#include <QMargins>
#include <QPoint>
#include <QRect>
#include <array>

class QWidget;
class QPushButton;
class Style;

// 应用弹出窗共用真实轮廓；普通对话框补齐标题栏，保留焦点、模态及关闭行为。
class PopupWindowShape final : public QObject
{
public:
    static bool accepts(const QWidget* window);
    static void apply(QWidget* window, Style& style);
    static int radius();
protected:
    bool eventFilter(QObject*, QEvent*) override;
private:
    PopupWindowShape(QWidget* window, Style& style);
    void sync();
    void scheduleSync();
    void syncResizeGrips();
    void finishResize();
    QPointer<QWidget> target;
    QPointer<QWidget> titleBar;
    QPointer<QPushButton> minimizeButton;
    QPointer<QPushButton> maximizeButton;
    QPointer<QPushButton> closeButton;
    QPointer<Style> theme;
    QMargins originalMargins;
    QPoint dragOffset;
    std::array<QPointer<QWidget>, 8> resizeGrips;
    QPointer<QWidget> activeResizeGrip;
    Qt::Edges resizingEdges;
    QRect resizeStartGeometry;
    QPoint resizeStartPosition;
    bool transparentRoot = false;
    bool dragging = false;
    bool linuxMainFrame = false;
    QSize lastSize;
    int lastRadius = -1;
    bool updating = false;
    bool pending = false;
};
