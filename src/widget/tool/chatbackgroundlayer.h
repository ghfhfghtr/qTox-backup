/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QVector>
#include <QRect>

class QWidget;
class QPainter;
class ChatBackgroundSurface;

// 消息背景与侧栏分隔区域共用同一画布。背景子控件不直接挂到 QSplitter，
// 保留分隔条尺寸和拖动行为，避免被 QSplitter 自动收编成新的面板。
class ChatBackgroundLayer : public QObject
{
public:
    explicit ChatBackgroundLayer(QWidget* owner);
    ~ChatBackgroundLayer() override;
    void setPixmap(const QPixmap& pixmap);
    QRect globalCanvasRect() const;
protected:
    bool eventFilter(QObject*, QEvent*) override;
private:
    friend class ChatBackgroundSurface;
    void sync();
    void watch(QWidget* widget);
    void paint(QWidget* surface, QPainter* painter) const;
    QPointer<QWidget> owner;
    QPointer<QWidget> body;
    QPointer<QWidget> gutter;
    QPointer<QWidget> margin;
    QPointer<QWidget> marginHost;
    QPointer<QWidget> handle;
    QVector<QPointer<QWidget>> watched;
    QPixmap pixmap;
    bool pending = false;
};
