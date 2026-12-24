#pragma once

#include <QElapsedTimer>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QWidget>

#include <memory>

class IAudioSink;

class VoiceMessagePlayer : public QWidget
{
    Q_OBJECT
public:
    VoiceMessagePlayer(const QString& filePath, QWidget* parent = nullptr);
    ~VoiceMessagePlayer() override;
    // 设置背景色：成功=绿色(TransferGood)，失败=红色(TransferBad)
    void setFileStatus(bool success, const QColor& goodColor, const QColor& badColor);

    // 【自定义】气泡模式：Signal 式横向卡片
    void setBubbleMode(bool bubble, const QString& senderName = QString());
    // 【自定义】气泡右下角发送时间（Signal 风格小字）
    void setBubbleTime(const QString& time);
    void discardAudio();

protected:
    void enterEvent(QEnterEvent* event) final;
    void leaveEvent(QEvent* event) final;
    void paintEvent(QPaintEvent* event) override; // 【修复】气泡模式自绘圆角背景

private slots:
    void onPlayPauseClicked();
    void onSliderPressed();
    void onSliderReleased();
    void onTimerTick();

private:
    void startPlayback();
    void stopPlayback();
    void updateTimeDisplay();
    QString formatTime(qint64 ms) const;
    void setupBubbleLayout(const QString& senderName);
    void updateBubbleStyle(const QColor& bg);

    QString m_filePath;

    QByteArray m_pcmData;
    int m_sampleRate = 0;
    int m_channels = 0;
    qint64 m_durationMs = 0;

    bool m_playing = false;
    int m_playPos = 0;
    int m_playPosBase = 0;
    bool m_sliderPressed = false;

    QPushButton* m_playPauseBtn = nullptr;
    QSlider* m_progressSlider = nullptr;
    QLabel* m_timeLabel = nullptr;

    std::unique_ptr<IAudioSink> m_sink;
    QTimer* m_timer = nullptr;
    QElapsedTimer m_elapsed;

    // 【自定义】气泡模式成员
    bool bubbleMode = false;
    int bubbleNameHeight = 0;
    QLabel* bubbleNameLabel = nullptr;
    QLabel* bubbleIconLabel = nullptr;
    QLabel* bubbleTimeLabel = nullptr;
    QString bubbleTime;
    QColor bubbleBgColor;
};
