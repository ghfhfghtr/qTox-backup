/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "groupvoicecallpanel.h"

#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/style.h"

#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

GroupVoiceCallPanel::GroupVoiceCallPanel(Style& style_, QWidget* parent)
    : QWidget(parent)
    , style(style_)
{
    // Reuse the direct-call surface contract so group calls inherit the same theme,
    // avatar stage and circular controls as one-to-one calls.
    setObjectName(QStringLiteral("callVideoView"));
    setAttribute(Qt::WA_StyledBackground, true);
    setVisible(false);
    if (parent) parent->installEventFilter(this);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 10, 16, 10);
    layout->setSpacing(12);

    auto* header = new QHBoxLayout;
    title = new QLabel(this);
    title->setObjectName(QStringLiteral("callTitle"));
    state = new QLabel(this);
    state->setObjectName(QStringLiteral("callState"));
    header->addWidget(title);
    header->addWidget(state);
    header->addStretch();
    compactButton = createCallButton(QStringLiteral("callCompactButton"), QStringLiteral("compact"),
                                     tr("缩小通话"));
    fullScreenButton = createCallButton(QStringLiteral("callFullScreenButton"), QStringLiteral("fullscreen"),
                                        tr("全屏通话"));
    header->addWidget(compactButton);
    header->addWidget(fullScreenButton);
    layout->addLayout(header);

    stage = new QStackedWidget(this);
    stage->setObjectName(QStringLiteral("callStage"));
    auto* voicePage = new QWidget(stage);
    auto* voiceLayout = new QVBoxLayout(voicePage);
    voiceLayout->setContentsMargins(0, 0, 0, 0);
    voiceLayout->addStretch();
    voiceAvatar = new MaskablePixmapWidget(voicePage, QSize(128, 128), QStringLiteral(":/img/avatar_mask.svg"));
    voiceAvatar->setObjectName(QStringLiteral("callVoiceAvatar"));
    voiceLayout->addWidget(voiceAvatar, 0, Qt::AlignCenter);
    voiceName = new QLabel(voicePage);
    voiceName->setObjectName(QStringLiteral("callVoiceName"));
    voiceName->setAlignment(Qt::AlignCenter);
    voiceState = new QLabel(voicePage);
    voiceState->setObjectName(QStringLiteral("callVoiceState"));
    voiceState->setAlignment(Qt::AlignCenter);
    voiceLayout->addWidget(voiceName);
    voiceLayout->addWidget(voiceState);
    voiceLayout->addStretch();
    stage->addWidget(voicePage);

    participantsPage = new QWidget(stage);
    participantGrid = new QGridLayout(participantsPage);
    participantGrid->setContentsMargins(24, 18, 24, 18);
    participantGrid->setSpacing(16);
    participantGrid->setAlignment(Qt::AlignCenter);
    stage->addWidget(participantsPage);
    layout->addWidget(stage, 1);

    buttonPanel = new QFrame(this);
    buttonPanel->setObjectName(QStringLiteral("callControlTray"));
    auto* controls = new QHBoxLayout(buttonPanel);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->addStretch();
    speakerButton = createCallButton(QStringLiteral("callSpeakerButton"), QStringLiteral("speaker"),
                                     tr("静音扬声器"));
    microphoneButton = createCallButton(QStringLiteral("callMicrophoneButton"), QStringLiteral("microphone"),
                                        tr("静音麦克风"));
    leaveButton = createCallButton(QStringLiteral("callHangupButton"), QStringLiteral("hangup"),
                                   tr("结束群组语音通话"));
    for (auto* button : {speakerButton, microphoneButton, leaveButton}) {
        controls->addWidget(button);
    }
    controls->addStretch();
    layout->addWidget(buttonPanel);
    connect(leaveButton, &QPushButton::clicked, this, &GroupVoiceCallPanel::leaveRequested);
    connect(microphoneButton, &QPushButton::clicked, this, &GroupVoiceCallPanel::microphoneToggleRequested);
    connect(speakerButton, &QPushButton::clicked, this, &GroupVoiceCallPanel::speakerToggleRequested);
    connect(compactButton, &QPushButton::clicked, this, [this] { setCompact(!compact); });
    connect(fullScreenButton, &QPushButton::clicked, this, &GroupVoiceCallPanel::toggleFullScreen);
    elapsedTimer = new QTimer(this);
    elapsedTimer->setInterval(1000);
    connect(elapsedTimer, &QTimer::timeout, this, &GroupVoiceCallPanel::updateDuration);
    connect(&style, &Style::themeReload, this, &GroupVoiceCallPanel::applyTheme);
    applyTheme();
}

void GroupVoiceCallPanel::showCall(const QString& groupName, bool outgoing,
                                   const QVector<Participant>& participants)
{
    elapsedSeconds = 0;
    this->outgoing = outgoing;
    setCompact(false);
    setMicrophoneMuted(false);
    setSpeakerMuted(false);
    title->setText(groupName.isEmpty() ? tr("群组语音通话") : groupName);
    state->setText(tr("语音通话中 · 00:00"));
    populateParticipants(participants);
    if (outgoing) {
        stage->setCurrentWidget(participantsPage);
    } else {
        stage->setCurrentIndex(0);
        const Participant caller = participants.isEmpty() ? Participant{tr("群成员"), {}}
                                                          : participants.front();
        voiceName->setText(caller.name);
        voiceState->setText(tr("正在邀请你加入群组语音"));
        voiceAvatar->setPixmap(caller.avatar);
    }
    elapsedTimer->start();
    fitToParent();
    show();
    raise();
}

void GroupVoiceCallPanel::hideCall()
{
    elapsedTimer->stop();
    hide();
}

void GroupVoiceCallPanel::setMicrophoneMuted(bool muted)
{
    microphoneButton->setProperty("qtoxCallMuted", muted);
    microphoneButton->setToolTip(muted ? tr("打开麦克风") : tr("静音麦克风"));
    applyTheme();
}

void GroupVoiceCallPanel::setSpeakerMuted(bool muted)
{
    speakerButton->setProperty("qtoxCallMuted", muted);
    speakerButton->setToolTip(muted ? tr("打开扬声器") : tr("静音扬声器"));
    applyTheme();
}

void GroupVoiceCallPanel::applyTheme()
{
    style.applyThemeToVideoWindow(this);
}

void GroupVoiceCallPanel::updateDuration()
{
    ++elapsedSeconds;
    const QString duration = tr("语音通话中 · %1:%2")
                                 .arg(elapsedSeconds / 60, 2, 10, QLatin1Char('0'))
                                 .arg(elapsedSeconds % 60, 2, 10, QLatin1Char('0'));
    state->setText(duration);
    voiceState->setText(duration);
}

void GroupVoiceCallPanel::populateParticipants(const QVector<Participant>& participants)
{
    while (QLayoutItem* item = participantGrid->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    const int columns = participants.size() > 6 ? 4 : 3;
    for (int index = 0; index < participants.size(); ++index) {
        const Participant& participant = participants.at(index);
        auto* cell = new QWidget(participantsPage);
        auto* cellLayout = new QVBoxLayout(cell);
        cellLayout->setContentsMargins(0, 0, 0, 0);
        cellLayout->setSpacing(4);
        auto* avatar = new MaskablePixmapWidget(cell, QSize(72, 72), QStringLiteral(":/img/avatar_mask.svg"));
        avatar->setPixmap(participant.avatar);
        cellLayout->addWidget(avatar, 0, Qt::AlignCenter);
        auto* name = new QLabel(participant.name, cell);
        name->setObjectName(QStringLiteral("callVoiceName"));
        name->setAlignment(Qt::AlignCenter);
        cellLayout->addWidget(name);
        participantGrid->addWidget(cell, index / columns, index % columns);
    }
}

QPushButton* GroupVoiceCallPanel::createCallButton(const QString& name, const QString& action,
                                                    const QString& tooltip)
{
    auto* button = new QPushButton(this);
    button->setObjectName(name);
    button->setFlat(true);
    button->setProperty("qtoxManagedGeometryStyle", true);
    button->setProperty("qtoxCallAction", action);
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::NoFocus);
    return button;
}

bool GroupVoiceCallPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize) fitToParent();
    return QWidget::eventFilter(watched, event);
}

void GroupVoiceCallPanel::mouseReleaseEvent(QMouseEvent* event)
{
    if (compact && event->button() == Qt::LeftButton) {
        setCompact(false);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void GroupVoiceCallPanel::fitToParent()
{
    auto* parent = parentWidget();
    if (!parent) return;
    const QRect area = parent->contentsRect();
    if (!compact) {
        setGeometry(area);
    } else {
        const qreal scale = style.uiScaleFactor();
        const int width = qMin(area.width() - qRound(16 * scale), qRound(320 * scale));
        const int height = qMin(area.height() - qRound(16 * scale), qRound(150 * scale));
        setGeometry(area.right() - width - qRound(8 * scale), area.top() + qRound(8 * scale),
                    width, height);
    }
    raise();
}

void GroupVoiceCallPanel::setCompact(bool value)
{
    compact = value;
    setProperty("qtoxCallCompact", compact);
    compactButton->setToolTip(compact ? tr("铺满消息区域") : tr("缩小通话"));
    title->setVisible(!compact);
    state->setVisible(!compact);
    if (compact) {
        stage->setCurrentIndex(0);
        stage->setFixedHeight(qRound(70 * style.uiScaleFactor()));
        voiceAvatar->setSize(QSize(qRound(46 * style.uiScaleFactor()), qRound(46 * style.uiScaleFactor())));
        if (outgoing) voiceName->setText(title->text());
        voiceState->hide();
    } else {
        stage->setMinimumHeight(0);
        stage->setMaximumHeight(QWIDGETSIZE_MAX);
        voiceAvatar->setSize(QSize(128, 128));
        voiceState->show();
        stage->setCurrentWidget(outgoing ? participantsPage : stage->widget(0));
    }
    applyTheme();
    fitToParent();
}

void GroupVoiceCallPanel::toggleFullScreen()
{
    if (auto* topLevel = window()) {
        if (topLevel->isFullScreen()) topLevel->showNormal();
        else topLevel->showFullScreen();
        QTimer::singleShot(0, this, &GroupVoiceCallPanel::fitToParent);
    }
}
