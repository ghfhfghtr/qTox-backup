/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/model/about/iaboutfriend.h"

#include <QDialog>
#include <QPointer>

#include <memory>

namespace Ui {
class AboutFriendForm;
}

class Settings;
class Style;
class IMessageBoxManager;
class QPushButton;
class QResizeEvent;

class AboutFriendForm : public QDialog
{
    Q_OBJECT

public:
    AboutFriendForm(std::unique_ptr<IAboutFriend> about, Settings& settings, Style& style,
                    IMessageBoxManager& messageBoxManager, QWidget* parent = nullptr);
    ~AboutFriendForm() override;

private:
    Ui::AboutFriendForm* ui;
    const std::unique_ptr<IAboutFriend> about;
    Settings& settings;
    Style& style;
    IMessageBoxManager& messageBoxManager;

    /* 无边框窗口拖拽 */
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    QWidget* m_container = nullptr;
    QPushButton* m_closeBtn = nullptr;
    QPoint m_dragStartPos;
    bool m_dragging = false;

    /* 边缘拖拽缩放 */
    bool m_resizing = false;
    Qt::Edges m_resizeEdges;
    static constexpr int RESIZE_MARGIN = 6; // 边缘缩放感应区宽度(px)

signals:
    void historyRemoved();

public slots:
    void reloadTheme();

private slots:
    void onAutoAcceptDirChanged(const QString& path);
    void onAcceptedClicked();
    void onAutoAcceptDirClicked();
    void onAutoAcceptCallClicked();
    void onAutoConferenceInvite();
    void onSelectDirClicked();
    void onRemoveHistoryClicked();

    /* 【自定义修改】刷新好友头像（好友更换头像时实时更新弹出窗口） */
    void updateAvatar();
};
