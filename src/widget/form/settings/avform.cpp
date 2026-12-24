/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "avform.h"
#include "voicechangercard.h"

#include "audio/audio.h"
#include "audio/iaudiosettings.h"
#include "audio/iaudiosource.h"
#include "src/core/core.h"
#include "src/core/coreav.h"
#include "src/video/cameradevice.h"
#include "src/video/camerasource.h"
#include "src/video/ivideosettings.h"
#include "src/video/videosurface.h"
#include "src/widget/form/settingswidget.h"
#include "src/widget/style.h"
#include "src/widget/tool/recursivesignalblocker.h"
#include "src/widget/tool/screenshotgrabber.h"
#include "src/widget/translator.h"
#include "util/ranges.h"

#include <QClipboard>
#include <QComboBox>
#include <QDebug>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScreen>
#include <QShowEvent>
#include <QVBoxLayout>

#include <cassert>
#include <map>

#ifndef ALC_ALL_DEVICES_SPECIFIER
#define ALC_ALL_DEVICES_SPECIFIER ALC_DEVICE_SPECIFIER
#endif

AVForm::AVForm(IAudioControl& audio_, CoreAV* coreAV_, CameraSource& camera_,
               IAudioSettings* audioSettings_, IVideoSettings* videoSettings_, Style& style)
    : GenericForm(QPixmap(":/img/settings/av.png"), style)
    , audio(audio_)
    , coreAV{coreAV_}
    , audioSettings{audioSettings_}
    , videoSettings{videoSettings_}
    , camVideoSurface(nullptr)
    , camera(camera_)
    , style(style)
{
    setupUi(this);

    // block all child signals during initialization
    const RecursiveSignalBlocker signalBlocker(this);

    rescanButton->setCursor(Qt::PointingHandCursor);
    rescanButton->setFixedHeight(32);

    cbEnableTestSound->setChecked(audioSettings_->getEnableTestSound());
    cbEnableTestSound->setToolTip(tr("调整输出音量时播放测试音。"));

    connect(rescanButton, &QPushButton::clicked, this, &AVForm::rescanDevices);

    playbackSlider->setTracking(false);
    playbackSlider->setMaximum(totalSliderSteps);
    playbackSlider->setValue(getStepsFromValue(audioSettings_->getOutVolume(),
                                               audioSettings_->getOutVolumeMin(),
                                               audioSettings_->getOutVolumeMax()));
    playbackSlider->installEventFilter(this);

    microphoneSlider->setToolTip(tr("使用滑块设置输入设备的增益，范围为"
                                    " %1dB 到 %2dB。")
                                     .arg(audio_.minInputGain())
                                     .arg(audio_.maxInputGain()));
    microphoneSlider->setMaximum(totalSliderSteps);
    microphoneSlider->setTickPosition(QSlider::NoTicks);
    microphoneSlider->setTracking(false);
    microphoneSlider->installEventFilter(this);
    microphoneSlider->setValue(getStepsFromValue(audioSettings_->getAudioInGainDecibel(),
                                                 audio_.minInputGain(), audio_.maxInputGain()));

    audioThresholdSlider->setToolTip(tr("使用滑块设置输入设备的激活音量。"));
    audioThresholdSlider->setMaximum(totalSliderSteps);
    audioThresholdSlider->setValue(getStepsFromValue(audioSettings_->getAudioThreshold(),
                                                     audio_.minInputThreshold(),
                                                     audio_.maxInputThreshold()));
    audioThresholdSlider->setTracking(false);
    audioThresholdSlider->installEventFilter(this);

    volumeDisplay->setMaximum(totalSliderSteps);

    fillAudioQualityComboBox();
    initRemoteControlSection();

    eventsInit();

    for (QScreen* qScreen : QGuiApplication::screens()) {
        connect(qScreen, &QScreen::geometryChanged, this, &AVForm::rescanDevices);
    }
    auto* qGUIApp = qobject_cast<QGuiApplication*>(qApp);
    assert(qGUIApp);
    connect(qGUIApp, &QGuiApplication::screenAdded, this, &AVForm::trackNewScreenGeometry);
    connect(qGUIApp, &QGuiApplication::screenAdded, this, &AVForm::rescanDevices);
    connect(qGUIApp, &QGuiApplication::screenRemoved, this, &AVForm::rescanDevices);
    Translator::registerHandler([this] { retranslateUi(); }, this);
    reloadTheme();
}

AVForm::~AVForm()
{
    killVideoSurface();
    Translator::unregister(this);
}

void AVForm::reloadTheme()
{
    applySpinBoxTheming(style);
    if (voiceChangerCard) voiceChangerCard->refreshTheme();

    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor text = Style::isLightColor(bg) ? QColor(30, 30, 30) : QColor(240, 240, 240);
    const QColor fill = Style::themedInputBackground(bg);
    const QColor border = Style::themedBorder(bg);
    const QColor action = style.getColor(Style::ColorPalette::Action);
    const QColor accent = style.isTintedTheme() ? style.controlThemeColors()->accent : action;
    const QColor hover = accent.lighter(115);
    const QColor pressed = accent.darker(112);
    const QColor handleFill = accent.lighter(108);
    const qreal scale = Style::uiScaleFactor();
    for (auto* slider : {playbackSlider, microphoneSlider, audioThresholdSlider}) {
        slider->setRoundSliderScale(scale);
        slider->setRoundSliderColors(fill, accent, handleFill, hover, pressed, border);
    }
    rescanButton->setStyleSheet(
        QStringLiteral("QPushButton { background-color: %1; color: %2;"
                       " border: 1px solid %3; border-radius: 6px; padding: 0 12px;"
                       " min-height: 22px; }"
                       "QPushButton:hover { border: 2px solid %4; }")
            .arg(fill.name(), text.name(), border.name(), action.name()));

    if (remoteControlOptionsFrame) {
        const QColor panelBg = Style::isLightColor(bg) ? bg.darker(104) : bg.lighter(115);
        remoteControlOptionsFrame->setStyleSheet(
            QStringLiteral("QFrame#remoteControlOptionsFrame { background-color: %1;"
                           " border: 1px solid %2; border-radius: 8px; }")
                .arg(panelBg.name(), border.name()));
    }
    if (remotePasscodeEdit) {
        remotePasscodeEdit->setStyleSheet(
            QStringLiteral("QLineEdit { background-color: %1; color: %2;"
                           " border: 1px solid %3; border-radius: 6px; padding: 4px 8px; }"
                           "QLineEdit:focus { border: 1.5px solid %4; }")
                .arg(fill.name(), text.name(), border.name(), action.name()));
    }
    for (QPushButton* btn : {remotePasscodeGenBtn, remotePasscodeCopyBtn}) {
        if (!btn) {
            continue;
        }
        btn->setStyleSheet(
            QStringLiteral("QPushButton { background-color: %1; color: %2;"
                           " border: 1px solid %3; border-radius: 6px; padding: 4px 10px;"
                           " min-height: 22px; }"
                           "QPushButton:hover { border: 1.5px solid %4; }")
                .arg(fill.name(), text.name(), border.name(), action.name()));
    }
    if (remoteAuthHintLabel) {
        const QColor muted = Style::isLightColor(bg) ? QColor(102, 112, 133) : QColor(152, 162, 179);
        remoteAuthHintLabel->setStyleSheet(
            QStringLiteral("QLabel { color: %1; font-size: 12px; background: transparent; border: none; }")
                .arg(muted.name()));
    }
}

void AVForm::hideEvent(QHideEvent* event)
{
    audioSink.reset();
    audioSrc.reset();

    if (camVideoSurface != nullptr) {
        camVideoSurface->setSource(nullptr);
        killVideoSurface();
    }
    videoDeviceList.clear();

    GenericForm::hideEvent(event);
}

void AVForm::showEvent(QShowEvent* event)
{
    getAudioOutDevices();
    getAudioInDevices();
    createVideoSurface();
    getVideoDevices();

    if (audioSrc == nullptr) {
        audioSrc = audio.makeSource();
        if (audioSrc != nullptr) {
            connect(audioSrc.get(), &IAudioSource::volumeAvailable, this, &AVForm::setVolume);
        }
    }

    if (audioSink == nullptr) {
        audioSink = audio.makeSink();
    }

    GenericForm::showEvent(event);
}

void AVForm::open(const QString& devName, const VideoMode& mode)
{
    const QRect rect = mode.toRect();
    videoSettings->setCamVideoRes(rect);
    videoSettings->setCamVideoFPS(mode.fps);
    camera.setupDevice(devName, mode);
}

void AVForm::trackNewScreenGeometry(QScreen* qScreen) const
{
    connect(qScreen, &QScreen::geometryChanged, this, &AVForm::rescanDevices);
}

void AVForm::rescanDevices()
{
    getAudioInDevices();
    getAudioOutDevices();
    getVideoDevices();
}

void AVForm::setVolume(qreal value)
{
    volumeDisplay->setValue(getStepsFromValue(value, audio.minOutputVolume(), audio.maxOutputVolume()));
}

void AVForm::on_videoModesComboBox_currentIndexChanged(int index)
{
    assert(0 <= index && index < videoModes.size());
    const int devIndex = videoDevCombobox->currentIndex();
    assert(0 <= devIndex && devIndex < videoDeviceList.size());

    const QString devName = videoDeviceList[devIndex].first;
    const VideoMode newMode = videoModes[index];

    if (CameraDevice::isScreen(devName) && newMode == VideoMode()) {
        if (videoSettings->getScreenGrabbed()) {
            const VideoMode screenMode(videoSettings->getScreenRegion());
            open(devName, screenMode);
            return;
        }

        auto onGrabbed = [devName, this](QRect region) {
            VideoMode mode(region);
            mode.width = mode.width / 2 * 2;
            mode.height = mode.height / 2 * 2;

            // Needed, if the virtual screen origin is the top left corner of the primary screen
            const QRect screen = QApplication::primaryScreen()->virtualGeometry();
            mode.x += screen.x();
            mode.y += screen.y();

            videoSettings->setScreenRegion(mode.toRect());
            videoSettings->setScreenGrabbed(true);

            open(devName, mode);
        };

        // We're not using the platform-specific grabber here, because all we want is a rectangle
        // selection. We don't actually need a screenshot to be taken.
        //
        // Note: grabber is self-managed and will destroy itself when done.
        auto* screenshotGrabber = new ScreenshotGrabber(this);

        connect(screenshotGrabber, &ScreenshotGrabber::regionChosen, this, onGrabbed,
                Qt::QueuedConnection);
        screenshotGrabber->showGrabber();
        return;
    }

    videoSettings->setScreenGrabbed(false);
    open(devName, newMode);
}

void AVForm::selectBestModes(QVector<VideoMode>& allVideoModes)
{
    if (allVideoModes.isEmpty()) {
        qCritical() << "Trying to select best mode from empty modes list";
        return;
    }

    // Identify the best resolutions available for the supposed XXXXp resolutions.
    constexpr std::array<std::pair<int, VideoMode>, 8> idealModes{{
        {120, VideoMode(160, 120)},    // 1
        {240, VideoMode(430, 240)},    // 2
        {360, VideoMode(640, 360)},    // 3
        {480, VideoMode(854, 480)},    // 4
        {720, VideoMode(1280, 720)},   // 5
        {1080, VideoMode(1920, 1080)}, // 6
        {1440, VideoMode(2560, 1440)}, // 7
        {2160, VideoMode(3840, 2160)}, // 8
    }};

    std::map<int, int> bestModeIndices;
    for (int i = 0; i < allVideoModes.size(); ++i) {
        const VideoMode mode = allVideoModes[i];

        // PS3-Cam protection, everything above 60fps makes no sense
        if (mode.fps > 60)
            continue;

        for (const auto& [res, idealMode] : idealModes) {
            // don't take approximately correct resolutions unless they really
            // are close
            if (mode.norm(idealMode) > idealMode.tolerance())
                continue;

            if (!bestModeIndices.contains(res)) {
                bestModeIndices[res] = i;
                continue;
            }

            const VideoMode best = allVideoModes[bestModeIndices[res]];
            if (mode.norm(idealMode) < best.norm(idealMode)) {
                bestModeIndices[res] = i;
                continue;
            }

            if (mode.norm(idealMode) == best.norm(idealMode)) {
                // prefer higher FPS and "better" pixel formats
                if (mode.fps > best.fps) {
                    bestModeIndices[res] = i;
                    continue;
                }

                const bool better =
                    CameraDevice::betterPixelFormat(mode.pixel_format, best.pixel_format);
                if (mode.fps >= best.fps && better)
                    bestModeIndices[res] = i;
            }
        }
    }

    QVector<VideoMode> newVideoModes;
    for (const auto& [_, modeIndex] : qtox::views::reverse(bestModeIndices)) {
        const VideoMode mode_ = allVideoModes[modeIndex];

        if (newVideoModes.empty()) {
            newVideoModes.push_back(mode_);
        } else {
            const int size = getModeSize(mode_);
            auto result = std::find_if(newVideoModes.cbegin(), newVideoModes.cend(),
                                       [size](VideoMode mode) { return getModeSize(mode) == size; });

            if (result == newVideoModes.end())
                newVideoModes.push_back(mode_);
        }
    }
    allVideoModes = newVideoModes;
}

void AVForm::fillCameraModesComboBox()
{
    qDebug() << "selected Modes:";
    const bool previouslyBlocked = videoModesComboBox->blockSignals(true);
    videoModesComboBox->clear();

    for (auto mode : videoModes) {
        QString str;
        const std::string pixelFormat =
            CameraDevice::getPixelFormatString(mode.pixel_format).toStdString();
        qDebug("width: %d, height: %d, fps: %f, pixel format: %s", mode.width, mode.height,
               static_cast<double>(mode.fps), pixelFormat.c_str());

        if ((mode.height != 0) && (mode.width != 0)) {
            str += QString("%1p").arg(mode.height);
        } else {
            str += tr("默认分辨率");
        }

        videoModesComboBox->addItem(str);
    }

    if (videoModes.isEmpty())
        videoModesComboBox->addItem(tr("默认分辨率"));

    videoModesComboBox->blockSignals(previouslyBlocked);
}

int AVForm::searchPreferredIndex()
{
    const QRect prefRes = videoSettings->getCamVideoRes();
    const float prefFPS = videoSettings->getCamVideoFPS();

    for (int i = 0; i < videoModes.size(); ++i) {
        const VideoMode mode = videoModes[i];
        if (mode.width == prefRes.width() && mode.height == prefRes.height()
            && (qAbs(mode.fps - prefFPS) < 0.0001f)) {
            return i;
        }
    }

    return -1;
}

void AVForm::fillScreenModesComboBox()
{
    const bool previouslyBlocked = videoModesComboBox->blockSignals(true);
    videoModesComboBox->clear();

    for (int i = 0; i < videoModes.size(); ++i) {
        const VideoMode mode = videoModes[i];
        const std::string pixelFormat =
            CameraDevice::getPixelFormatString(mode.pixel_format).toStdString();
        qDebug("%dx%d+%d,%d fps: %f, pixel format: %s", mode.width, mode.height, mode.x, mode.y,
               static_cast<double>(mode.fps), pixelFormat.c_str());

        QString name;
        if ((mode.width != 0) && (mode.height != 0))
            name = tr("屏幕 %1").arg(i + 1);
        else
            name = tr("选择区域");

        videoModesComboBox->addItem(name);
    }

    videoModesComboBox->blockSignals(previouslyBlocked);
}

void AVForm::fillAudioQualityComboBox()
{
    const bool previouslyBlocked = audioQualityComboBox->blockSignals(true);

    audioQualityComboBox->addItem(tr("高（64 kBps）"), 64);
    audioQualityComboBox->addItem(tr("中（32 kBps）"), 32);
    audioQualityComboBox->addItem(tr("低（16 kBps）"), 16);
    audioQualityComboBox->addItem(tr("极低（8 kBps）"), 8);

    const int currentBitrate = audioSettings->getAudioBitrate();
    const int index = audioQualityComboBox->findData(currentBitrate);

    audioQualityComboBox->setCurrentIndex(index);
    audioQualityComboBox->blockSignals(previouslyBlocked);
}

void AVForm::updateVideoModes(int curIndex)
{
    if (curIndex < 0 || curIndex >= videoDeviceList.size()) {
        qWarning() << "Invalid index:" << curIndex;
        return;
    }
    const QString devName = videoDeviceList[curIndex].first;
    QVector<VideoMode> allVideoModes = CameraDevice::getVideoModes(devName);

    qDebug("available Modes:");
    const bool isScreen = CameraDevice::isScreen(devName);
    if (isScreen) {
        // Add extra video mode to region selection
        allVideoModes.push_back(VideoMode());
        videoModes = allVideoModes;
        fillScreenModesComboBox();
    } else {
        selectBestModes(allVideoModes);
        videoModes = allVideoModes;
        fillCameraModesComboBox();
    }

    const int preferredIndex = searchPreferredIndex();
    if (preferredIndex != -1) {
        videoSettings->setScreenGrabbed(false);
        videoModesComboBox->blockSignals(true);
        videoModesComboBox->setCurrentIndex(preferredIndex);
        videoModesComboBox->blockSignals(false);
        open(devName, videoModes[preferredIndex]);
        return;
    }

    if (isScreen) {
        const QRect rect = videoSettings->getScreenRegion();
        const VideoMode mode(rect);

        videoSettings->setScreenGrabbed(true);
        videoModesComboBox->setCurrentIndex(videoModes.size() - 1);
        open(devName, mode);
        return;
    }

    // If the user hasn't set a preferred resolution yet,
    // we'll pick the resolution in the middle of the list,
    // and the best FPS for that resolution.
    // If we picked the lowest resolution, the quality would be awful
    // but if we picked the largest, FPS would be bad and thus quality bad too.
    const int mid = (videoModes.size() - 1) / 2;
    videoModesComboBox->setCurrentIndex(mid);
}

void AVForm::on_videoDevCombobox_currentIndexChanged(int index)
{
    assert(0 <= index && index < videoDeviceList.size());

    videoSettings->setScreenGrabbed(false);
    const QString dev = videoDeviceList[index].first;
    videoSettings->setVideoDev(dev);
    const bool previouslyBlocked = videoModesComboBox->blockSignals(true);
    updateVideoModes(index);
    videoModesComboBox->blockSignals(previouslyBlocked);

    if (videoSettings->getScreenGrabbed()) {
        return;
    }

    const int modeIndex = videoModesComboBox->currentIndex();
    VideoMode mode = VideoMode();
    if (0 <= modeIndex && modeIndex < videoModes.size()) {
        mode = videoModes[modeIndex];
    }

    camera.setupDevice(dev, mode);
    if (dev == "none") {
        coreAV->sendNoVideo();
    }
}

void AVForm::on_audioQualityComboBox_currentIndexChanged(int index)
{
    std::ignore = index;
    audioSettings->setAudioBitrate(audioQualityComboBox->currentData().toInt());
}

void AVForm::getVideoDevices()
{
    const QString settingsInDev = videoSettings->getVideoDev();
    int videoDevIndex = 0;
    videoDeviceList = CameraDevice::getDeviceList();
    // prevent currentIndexChanged to be fired while adding items
    videoDevCombobox->blockSignals(true);
    videoDevCombobox->clear();
    for (const QPair<QString, QString>& device : videoDeviceList) {
        videoDevCombobox->addItem(device.second);
        if (device.first == settingsInDev)
            videoDevIndex = videoDevCombobox->count() - 1;
    }
    videoDevCombobox->setCurrentIndex(videoDevIndex);
    videoDevCombobox->blockSignals(false);
    updateVideoModes(videoDevIndex);
}

int AVForm::getModeSize(VideoMode mode)
{
    return qRound(mode.height / 120.0) * 120;
}

void AVForm::getAudioInDevices()
{
    QStringList deviceNames;
        deviceNames << tr("禁用") << audio.inDeviceNames();

    inDevCombobox->blockSignals(true);
    inDevCombobox->clear();
    inDevCombobox->addItems(deviceNames);
    inDevCombobox->blockSignals(false);

    int idx = 0;
    const bool enabled = audioSettings->getAudioInDevEnabled();
    if (enabled && deviceNames.size() > 1) {
        const QString dev = audioSettings->getInDev();
        idx = qMax(deviceNames.indexOf(dev), 1);
    }
    inDevCombobox->setCurrentIndex(idx);
}

void AVForm::getAudioOutDevices()
{
    QStringList deviceNames;
        deviceNames << tr("禁用") << audio.outDeviceNames();

    outDevCombobox->blockSignals(true);
    outDevCombobox->clear();
    outDevCombobox->addItems(deviceNames);
    outDevCombobox->blockSignals(false);

    int idx = 0;
    const bool enabled = audioSettings->getAudioOutDevEnabled();
    if (enabled && deviceNames.size() > 1) {
        const QString dev = audioSettings->getOutDev();
        idx = qMax(deviceNames.indexOf(dev), 1);
    }
    outDevCombobox->setCurrentIndex(idx);
}

void AVForm::on_inDevCombobox_currentIndexChanged(int deviceIndex)
{
    const bool inputEnabled = deviceIndex > 0;
    audioSettings->setAudioInDevEnabled(inputEnabled);

    QString deviceName{};
    if (inputEnabled) {
        deviceName = inDevCombobox->itemText(deviceIndex);
    }

    const QString oldName = audioSettings->getInDev();
    if (oldName != deviceName) {
        audioSettings->setInDev(deviceName);
        audio.reinitInput(deviceName);
        audioSrc = audio.makeSource();
        if (audioSrc != nullptr) {
            connect(audioSrc.get(), &IAudioSource::volumeAvailable, this, &AVForm::setVolume);
        }
    }

    microphoneSlider->setEnabled(inputEnabled);
    if (!inputEnabled) {
        volumeDisplay->setValue(volumeDisplay->minimum());
    }
}

void AVForm::on_outDevCombobox_currentIndexChanged(int deviceIndex)
{
    const bool outputEnabled = deviceIndex > 0;
    audioSettings->setAudioOutDevEnabled(outputEnabled);

    QString deviceName{};
    if (outputEnabled) {
        deviceName = outDevCombobox->itemText(deviceIndex);
    }

    const QString oldName = audioSettings->getOutDev();

    if (oldName != deviceName) {
        audioSettings->setOutDev(deviceName);
        audio.reinitOutput(deviceName);
        audioSink = audio.makeSink();
    }

    playbackSlider->setEnabled(outputEnabled);
}

void AVForm::on_playbackSlider_valueChanged(int sliderSteps)
{
    const int settingsVolume = getValueFromSteps(sliderSteps, audioSettings->getOutVolumeMin(),
                                                 audioSettings->getOutVolumeMax());
    audioSettings->setOutVolume(settingsVolume);

    if (audio.isOutputReady()) {
        const qreal volume =
            getValueFromSteps(sliderSteps, audio.minOutputVolume(), audio.maxOutputVolume());
        audio.setOutputVolume(volume);

        if (cbEnableTestSound->isChecked() && audioSink) {
            audioSink->playMono16Sound(IAudioSink::Sound::Test);
        }
    }
}

void AVForm::on_cbEnableTestSound_stateChanged()
{
    audioSettings->setEnableTestSound(cbEnableTestSound->isChecked());

    if (cbEnableTestSound->isChecked() && audio.isOutputReady() && audioSink) {
        audioSink->playMono16Sound(IAudioSink::Sound::Test);
    }
}

void AVForm::on_microphoneSlider_valueChanged(int sliderSteps)
{
    const qreal dB = getValueFromSteps(sliderSteps, audio.minInputGain(), audio.maxInputGain());
    audioSettings->setAudioInGainDecibel(dB);
    audio.setInputGain(dB);
}

void AVForm::on_audioThresholdSlider_valueChanged(int sliderSteps)
{
    const qreal normThreshold =
        getValueFromSteps(sliderSteps, audio.minInputThreshold(), audio.maxInputThreshold());
    audioSettings->setAudioThreshold(normThreshold);
    audio.setInputThreshold(normThreshold);
}
void AVForm::createVideoSurface()
{
    if (camVideoSurface != nullptr)
        return;

    camVideoSurface = new VideoSurface(QPixmap(), CamFrame);
    camVideoSurface->setObjectName(QStringLiteral("CamVideoSurface"));
    camVideoSurface->setMinimumSize(QSize(160, 90));
    gridLayout->setContentsMargins(0, 0, 0, 0);
    gridLayout->setSpacing(0);
    CamFrame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    camVideoSurface->setPreviewAutoFit(true);
    camVideoSurface->setSource(&camera);
    gridLayout->addWidget(camVideoSurface, 0, 0, 1, 1);
}

void AVForm::killVideoSurface()
{
    if (camVideoSurface == nullptr)
        return;

    QLayoutItem* child;
    while ((child = gridLayout->takeAt(0)) != nullptr)
        delete child;

    camVideoSurface->close();
    delete camVideoSurface;
    camVideoSurface = nullptr;
}

void AVForm::retranslateUi()
{
    Ui::AVForm::retranslateUi(this);
}

QString AVForm::generateRemotePasscode()
{
    static const char kAlphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
    QString code;
    code.reserve(6);
    for (int i = 0; i < 6; ++i) {
        const quint32 idx = QRandomGenerator::global()->bounded(static_cast<quint32>(sizeof(kAlphabet) - 1));
        code.append(QLatin1Char(kAlphabet[idx]));
    }
    return code;
}

void AVForm::initRemoteControlSection()
{
    if (!videoSettings || !cbRemoteControl || !verticalLayout) {
        return;
    }

    cbRemoteControl->setChecked(videoSettings->getRemoteControlEnabled());

    remoteControlOptionsFrame = new QFrame(videoGroup);
    remoteControlOptionsFrame->setObjectName(QStringLiteral("remoteControlOptionsFrame"));
    auto* optLayout = new QVBoxLayout(remoteControlOptionsFrame);
    optLayout->setContentsMargins(12, 10, 12, 10);
    optLayout->setSpacing(8);

    auto* authRow = new QHBoxLayout();
    authRow->setSpacing(8);
    auto* authLabel = new QLabel(tr("授权方式"), remoteControlOptionsFrame);
    remoteAuthModeCombo = new QComboBox(remoteControlOptionsFrame);
    remoteAuthModeCombo->addItem(tr("每次弹窗确认"), 0);
    remoteAuthModeCombo->addItem(tr("信任好友免确认"), 1);
    remoteAuthModeCombo->addItem(tr("口令验证"), 2);
    remoteAuthModeCombo->setToolTip(
        tr("每次弹窗确认（推荐）：对方请求控制时需您点击同意。\n"
           "信任好友免确认：仅在好友详情页开启“远程控制信任”的好友可直接连入。\n"
           "口令验证：对方需输入下方设定的协助口令方可连入。"));
    const int savedMode = qBound(0, videoSettings->getRemoteControlAuthMode(), 2);
    remoteAuthModeCombo->setCurrentIndex(savedMode);
    authRow->addWidget(authLabel);
    authRow->addWidget(remoteAuthModeCombo, 1);
    optLayout->addLayout(authRow);

    remotePasscodeRow = new QWidget(remoteControlOptionsFrame);
    auto* passLayout = new QHBoxLayout(remotePasscodeRow);
    passLayout->setContentsMargins(0, 0, 0, 0);
    passLayout->setSpacing(6);
    auto* passLabel = new QLabel(tr("协助口令"), remotePasscodeRow);
    remotePasscodeEdit = new QLineEdit(remotePasscodeRow);
    remotePasscodeEdit->setMaxLength(16);
    remotePasscodeEdit->setPlaceholderText(tr("设置 6-8 位数字或字母口令"));
    remotePasscodeEdit->setText(videoSettings->getRemoteControlPasscode());
    remotePasscodeGenBtn = new QPushButton(tr("随机生成"), remotePasscodeRow);
    remotePasscodeCopyBtn = new QPushButton(tr("复制"), remotePasscodeRow);
    remotePasscodeGenBtn->setCursor(Qt::PointingHandCursor);
    remotePasscodeCopyBtn->setCursor(Qt::PointingHandCursor);
    passLayout->addWidget(passLabel);
    passLayout->addWidget(remotePasscodeEdit, 1);
    passLayout->addWidget(remotePasscodeGenBtn);
    passLayout->addWidget(remotePasscodeCopyBtn);
    optLayout->addWidget(remotePasscodeRow);

    remoteAuthHintLabel = new QLabel(remoteControlOptionsFrame);
    remoteAuthHintLabel->setWordWrap(true);
    optLayout->addWidget(remoteAuthHintLabel);

    cbRemoteAllowClipboard = new ToggleSwitch(remoteControlOptionsFrame);
    cbRemoteAllowClipboard->setText(tr("同步剪贴板"));
    cbRemoteAllowClipboard->setToolTip(tr("开启后，远程控制期间允许双向同步剪贴板文本内容"));
    cbRemoteAllowClipboard->setChecked(videoSettings->getRemoteControlAllowClipboard());
    optLayout->addWidget(cbRemoteAllowClipboard);

    cbRemoteBlockHotkeys = new ToggleSwitch(remoteControlOptionsFrame);
    cbRemoteBlockHotkeys->setText(tr("拦截高危快捷键"));
    cbRemoteBlockHotkeys->setToolTip(tr("开启后，自动拦截对方发送的锁屏、关机、Ctrl+Alt+Del 等系统高危组合键"));
    cbRemoteBlockHotkeys->setChecked(videoSettings->getRemoteControlBlockDangerousHotkeys());
    optLayout->addWidget(cbRemoteBlockHotkeys);

    cbRemoteRestoreCamera = new ToggleSwitch(remoteControlOptionsFrame);
    cbRemoteRestoreCamera->setText(tr("结束后恢复摄像头"));
    cbRemoteRestoreCamera->setToolTip(tr("开启后，停止屏幕共享或远程控制时自动切回原摄像头画面"));
    cbRemoteRestoreCamera->setChecked(videoSettings->getRemoteControlRestoreCamera());
    optLayout->addWidget(cbRemoteRestoreCamera);

    const int camIndex = verticalLayout->indexOf(CamFrame);
    verticalLayout->insertWidget(camIndex >= 0 ? camIndex : 1, remoteControlOptionsFrame);

    connect(cbRemoteControl, &QCheckBox::toggled, this, [this](bool checked) {
        videoSettings->setRemoteControlEnabled(checked);
        updateRemoteControlVisibility();
    });
    connect(remoteAuthModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int idx) {
                const int mode = remoteAuthModeCombo->itemData(idx).toInt();
                videoSettings->setRemoteControlAuthMode(mode);
                if (mode == 2 && remotePasscodeEdit->text().trimmed().isEmpty()) {
                    const QString generated = generateRemotePasscode();
                    remotePasscodeEdit->setText(generated);
                    videoSettings->setRemoteControlPasscode(generated);
                }
                updateRemoteControlVisibility();
            });
    connect(remotePasscodeEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        videoSettings->setRemoteControlPasscode(text.trimmed());
    });
    connect(remotePasscodeGenBtn, &QPushButton::clicked, this, [this] {
        const QString generated = generateRemotePasscode();
        remotePasscodeEdit->setText(generated);
        videoSettings->setRemoteControlPasscode(generated);
    });
    connect(remotePasscodeCopyBtn, &QPushButton::clicked, this, [this] {
        if (auto* cb = QGuiApplication::clipboard()) {
            cb->setText(remotePasscodeEdit->text().trimmed());
        }
    });
    connect(cbRemoteAllowClipboard, &QCheckBox::toggled, this, [this](bool checked) {
        videoSettings->setRemoteControlAllowClipboard(checked);
    });
    connect(cbRemoteBlockHotkeys, &QCheckBox::toggled, this, [this](bool checked) {
        videoSettings->setRemoteControlBlockDangerousHotkeys(checked);
    });
    connect(cbRemoteRestoreCamera, &QCheckBox::toggled, this, [this](bool checked) {
        videoSettings->setRemoteControlRestoreCamera(checked);
    });

    updateRemoteControlVisibility();
}

void AVForm::updateRemoteControlVisibility()
{
    if (!remoteControlOptionsFrame || !cbRemoteControl || !remoteAuthModeCombo) {
        return;
    }
    const bool enabled = cbRemoteControl->isChecked();
    remoteControlOptionsFrame->setVisible(enabled);
    if (!enabled) {
        return;
    }
    const int mode = remoteAuthModeCombo->currentData().toInt();
    remotePasscodeRow->setVisible(mode == 2);

    QStringList hints;
    if (QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive)) {
        hints.append(tr("Wayland 提示：首次被控需通过系统门户授权。"));
    }
    remoteAuthHintLabel->setText(hints.join(QStringLiteral("\n")));
    remoteAuthHintLabel->setVisible(!hints.isEmpty());
}

int AVForm::getStepsFromValue(qreal val, qreal valMin, qreal valMax) const
{
    const float norm = (val - valMin) / (valMax - valMin);
    return norm * totalSliderSteps;
}

qreal AVForm::getValueFromSteps(int steps, qreal valMin, qreal valMax) const
{
    return (static_cast<qreal>(steps) / totalSliderSteps) * (valMax - valMin) + valMin;
}


void AVForm::addVoiceChangerCard(Settings& settings)
{
    if (voiceChangerCard) return;
    voiceChangerCard = new VoiceChangerCard(settings,style,scrollAreaWidgetContents,&audio);
    verticalLayout_5->insertWidget(verticalLayout_5->indexOf(audioGroup)+1,voiceChangerCard);
    eventsInit();
    voiceChangerCard->refreshTheme();
}
