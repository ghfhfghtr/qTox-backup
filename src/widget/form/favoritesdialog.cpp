/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "favoritesdialog.h"

#include "src/widget/style.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr int ITEM_DATA_ROLE = Qt::UserRole;
}

FavoritesDialog::FavoritesDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("消息收藏"));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(520, 420);

    titleLabel = new QLabel(tr("消息收藏"));
    Style::setScaledFont(titleLabel, Style::getFont(Style::Font::BigBold));
    emptyLabel = new QLabel(tr("暂无收藏。在聊天窗口中右键任意消息，选择\"加入收藏\"即可收藏。"));
    emptyLabel->setWordWrap(true);
    emptyLabel->setAlignment(Qt::AlignCenter);

    listWidget = new QListWidget(this);
    listWidget->setSelectionMode(QAbstractItemView::SingleSelection);
    listWidget->setWordWrap(true);
    connect(listWidget, &QListWidget::itemDoubleClicked, this, &FavoritesDialog::onItemDoubleClicked);

    openButton = new QPushButton(tr("打开会话"), this);
    removeButton = new QPushButton(tr("删除选中"), this);
    closeButton = new QPushButton(tr("关闭"), this);
    connect(openButton, &QPushButton::clicked, this, &FavoritesDialog::onOpenSelected);
    connect(removeButton, &QPushButton::clicked, this, &FavoritesDialog::onRemoveSelected);
    connect(closeButton, &QPushButton::clicked, this, &FavoritesDialog::close);

    auto* buttonLayout = new QHBoxLayout;
    buttonLayout->addWidget(openButton);
    buttonLayout->addWidget(removeButton);
    buttonLayout->addStretch(1);
    buttonLayout->addWidget(closeButton);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(8);
    layout->addWidget(titleLabel);
    layout->addWidget(emptyLabel);
    layout->addWidget(listWidget, 1);
    layout->addLayout(buttonLayout);

    refresh();
}

void FavoritesDialog::refresh()
{
    current = FavoritesManager::getInstance().getFavorites();
    std::sort(current.begin(), current.end(),
              [](const FavoriteMessage& a, const FavoriteMessage& b) {
                  return a.timestamp > b.timestamp;
              });
    rebuildList();
}

void FavoritesDialog::rebuildList()
{
    listWidget->clear();
    const bool empty = current.isEmpty();
    emptyLabel->setVisible(empty);
    listWidget->setVisible(!empty);
    openButton->setEnabled(!empty);
    removeButton->setEnabled(!empty);
    for (int i = 0; i < current.size(); ++i) {
        const FavoriteMessage& fav = current.at(i);
        const QString timeStr = fav.timestamp.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        const QString text = QStringLiteral("<b>%1</b>  %2  %3<br>%4")
                                 .arg(fav.senderName.toHtmlEscaped(),
                                      fav.chatName.toHtmlEscaped(), timeStr,
                                      fav.content.toHtmlEscaped());
        auto* item = new QListWidgetItem(text);
        item->setData(ITEM_DATA_ROLE, i);
        item->setToolTip(fav.content);
        listWidget->addItem(item);
    }
}

FavoriteMessage FavoritesDialog::favoriteAtRow(int row) const
{
    QListWidgetItem* item = listWidget->item(row);
    if (item == nullptr) {
        return {};
    }
    const int idx = item->data(ITEM_DATA_ROLE).toInt();
    if (idx < 0 || idx >= current.size()) {
        return {};
    }
    return current.at(idx);
}

void FavoritesDialog::onOpenSelected()
{
    QListWidgetItem* item = listWidget->currentItem();
    if (item == nullptr) {
        return;
    }
    const FavoriteMessage fav = favoriteAtRow(listWidget->row(item));
    if (fav.messageId.isEmpty()) {
        return;
    }
    emit openChatRequested(fav.chatKey, fav.isConference);
    close();
}

void FavoritesDialog::onRemoveSelected()
{
    QListWidgetItem* item = listWidget->currentItem();
    if (item == nullptr) {
        return;
    }
    const FavoriteMessage fav = favoriteAtRow(listWidget->row(item));
    if (fav.messageId.isEmpty()) {
        return;
    }
    FavoritesManager::getInstance().removeFavorite(fav.messageId, fav.chatKey);
    refresh();
}

void FavoritesDialog::onItemDoubleClicked(QListWidgetItem* item)
{
    if (item == nullptr) {
        return;
    }
    const FavoriteMessage fav = favoriteAtRow(listWidget->row(item));
    if (fav.messageId.isEmpty()) {
        return;
    }
    emit openChatRequested(fav.chatKey, fav.isConference);
    close();
}
