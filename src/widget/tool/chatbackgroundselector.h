/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QList>
#include <QWidget>

class QLabel;
class QPushButton;
class Style;

// 单聊、群聊共用的背景目录、预览和选择入口。
class ChatBackgroundSelector : public QWidget
{
    Q_OBJECT
public:
    explicit ChatBackgroundSelector(Style& style, QWidget* parent = nullptr);
    void setBackground(const QString& path);

signals:
    void backgroundChanged(const QString& path);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void loadPreviews();
    QLabel* currentLabel = nullptr;
    QList<QPushButton*> previews;
};
