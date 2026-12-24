/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/persistence/favoritesmanager.h"

#include <QDialog>
#include <QList>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;

/* 消息收藏列表：独立窗口回看所有收藏的消息 */
class FavoritesDialog : public QDialog
{
    Q_OBJECT
public:
    explicit FavoritesDialog(QWidget* parent = nullptr);

    void refresh();

signals:
    void openChatRequested(const QString& chatKey, bool isConference);

private slots:
    void onOpenSelected();
    void onRemoveSelected();
    void onItemDoubleClicked(QListWidgetItem* item);

private:
    void rebuildList();
    FavoriteMessage favoriteAtRow(int row) const;

    QLabel* titleLabel;
    QLabel* emptyLabel;
    QListWidget* listWidget;
    QPushButton* openButton;
    QPushButton* removeButton;
    QPushButton* closeButton;
    QList<FavoriteMessage> current;
};
