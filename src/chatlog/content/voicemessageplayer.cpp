#include "voicemessageplayer.h"

#include "audio/iaudiocontrol.h"
#include "audio/iaudiosink.h"
#include "src/widget/voicerecorder.h"
#include "src/widget/widget.h"

#include <QEnterEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QPainter>
#include <QStyle>

#include <cmath>

namespace {

const int TIMER_INTERVAL_MS = 50;

}

void VoiceMessagePlayer::setFileStatus(bool success, const QColor& goodColor, const QColor& badColor)
{
    bubbleBgColor = success ? goodColor : badColor;
    if (bubbleMode) {
        updateBubbleStyle(bubbleBgColor);
        return;
    }
    setStyleSheet(QString(
        "background-color: %1;"
        "border-radius: 4px;"
    ).arg(bubbleBgColor.name()));
}

VoiceMessagePlayer::VoiceMessagePlayer(const QString& filePath, QWidget* parent)
    : QWidget(parent)
    , m_filePath(filePath)
{
    m_timer = new QTimer(this);
    m_timer->setInterval(TIMER_INTERVAL_MS);
    connect(m_timer, &QTimer::timeout, this, &VoiceMessagePlayer::onTimerTick);

    m_pcmData = VoiceRecorder::decodeOggOpus(filePath, m_sampleRate, m_channels);
    if (m_pcmData.isEmpty()) {
        auto* failLabel = new QLabel(tr("语音消息加载失败"), this);
        auto* layout = new QHBoxLayout(this);
        layout->addWidget(failLabel);
        return;
    }

    int totalSamples = m_pcmData.size() / (m_channels * static_cast<int>(sizeof(int16_t)));
    m_durationMs = static_cast<qint64>(totalSamples) * 1000 / m_sampleRate;

    m_playPauseBtn = new QPushButton(this);
    m_playPauseBtn->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    m_playPauseBtn->setFixedSize(32, 32);
    m_playPauseBtn->setFlat(true);
    m_playPauseBtn->setToolTip(tr("播放"));
    connect(m_playPauseBtn, &QPushButton::clicked, this, &VoiceMessagePlayer::onPlayPauseClicked);

    m_progressSlider = new QSlider(Qt::Horizontal, this);
    m_progressSlider->setRange(0, static_cast<int>(m_durationMs));
    m_progressSlider->setFixedHeight(20);
    m_progressSlider->setToolTip(tr("拖动以跳转"));
    connect(m_progressSlider, &QSlider::sliderPressed, this, &VoiceMessagePlayer::onSliderPressed);
    connect(m_progressSlider, &QSlider::sliderReleased, this, &VoiceMessagePlayer::onSliderReleased);

    m_timeLabel = new QLabel(formatTime(0) + " / " + formatTime(m_durationMs), this);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 2);
    layout->setSpacing(4);
    layout->addWidget(m_playPauseBtn);
    layout->addWidget(m_progressSlider, 1);
    layout->addWidget(m_timeLabel);

    setFixedHeight(48);
}

VoiceMessagePlayer::~VoiceMessagePlayer() = default;

void VoiceMessagePlayer::discardAudio()
{
    stopPlayback();
    m_pcmData.fill(0);
    m_pcmData.clear();
    m_filePath.clear();
    setEnabled(false);
}

/* 【自定义】气泡模式：Signal 式横向卡片（顶部名字 + 播放按钮 + 进度条 + 时长） */
void VoiceMessagePlayer::setBubbleMode(bool bubble, const QString& senderName)
{
    bubbleMode = bubble;
    if (!bubble) {
        return;
    }
    setupBubbleLayout(senderName);
    update();
}

void VoiceMessagePlayer::setBubbleTime(const QString& time)
{
    bubbleTime = time;
    if (bubbleMode && bubbleTimeLabel != nullptr) {
        bubbleTimeLabel->setText(bubbleTime);
        bubbleTimeLabel->setVisible(!bubbleTime.isEmpty());
    }
}

void VoiceMessagePlayer::setupBubbleLayout(const QString& senderName)
{
    if (m_playPauseBtn == nullptr) {
        return;
    }

    // 重建布局：竖排 = 名字行 + 横排 = 播放按钮/进度条/时长
    QLayout* old = layout();
    if (old != nullptr) {
        delete old;
    }

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(10, 4, 10, 6);
    v->setSpacing(2);

    if (bubbleNameLabel == nullptr) {
        bubbleNameLabel = new QLabel(this);
        bubbleNameLabel->setStyleSheet(
            QStringLiteral("font-size: 11px; font-weight: bold; color: #909090;"
                           " background: transparent; border: none;"));
        bubbleNameLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }
    if (!senderName.isEmpty()) {
        bubbleNameLabel->setText(senderName);
        bubbleNameLabel->show();
        v->addWidget(bubbleNameLabel);
    } else {
        bubbleNameLabel->hide();
    }

    m_playPauseBtn->setFixedSize(40, 40);
    m_playPauseBtn->show();
    m_playPauseBtn->setStyleSheet(
        QStringLiteral("QPushButton { background: rgba(0,0,0,120); border-radius: 20px;"
                       " border: none; }"
                       "QPushButton:hover { background: rgba(0,0,0,180); }"));
    m_progressSlider->show();
    m_timeLabel->show();

    if (bubbleTimeLabel == nullptr) {
        bubbleTimeLabel = new QLabel(this);
        bubbleTimeLabel->setStyleSheet(
            QStringLiteral("font-size: 10px; color: rgba(120,120,120,200);"
                           " background: transparent; border: none;"));
        bubbleTimeLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    bubbleTimeLabel->setText(bubbleTime);
    bubbleTimeLabel->setVisible(!bubbleTime.isEmpty());

    auto* h = new QHBoxLayout();
    h->setSpacing(8);
    h->addWidget(m_playPauseBtn);
    h->addWidget(m_progressSlider, 1);
    h->addWidget(m_timeLabel);
    h->addWidget(bubbleTimeLabel);
    v->addLayout(h);

    const int nameH = senderName.isEmpty() ? 0 : 18;
    setFixedSize(220, nameH + 4 + 40 + 2 + 6);

    updateBubbleStyle(bubbleBgColor);
}

void VoiceMessagePlayer::updateBubbleStyle(const QColor& bg)
{
    if (!bg.isValid()) {
        return;
    }
    bubbleBgColor = bg;
    if (bubbleMode) {
        // 【修复】气泡模式用 paintEvent 自绘圆角背景：QSS 对纯 QWidget 的背景圆角不生效，会显示直角
        // 先清掉可能残留的非气泡样式（border-radius:4px），避免与自绘圆角叠加
        setStyleSheet(QStringLiteral("background: transparent;"));
        update();
        return;
    }
    setStyleSheet(QString("background-color: %1; border-radius: 4px;").arg(bg.name()));
}

void VoiceMessagePlayer::paintEvent(QPaintEvent* event)
{
    if (bubbleMode && bubbleBgColor.isValid()) {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(bubbleBgColor);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 14, 14);
        return;
    }
    QWidget::paintEvent(event);
}

void VoiceMessagePlayer::enterEvent(QEnterEvent* event)
{
    QWidget::enterEvent(event);
}

void VoiceMessagePlayer::leaveEvent(QEvent* event)
{
    QWidget::leaveEvent(event);
}

void VoiceMessagePlayer::onPlayPauseClicked()
{
    if (m_playing) {
        stopPlayback();
    } else {
        startPlayback();
    }
}

void VoiceMessagePlayer::onSliderPressed()
{
    m_sliderPressed = true;
}

void VoiceMessagePlayer::onSliderReleased()
{
    m_sliderPressed = false;
    if (m_playing) {
        stopPlayback();
    }
    m_playPos = static_cast<int>(static_cast<qint64>(m_progressSlider->value()) * m_sampleRate / 1000);
    m_playPosBase = m_playPos;
    startPlayback();
}

void VoiceMessagePlayer::onTimerTick()
{
    if (m_sliderPressed) return;

    m_playPos = m_playPosBase + static_cast<int>(m_elapsed.elapsed() * m_sampleRate / 1000);
    updateTimeDisplay();

    if (static_cast<qint64>(m_playPos) * 1000 / m_sampleRate >= m_durationMs) {
        stopPlayback();
        m_playPos = 0;
        m_playPosBase = 0;
        updateTimeDisplay();
    }
}

void VoiceMessagePlayer::startPlayback()
{
    Widget* w = Widget::getInstance();
    if (!w) return;

    m_sink = w->getAudio().makeSink();
    if (!m_sink || !*m_sink) return;

    int totalSamples = m_pcmData.size() / (m_channels * static_cast<int>(sizeof(int16_t)));
    int remainingSamples = totalSamples - m_playPos;
    if (remainingSamples <= 0) {
        m_playPos = 0;
        remainingSamples = totalSamples;
    }

    const int16_t* pcm = reinterpret_cast<const int16_t*>(m_pcmData.constData());
    m_sink->playAudioBuffer(pcm + (m_playPos * m_channels), remainingSamples, m_channels, m_sampleRate);

    m_playing = true;
    m_playPauseBtn->setIcon(style()->standardIcon(QStyle::SP_MediaPause));
    m_playPauseBtn->setToolTip(tr("暂停"));
    m_playPosBase = m_playPos;
    m_elapsed.start();
    m_timer->start();
}

void VoiceMessagePlayer::stopPlayback()
{
    m_playing = false;
    m_timer->stop();
    m_sink.reset();
    m_playPauseBtn->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    m_playPauseBtn->setToolTip(tr("播放"));
    m_playPosBase = m_playPos;
}

void VoiceMessagePlayer::updateTimeDisplay()
{
    qint64 posMs = static_cast<qint64>(m_playPos) * 1000 / m_sampleRate;
    if (posMs > m_durationMs) posMs = m_durationMs;
    m_progressSlider->setValue(static_cast<int>(posMs));
    m_timeLabel->setText(formatTime(posMs) + " / " + formatTime(m_durationMs));
}

QString VoiceMessagePlayer::formatTime(qint64 ms) const
{
    int secs = static_cast<int>(ms / 1000);
    int mins = secs / 60;
    secs %= 60;
    return QString("%1:%2").arg(mins).arg(secs, 2, 10, QChar('0'));
}
