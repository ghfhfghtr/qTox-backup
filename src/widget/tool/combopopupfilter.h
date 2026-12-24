/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QObject>

class QComboBox;
class QWidget;

// 下拉弹窗的唯一识别及摆放入口，禁止处理登录窗口、主窗口和普通列表。
class ComboPopupDownFilter final : public QObject
{
public:
    explicit ComboPopupDownFilter(QObject* parent = nullptr);
    static QComboBox* popupOwner(QWidget* popup);

protected:
    bool eventFilter(QObject* object, QEvent* event) override;
};
