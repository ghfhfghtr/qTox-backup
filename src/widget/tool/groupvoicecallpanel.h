/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QPixmap>
#include <QVector>
#include <QWidget>

class QFrame;
class QGridLayout;
class QLabel;
class QMouseEvent;
class QPushButton;
class QStackedWidget;
class QTimer;
class Style;
class MaskablePixmapWidget;

class GroupVoiceCallPanel final : public QWidget
{
    Q_OBJECT
public:
    struct Participant {
        QString name;
        QPixmap avatar;
    };

    explicit GroupVoiceCallPanel(Style& style, QWidget* parent = nullptr);
    void showCall(const QString& groupName, bool outgoing, const QVector<Participant>& participants);
    void hideCall();
    void setMicrophoneMuted(bool muted);
    void setSpeakerMuted(bool muted);

signals:
    void leaveRequested();
    void microphoneToggleRequested();
    void speakerToggleRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    void fitToParent();
    void setCompact(bool compact);
    void toggleFullScreen();
    void applyTheme();
    void updateDuration();
    void populateParticipants(const QVector<Participant>& participants);
    QPushButton* createCallButton(const QString& name, const QString& action, const QString& tooltip);

    Style& style;
    QLabel* title = nullptr;
    QLabel* state = nullptr;
    QLabel* voiceName = nullptr;
    QLabel* voiceState = nullptr;
    QStackedWidget* stage = nullptr;
    MaskablePixmapWidget* voiceAvatar = nullptr;
    QWidget* participantsPage = nullptr;
    QGridLayout* participantGrid = nullptr;
    QFrame* buttonPanel = nullptr;
    QPushButton* compactButton = nullptr;
    QPushButton* fullScreenButton = nullptr;
    QPushButton* leaveButton = nullptr;
    QPushButton* microphoneButton = nullptr;
    QPushButton* speakerButton = nullptr;
    QTimer* elapsedTimer = nullptr;
    int elapsedSeconds = 0;
    bool compact = false;
    bool outgoing = false;
};
