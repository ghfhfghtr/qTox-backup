/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QObject>
#include <QColor>
#include <QPointer>

class QWidget;

// 输入容器共用的圆角背景，半径始终受实际控件尺寸约束。
class RoundedInputSurface final : public QObject
{
public:
    static void apply(QWidget* target, const QColor& background, const QColor& border);
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    explicit RoundedInputSurface(QWidget* target);
    void refresh();
    QPointer<QWidget> target;
    QColor background, border;
    bool updating = false;
};
