/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QWidget>

class ContentLayout;
class ConferenceInvite;
class ConferenceInviteWidget;

class QGroupBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QSignalMapper;
class Settings;
class Style;
class Core;
namespace Group {
enum class Privacy;
}

namespace Ui {
class MainWindow;
}

class ConferenceInviteForm : public QWidget
{
    Q_OBJECT
public:
    ConferenceInviteForm(Settings& settings, Style& style, Core& core);
    ~ConferenceInviteForm() override;

    void show(ContentLayout* contentLayout);
    bool addConferenceInvite(const ConferenceInvite& inviteInfo);
    bool isShown() const;

signals:
    /* 【修复】原来携带的是老协议的音视频类型（uint8_t type），
     * 该参数在建群时被直接丢弃。现改为携带真正生效的建群选项。 */
    void conferenceCreate(Group::Privacy privacy, const QString& password, uint16_t peerLimit,
                          const QString& name);
    void conferenceInviteAccepted(const ConferenceInvite& inviteInfo);
    void conferenceInvitesSeen();

protected:
    void showEvent(QShowEvent* event) final;

private:
    void retranslateUi();
    void deleteInviteWidget(const ConferenceInvite& inviteInfo);
    void reloadTheme();

private:
    QWidget* headWidget;
    QLabel* headLabel;
    QPushButton* createButton;
    QGroupBox* inviteBox;
    QList<ConferenceInviteWidget*> invites;
    QScrollArea* scroll;
    Settings& settings;
    Style& style;
    Core& core;
};
