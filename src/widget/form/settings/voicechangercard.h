/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QGroupBox>
#include <QByteArray>
#include <array>
#include <memory>
#include "src/audio/voicechanger/voicechanger.h"
class Settings; class Style; class ToggleSwitch;
namespace VoiceChange { class ModelJob; }
class QProgressBar;
class QComboBox; class QSlider; class QLabel; class QPushButton;
class QGridLayout; class QTimer; class VoiceRecorder; class IAudioSink; class IAudioControl;
class VoiceChangerCard : public QGroupBox {
    Q_OBJECT
public:
    VoiceChangerCard(Settings& settings, Style& style, QWidget* parent = nullptr, IAudioControl* previewAudio = nullptr);
    ~VoiceChangerCard() override;
    void refreshTheme();
protected:
    void hideEvent(QHideEvent*) override;
    void resizeEvent(QResizeEvent*) override;
private:
    VoiceChange::Options draft() const;
    void load(VoiceChange::Options);
    void updateAvailability();
    void apply();
    void preview();
    void finishPreview();
    void playPreview();
    void refreshModelState();
    void selectPreset(VoiceChange::Preset preset);

    void cancelPreview();
    IAudioControl* previewAudio;
    Settings& settings;
    Style& style;
    ToggleSwitch* enabled;
    QComboBox* engine;
    QComboBox* references;
    QPushButton* downloadModels;
    QLabel* modelState;
    QLabel* downloadDetails;
    QProgressBar* downloadProgress;
    QWidget* modelControls;
    QWidget* dspControls;
    QComboBox* mode;
    QWidget* controls;
    QWidget* privateControls;
    QGridLayout* presetsLayout;
    std::array<QPushButton*,5> presets{};
    std::array<QSlider*,6> sliders{};
    std::array<QLabel*,6> values{};
    QPushButton* audition;
    QLabel* status;
    QTimer* timer;
    VoiceChange::Preset selectedPreset = VoiceChange::Preset::Robot;
    bool loading = false, playing = false;
    int presetColumns = 0;
    std::unique_ptr<VoiceRecorder> recorder;
    std::unique_ptr<IAudioSink> sink;
    QByteArray previewPcm;
};
