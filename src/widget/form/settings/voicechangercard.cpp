/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "voicechangercard.h"
#include "src/audio/voicechanger/modeljob.h"
#include "src/audio/voicechanger/modelassets.h"
#include <QProgressBar>
#include <QFileInfo>
#include <QLocale>
#include "src/persistence/settings.h"
#include "src/widget/style.h"
#include "src/widget/widget.h"
#include "src/widget/voicerecorder.h"
#include "src/widget/tool/combopopuplayout.h"
#include "src/widget/tool/roundhandleslider.h"
#include "src/widget/form/settings/toggleswitch.h"
#include "audio/iaudiocontrol.h"
#include "audio/iaudiosink.h"
#include <QComboBox>
#include <QGridLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QMessageBox>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <cstring>
#include <algorithm>
using namespace VoiceChange;
namespace {
struct Row { const char* text; const char* tip; int Options::* member; int min, max; };
const std::array<Row,6> rows{{
    {"声音强度","调节整体变声程度；零强度保留原声。",&Options::intensity,0,100},
    {"音调偏移","改变音高，质量模式保持录音时长。",&Options::pitch,-12,12},
    {"音色变化","调节频谱染色，让声音更厚或更柔和。",&Options::formant,0,100},
    {"随机抖动","轻微随机改变音调。",&Options::jitter,0,100},
    {"语速微调","轻微随机改变语速；会影响录音时长。",&Options::speed,0,100},
    {"噪声注入","随语音加入少量噪声，静音时不持续加噪。",&Options::noise,0,100}
}};
}
VoiceChangerCard::VoiceChangerCard(Settings& s, Style& theme, QWidget* parent, IAudioControl* audio)
    : QGroupBox(tr("变声设置"),parent), previewAudio(audio), settings(s), style(theme)
{
    setObjectName(QStringLiteral("voiceChangerCard"));
    setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);
    auto* layout = new QVBoxLayout(this);
    layout->setAlignment(Qt::AlignTop);
    auto* heading=new QHBoxLayout;
    auto* title=new QLabel(tr("语音变声"),this);
    auto titleFont=title->font();titleFont.setWeight(QFont::DemiBold);title->setFont(titleFont);
    heading->addWidget(title);heading->addStretch();
    enabled = new ToggleSwitch(QString(),this);heading->addWidget(enabled);
    enabled->setObjectName(QStringLiteral("voiceChangerEnabled"));
    enabled->setAccessibleName(tr("启用语音变声"));
    enabled->setToolTip(tr("只处理语音消息，不改变语音或视频通话。"));
    layout->addLayout(heading);
    controls = new QWidget(this);
    auto* outer=new QVBoxLayout(controls);outer->setContentsMargins(0,0,0,0);outer->setAlignment(Qt::AlignTop);
    auto* engineRow=new QHBoxLayout;
    engineRow->addWidget(new QLabel(tr("转换方式"),controls));
    engine=new QComboBox(controls);engine->setObjectName(QStringLiteral("voiceEngine"));
#ifdef Q_OS_ANDROID
    engine->addItems({tr("普通变声")});
#else
    engine->addItems({tr("普通变声"),tr("模型变声")});
#endif
    ComboPopupLayout::apply(engine,style);
    engineRow->addWidget(engine,1);outer->addLayout(engineRow);
    dspControls=new QWidget(controls);auto* body = new QVBoxLayout(dspControls);
    body->setContentsMargins(0,0,0,0);
    body->setAlignment(Qt::AlignTop);
    auto* modeRow = new QHBoxLayout;
    modeRow->addWidget(new QLabel(tr("保护模式"),controls));
    mode = new QComboBox(controls); mode->setObjectName(QStringLiteral("voiceChangerMode"));
    mode->addItems({tr("音质优先"),tr("隐私优先")});
    ComboPopupLayout::apply(mode,style);
    modeRow->addWidget(mode,1); body->addLayout(modeRow);
    auto* presetsHost = new QWidget(controls);
    presetsLayout = new QGridLayout(presetsHost); presetsLayout->setContentsMargins(0,0,0,0);
    const QStringList names{tr("机器人"),tr("低沉"),tr("尖细"),tr("模糊"),tr("自定义")};
    for (int i=0;i<5;++i) {
        presets[i]=new QPushButton(names[i],presetsHost); presets[i]->setCheckable(true);
        presets[i]->setObjectName(QStringLiteral("voicePreset%1").arg(i));
        presetsLayout->addWidget(presets[i],i/3,i%3);
        connect(presets[i],&QPushButton::clicked,this,[this,i]{
            selectPreset(static_cast<Preset>(i));
        });
    }
    body->addWidget(presetsHost);
    privateControls = new QWidget(controls);
    auto* extras = new QVBoxLayout(privateControls); extras->setContentsMargins(0,0,0,0);
    for (size_t i=0;i<rows.size();++i) {
        auto* section = new QWidget(controls); auto* row = new QVBoxLayout(section);
        row->setContentsMargins(0,0,0,0);
        auto* header = new QHBoxLayout;
        auto* label=new QLabel(tr(rows[i].text),section); label->setToolTip(tr(rows[i].tip));
        header->addWidget(label); header->addStretch();
        values[i]=new QLabel(section); header->addWidget(values[i]); row->addLayout(header);
        sliders[i]=new RoundHandleSlider(section);
        sliders[i]->setObjectName(QStringLiteral("voiceParameter%1").arg(i));
        sliders[i]->setRange(rows[i].min,rows[i].max);
        sliders[i]->setToolTip(tr(rows[i].tip));
        row->addWidget(sliders[i]);
        if (i<3) body->addWidget(section); else extras->addWidget(section);
        connect(sliders[i],&QSlider::valueChanged,this,[this,i](int value){
            values[i]->setText(i==1 ? tr("%1 半音").arg(value) : tr("%1%").arg(value));
            if (!loading && i != 0) {
                selectedPreset=Preset::Custom;
                for (int j=0;j<5;++j) presets[j]->setChecked(j==4);
            }
        });
    }
    body->addWidget(privateControls);outer->addWidget(dspControls);
    modelControls=new QWidget(controls);auto* modelLayout=new QVBoxLayout(modelControls);
    modelLayout->setContentsMargins(0,0,0,0);modelLayout->setAlignment(Qt::AlignTop);
    auto* voiceRow=new QHBoxLayout;
    voiceRow->addWidget(new QLabel(tr("声线"),modelControls));
    references=new QComboBox(modelControls);references->setObjectName(QStringLiteral("voiceReferenceChoices"));
    const QStringList voiceNames{tr("男声一"),tr("男声二"),tr("女声一"),tr("女声二"),tr("中性一"),tr("中性二")};
    const QStringList ids{QStringLiteral("male-1"),QStringLiteral("male-2"),QStringLiteral("female-1"),
        QStringLiteral("female-2"),QStringLiteral("neutral-1"),QStringLiteral("neutral-2")};
    for(int i=0;i<qMin(voiceNames.size(),ids.size());++i)references->addItem(voiceNames[i],ids[i]);
    ComboPopupLayout::apply(references,style);voiceRow->addWidget(references,1);modelLayout->addLayout(voiceRow);
    auto* stateRow=new QHBoxLayout;
    modelState=new QLabel(tr("未下载"),modelControls);stateRow->addWidget(modelState,1);
    downloadModels=new QPushButton(tr("下载模型"),modelControls);downloadModels->setObjectName(QStringLiteral("voiceModelDownload"));
    downloadModels->setToolTip(tr("仅下载量化模型、推理组件和所选声线。支持暂停续传，录音只在本机处理。"));
    stateRow->addWidget(downloadModels);modelLayout->addLayout(stateRow);
    downloadProgress=new QProgressBar(modelControls);downloadProgress->setObjectName(QStringLiteral("voiceModelDownloadProgress"));
    downloadProgress->setRange(0,1000);downloadProgress->setVisible(false);modelLayout->addWidget(downloadProgress);
    downloadDetails=new QLabel(modelControls);downloadDetails->setVisible(false);modelLayout->addWidget(downloadDetails);
    outer->addWidget(modelControls);layout->addWidget(controls);
    auto& assets=ModelAssets::instance();
    connect(&assets,&ModelAssets::changed,this,&VoiceChangerCard::refreshModelState);
    connect(&assets,&ModelAssets::progress,this,[this](qint64 received,qint64 total,qint64 speed){
        if(ModelAssets::instance().state()!=ModelAssets::State::Downloading)return;
        downloadProgress->setRange(0,1000);downloadProgress->setValue(total?static_cast<int>(received*1000/total):0);
        downloadProgress->setFormat(tr("%1%").arg(total?received*100/total:0));
        downloadDetails->setText(tr("%1 / %2 · %3/s").arg(QLocale().formattedDataSize(received),
            QLocale().formattedDataSize(total),QLocale().formattedDataSize(speed)));
    });
    connect(downloadModels,&QPushButton::clicked,this,[this]{
        auto& store=ModelAssets::instance();
        if(store.state()==ModelAssets::State::Downloading || store.state()==ModelAssets::State::Checking)store.pause();
        else store.download(references->currentData().toString());
    });
    connect(engine,&QComboBox::currentIndexChanged,this,[this]{
        updateAvailability();
        if(!loading && enabled->isChecked() && engine->currentIndex()==1)
            ModelAssets::instance().inspect(references->currentData().toString());
    });
    connect(references,&QComboBox::currentIndexChanged,this,[this]{
        if(!loading && enabled->isChecked() && engine->currentIndex()==1)
            ModelAssets::instance().inspect(references->currentData().toString());
        refreshModelState();
    });
    auto* actions=new QHBoxLayout;
    audition=new QPushButton(tr("试听效果"),this);
    audition->setToolTip(tr("录制后只在本机试听，不保存或发送。"));
    auto* save=new QPushButton(tr("应用设置"),this);
    auto* reset=new QPushButton(tr("恢复默认"),this);
    actions->addWidget(audition,1); actions->addWidget(save,1); actions->addWidget(reset,1);
    auto* actionHost=new QWidget(this);actionHost->setLayout(actions);actionHost->setObjectName(QStringLiteral("voiceActionHost"));layout->addWidget(actionHost);
    status=new QLabel(this);
    setToolTip(tr("仅处理语音消息，不影响通话。变声不保证匿名。"));
    status->setVisible(false);
    status->setWordWrap(true); layout->addWidget(status);
    timer=new QTimer(this); timer->setSingleShot(true);
    connect(timer,&QTimer::timeout,this,[this]{
        if (playing) cancelPreview(); else finishPreview();
    });
    connect(audition,&QPushButton::clicked,this,&VoiceChangerCard::preview);
    connect(save,&QPushButton::clicked,this,&VoiceChangerCard::apply);
    connect(reset,&QPushButton::clicked,this,[this]{
        QMessageBox box(QMessageBox::Question,tr("恢复默认"),
            tr("恢复默认变声参数并关闭变声？"),QMessageBox::Yes|QMessageBox::No,this);
        style.applyThemeToMessageBox(&box);
        if (box.exec()==QMessageBox::Yes) { cancelPreview(); load(Options{}); apply(); }
    });
    connect(enabled,&QCheckBox::toggled,this,[this]{
        if (!enabled->isChecked()) cancelPreview();
        updateAvailability();
        if(!loading && enabled->isChecked() && engine->currentIndex()==1)
            ModelAssets::instance().inspect(references->currentData().toString());
    });
    connect(mode,&QComboBox::currentIndexChanged,this,[this](int index){
        if (!loading && selectedPreset!=Preset::Custom) {
            Q_UNUSED(index);
            selectPreset(selectedPreset);
        }
        updateAvailability();
    });
    auto initial=settings.getVoiceChangerOptions();
    // 旧本机路径只用于迁移声线选择；新界面不再依赖开发者电脑的路径。
    const auto oldVoice=QFileInfo(QString::fromStdString(initial.referenceAudio)).completeBaseName();
    if(references->findData(oldVoice)>=0)initial.referenceId=oldVoice.toStdString();
    initial.managedModel=true;
    load(initial);refreshTheme();
    if(initial.enabled && initial.useModel)ModelAssets::instance().inspect(references->currentData().toString());
}
VoiceChangerCard::~VoiceChangerCard() { cancelPreview(); }
Options VoiceChangerCard::draft() const {
    Options o; o.enabled=enabled->isChecked(); o.mode=static_cast<Mode>(mode->currentIndex());
    o.preset=selectedPreset;o.useModel=engine->currentIndex()==1;o.quantized=true;
    o.managedModel=true;o.referenceId=references->currentData().toString().toStdString();
    for (size_t i=0;i<rows.size();++i) o.*(rows[i].member)=sliders[i]->value();
    return o.normalized();
}
void VoiceChangerCard::load(Options o) {
    loading=true; o=o.normalized();
    { const QSignalBlocker block(enabled); enabled->setChecked(o.enabled); }
    engine->setCurrentIndex(o.useModel?1:0);
    const auto refIndex=references->findData(QString::fromStdString(o.referenceId));
    references->setCurrentIndex(refIndex>=0?refIndex:0);
    mode->setCurrentIndex(static_cast<int>(o.mode)); selectedPreset=o.preset;
    for (size_t i=0;i<rows.size();++i) {
        sliders[i]->setValue(o.*(rows[i].member));
        const int v=sliders[i]->value();
        values[i]->setText(i==1 ? tr("%1 半音").arg(v) : tr("%1%").arg(v));
    }
    for (int i=0;i<5;++i) presets[i]->setChecked(i==static_cast<int>(o.preset));
    loading=false; updateAvailability();
}
void VoiceChangerCard::updateAvailability() {
    const bool busy=playing || (recorder && (recorder->isRecording() || recorder->isProcessing()));
    controls->setVisible(enabled->isChecked());
    controls->setEnabled(enabled->isChecked() && !busy);
    if(auto* actions=findChild<QWidget*>(QStringLiteral("voiceActionHost")))actions->setVisible(enabled->isChecked());
    dspControls->setVisible(engine->currentIndex()==0);
    modelControls->setVisible(engine->currentIndex()==1);
    privateControls->setVisible(mode->currentIndex()==1 && engine->currentIndex()==0);
    audition->setEnabled(enabled->isChecked() || busy);
    status->setVisible(enabled->isChecked() && !status->text().isEmpty());
    refreshModelState();
}
void VoiceChangerCard::apply() {
    const auto options=draft();
    if(options.enabled && options.useModel){
        const auto reason=ModelJob::validate(options);
        if(!reason.isEmpty()){status->setText(tr("请先下载模型"));status->setVisible(true);return;}
    }
    settings.setVoiceChangerOptions(options); settings.saveGlobal();
    status->setText(tr("已保存"));status->setToolTip(tr("下次开始录音时生效"));status->setVisible(true);
}
void VoiceChangerCard::refreshTheme() {
    if (const auto* c=style.controlThemeColors())
        enabled->setThemeColors(c->surface,c->text,c->accent);
    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor fill = Style::themedInputBackground(bg);
    const QColor border = Style::themedBorder(bg);
    const QColor accent = style.isTintedTheme() ? style.controlThemeColors()->accent
                                                 : style.getColor(Style::ColorPalette::Action);
    for (auto* slider : sliders) {
        auto* round = static_cast<RoundHandleSlider*>(slider);
        round->setRoundSliderScale(Style::uiScaleFactor());
        round->setRoundSliderColors(fill, accent, accent.lighter(108), accent.lighter(115),
                                    accent.darker(112), border);
    }
    const QColor text = Style::readableTextColor(accent, Qt::white);
    for (auto* preset : presets) {
        preset->setStyleSheet(QStringLiteral("QPushButton:checked { background: %1; color: %2; border: 2px solid %1; }")
                                  .arg(accent.name(), text.name()));
    }
    Style::scaleUiTree(this);
}
void VoiceChangerCard::preview() {
    if (playing || (recorder && recorder->isProcessing())) { cancelPreview(); return; }
    if (recorder && recorder->isRecording()) { finishPreview(); return; }
    auto* widget=Widget::getInstance();
    if ((!widget && !previewAudio) || (widget && (widget->isRecording() || widget->getVoiceRecorder().isProcessing()))) { status->setText(tr("请先结束聊天录音。")); return; }
    auto& audio=previewAudio ? *previewAudio : widget->getAudio();
    // 输出设备按需初始化；“尚未打开”并不等于设备不存在。
    sink=audio.makeSink();
    if (!sink || !static_cast<bool>(*sink)) {
        cancelPreview(); status->setText(tr("播放设备不可用，请检查音频设置。")); return;
    }
    status->setVisible(true);
    recorder=std::make_unique<VoiceRecorder>(); recorder->setVoiceOptions(draft());
    connect(recorder.get(),&VoiceRecorder::pcmReady,this,&VoiceChangerCard::playPreview);
    connect(recorder.get(),&VoiceRecorder::processingProgress,this,[this](const QString& stage){status->setText(stage);});
    connect(recorder.get(),&VoiceRecorder::failed,this,[this](const QString& reason){
        timer->stop(); sink.reset(); status->setText(reason.isEmpty()?tr("录音失败，请检查麦克风。"):reason);
        audition->setText(tr("试听效果")); updateAvailability();
    });
    if (!recorder->start(audio)) {
        cancelPreview(); status->setText(tr("麦克风不可用，请检查音频设置。")); return;
    }
    audition->setText(tr("停止录制")); status->setText(tr("正在录制（最多 6 秒）"));
    timer->start(6000); updateAvailability();
}
void VoiceChangerCard::finishPreview() {
    if (!recorder || !recorder->isRecording()) return;
    timer->stop();recorder->stop(false);
    if(recorder && recorder->isProcessing()){audition->setText(tr("取消转换"));updateAvailability();}
}
void VoiceChangerCard::playPreview() {
    if(!recorder)return;
    previewPcm=recorder->takePcm();const auto rate=recorder->sampleRate();
    recorder.release()->deleteLater();
    if (previewPcm.isEmpty() || !rate) { cancelPreview(); status->setText(tr("没有录到声音，请检查麦克风。")); return; }
    if (!sink || !static_cast<bool>(*sink)) { cancelPreview(); status->setText(tr("播放设备不可用。")); return; }
    std::vector<int16_t> aligned(previewPcm.size()/sizeof(int16_t));
    std::memcpy(aligned.data(),previewPcm.constData(),previewPcm.size());
    sink->playAudioBuffer(aligned.data(),static_cast<int>(aligned.size()),1,rate);
    playing=true; audition->setText(tr("停止试听")); status->setText(tr("正在试听"));
    timer->start(static_cast<int>(1000*aligned.size()/rate)+300); updateAvailability();
}
void VoiceChangerCard::cancelPreview() {
    if (timer) timer->stop();
    if (recorder) { recorder->cancel(); recorder.reset(); }
    sink.reset(); playing=false;
    previewPcm.fill(0); previewPcm.clear(); previewPcm.squeeze();
    if (audition) audition->setText(tr("试听效果"));
    updateAvailability();
}
void VoiceChangerCard::hideEvent(QHideEvent* event) { cancelPreview(); QGroupBox::hideEvent(event); }
void VoiceChangerCard::resizeEvent(QResizeEvent* event) {
    QGroupBox::resizeEvent(event);
    const int minimum=fontMetrics().horizontalAdvance(tr("机器人"))+40;
    const int columns=std::clamp((width()-32)/std::max(1,minimum),1,5);
    if (columns==presetColumns) return;
    presetColumns=columns;
    for (int i=0;i<5;++i) {
        presetsLayout->removeWidget(presets[i]); presetsLayout->setColumnStretch(i,0);
    }
    for (int i=0;i<5;++i) presetsLayout->addWidget(presets[i],i/columns,i%columns);
    for (int i=0;i<columns;++i) presetsLayout->setColumnStretch(i,1);
}

void VoiceChangerCard::selectPreset(Preset preset) {
    auto o=draft();
    if(preset!=Preset::Custom){
        const auto values=Options::forPreset(o.mode,preset);
        for(const auto& row:rows) o.*(row.member)=values.*(row.member);
    }
    o.preset=preset;load(o);
}
void VoiceChangerCard::refreshModelState() {
    if(!downloadModels)return;
    auto& assets=ModelAssets::instance();
    const auto state=assets.state();const auto ref=references->currentData().toString();
    const bool downloading=state==ModelAssets::State::Downloading;
    const bool checking=state==ModelAssets::State::Checking;
    const bool verifying=state==ModelAssets::State::Verifying;
    const bool exists=assets.ready(ref);
    const bool active=downloading || verifying || state==ModelAssets::State::Paused;
    modelState->setText(exists?tr("已就绪"):(assets.selectedVoice()!=ref || assets.message().isEmpty())?tr("未下载"):assets.message());
    const auto bytes=assets.requiredBytes(ref);
    modelState->setToolTip(bytes?tr("需下载 %1，包含推理组件；只下载所选声线。").arg(QLocale().formattedDataSize(bytes)):
        tr("模型独立保存，软件升级会保留。"));
    downloadModels->setVisible(!exists || active);
    downloadModels->setEnabled(!verifying);
    downloadModels->setText(downloading || checking?tr("暂停"):
        state==ModelAssets::State::Paused?tr("继续"):state==ModelAssets::State::Error?tr("重试"):
        bytes && bytes<1024*1024?tr("下载声线"):tr("下载模型"));
    references->setEnabled(!downloading && !checking && !verifying);
    downloadProgress->setVisible(active);
    downloadDetails->setVisible(downloading);
    if(verifying){downloadProgress->setRange(0,0);downloadProgress->setFormat(QString());}
}
