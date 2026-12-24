/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/form/settings/voicechangercard.h"
#include "src/widget/form/settings/toggleswitch.h"
#include "src/persistence/settings.h"
#include "src/widget/style.h"
#include "src/widget/tool/messageboxmanager.h"
#include <QTest>
#include <QSettings>
#include "test/audio/voicecapturefixture.h"
#include <cmath>
#include <cstring>
#include <QTemporaryDir>
#include <QPushButton>
#include <QSlider>
#include <QProcess>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QProcessEnvironment>
class TestVoiceChangerCard:public QObject {
    Q_OBJECT
private slots:
    void settingsSurviveFreshProcess() {
        QTemporaryDir dir;
        const auto exe=dir.filePath(QFileInfo(QCoreApplication::applicationFilePath()).fileName());
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(),exe));
        MessageBoxManager messages(nullptr);Settings settings(messages,Paths::Portable::Portable);
        settings.getPaths().setPortablePath(dir.path());
        VoiceChange::Options o;o.enabled=true;o.mode=VoiceChange::Mode::Privacy;o.preset=VoiceChange::Preset::Custom;
        o.useModel=true;o.quantized=false;o.managedModel=true;o.referenceId="female-2";o.modelDirectory="local-models";o.referenceAudio="local-reference.wav";o.pythonExecutable="local-python";
        o.pitch=-7;o.intensity=81;o.formant=64;o.jitter=23;o.speed=19;o.noise=17;
        settings.setVoiceChangerOptions(o);
        QMetaObject::invokeMethod(&settings,"saveGlobal",Qt::BlockingQueuedConnection);settings.sync();
        auto env=QProcessEnvironment::systemEnvironment();
        env.insert("PATH",QCoreApplication::applicationDirPath()+QDir::listSeparator()+env.value("PATH"));
        env.insert("QTOX_VOICE_VERIFY","1");
        QProcess child;child.setProcessEnvironment(env);child.setWorkingDirectory(dir.path());
        child.start(exe,{"verifySettings"});QVERIFY(child.waitForFinished(20000));QCOMPARE(child.exitCode(),0);
    }
    void verifySettings() {
        if(!qEnvironmentVariableIsSet("QTOX_VOICE_VERIFY"))QSKIP("仅供隔离子进程验证");
        MessageBoxManager messages(nullptr);Settings settings(messages,Paths::Portable::Portable);
        const auto o=settings.getVoiceChangerOptions();QVERIFY(o.enabled);
        QCOMPARE(o.mode,VoiceChange::Mode::Privacy);QCOMPARE(o.preset,VoiceChange::Preset::Custom);
        QVERIFY(o.useModel);QVERIFY(!o.quantized);QVERIFY(o.managedModel);QCOMPARE(o.referenceId,std::string("female-2"));QCOMPARE(o.modelDirectory,std::string("local-models"));
        QCOMPARE(o.referenceAudio,std::string("local-reference.wav"));QCOMPARE(o.pythonExecutable,std::string("local-python"));
        QCOMPARE(o.pitch,-7);QCOMPARE(o.intensity,81);QCOMPARE(o.formant,64);
        QCOMPARE(o.jitter,23);QCOMPARE(o.speed,19);QCOMPARE(o.noise,17);
    }
    void legacyPresetMigrationInFreshProcess() {
        QTemporaryDir dir;
        const auto exe=dir.filePath(QFileInfo(QCoreApplication::applicationFilePath()).fileName());
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(),exe));
        QSettings old(dir.filePath("qtox.ini"),QSettings::IniFormat);
        old.setValue("VoiceChanger/enabled",true);old.setValue("VoiceChanger/preset",1);
        old.setValue("VoiceChanger/pitchShift",-4);old.setValue("VoiceChanger/intensity",70);
        old.setValue("VoiceChanger/referenceId","female-2");old.sync();
        auto env=QProcessEnvironment::systemEnvironment();
        env.insert("PATH",QCoreApplication::applicationDirPath()+QDir::listSeparator()+env.value("PATH"));
        env.insert("QTOX_VOICE_MIGRATION","1");
        QProcess child;child.setProcessEnvironment(env);child.setWorkingDirectory(dir.path());
        child.start(exe,{"verifyPresetMigration"});
        QVERIFY(child.waitForFinished(20000));QCOMPARE(child.exitCode(),0);
    }
    void verifyPresetMigration() {
        if(!qEnvironmentVariableIsSet("QTOX_VOICE_MIGRATION"))QSKIP("Isolated child only");
        MessageBoxManager messages(nullptr);Settings settings(messages,Paths::Portable::Portable);
        const auto o=settings.getVoiceChangerOptions();
        QVERIFY(o.enabled);QCOMPARE(o.preset,VoiceChange::Preset::Deep);
        QCOMPARE(o.pitch,-7);QCOMPARE(o.intensity,90);QCOMPARE(o.referenceId,std::string("female-2"));
    }
    void applyAndPresets() {
        QTemporaryDir dir;MessageBoxManager messages(nullptr);Settings settings(messages,Paths::Portable::Portable);
        settings.getPaths().setPortablePath(dir.path());settings.setVoiceChangerOptions({});
        Style style;VoiceChangerCard card(settings,style);card.show();
        auto* toggle=card.findChild<ToggleSwitch*>("voiceChangerEnabled");QVERIFY(toggle);QVERIFY(!toggle->isChecked());
        toggle->setChecked(true);card.findChild<QPushButton*>("voicePreset2")->click();
        QCOMPARE(card.findChild<QSlider*>("voiceParameter1")->value(),6);
        QVERIFY(!settings.getVoiceChangerOptions().enabled);
        for(auto* b:card.findChildren<QPushButton*>())if(b->text()==QStringLiteral("应用设置"))b->click();
        QVERIFY(settings.getVoiceChangerOptions().enabled);QCOMPARE(settings.getVoiceChangerOptions().pitch,6);
        card.findChild<QSlider*>("voiceParameter1")->setValue(3);
        QVERIFY(card.findChild<QPushButton*>("voicePreset4")->isChecked());
        if (qEnvironmentVariableIsSet("QTOX_VOICE_CARD_CAPTURE")) {
            style.setThemeColor(20,20);style.applyTheme();card.refreshTheme();
            card.setStyleSheet(style.getStylesheet("window/general.qss",20)+style.themeControlStyleSheet("settings")+Style::groupBoxGeometryStyleSheet());
            card.resize(700,1000);QCoreApplication::processEvents();
            QVERIFY(card.grab().save(qEnvironmentVariable("QTOX_VOICE_CARD_CAPTURE")));
        }

    }
    void intensityKeepsSelectedPreset() {
        QTemporaryDir dir; MessageBoxManager messages(nullptr); Settings settings(messages,Paths::Portable::Portable);
        settings.getPaths().setPortablePath(dir.path()); settings.setVoiceChangerOptions({});
        Style style; VoiceChangerCard card(settings,style); card.show();
        card.findChild<ToggleSwitch*>("voiceChangerEnabled")->setChecked(true);
        auto* intensity=card.findChild<QSlider*>("voiceParameter0"); QVERIFY(intensity);
        for(int i=0;i<4;++i) {
            auto* selected=card.findChild<QPushButton*>(QStringLiteral("voicePreset%1").arg(i)); QVERIFY(selected);
            selected->click(); intensity->setValue(51+i);
            for(int j=0;j<5;++j)
                QCOMPARE(card.findChild<QPushButton*>(QStringLiteral("voicePreset%1").arg(j))->isChecked(),j==i);
        }
        card.findChild<QPushButton*>("voicePreset0")->click(); intensity->setValue(57);
        for(auto* b:card.findChildren<QPushButton*>()) if(b->text()==QStringLiteral("应用设置")) b->click();
        QCOMPARE(settings.getVoiceChangerOptions().preset,VoiceChange::Preset::Robot);
        QCOMPARE(settings.getVoiceChangerOptions().intensity,57);
        VoiceChangerCard reopened(settings,style);
        QVERIFY(reopened.findChild<QPushButton*>("voicePreset0")->isChecked());
        QCOMPARE(reopened.findChild<QSlider*>("voiceParameter0")->value(),57);
    }
    void auditionInitializesLazyOutputAndNeverWritesFiles() {
        QTemporaryDir dir;MessageBoxManager messages(nullptr);Settings settings(messages,Paths::Portable::Portable);
        settings.getPaths().setPortablePath(dir.path());settings.setVoiceChangerOptions({});
        Style style;VoiceTestAudio audio;VoiceChangerCard card(settings,style,nullptr,&audio);card.show();
        card.findChild<ToggleSwitch*>("voiceChangerEnabled")->setChecked(true);
        QPushButton* audition=nullptr;
        for(auto* b:card.findChildren<QPushButton*>())if(b->text()==QStringLiteral("试听效果"))audition=b;
        QVERIFY(audition);QVERIFY(!audio.isOutputReady());audition->click();
        QVERIFY(audio.isOutputReady());QVERIFY(audio.source);
        for(int block=0;block<5;++block) {
            std::vector<int16_t> pcm(960);
            for(int j=0;j<960;++j)pcm[j]=int16_t(7000*std::sin(2*3.141592653589793*200*(block*960+j)/48000));
            audio.frame(QByteArray(reinterpret_cast<const char*>(pcm.data()),1920),960);QCoreApplication::processEvents();
        }
        audition->click();QVERIFY(!audio.lastPlayed.isEmpty());
        QVERIFY(QDir(dir.path()).entryList({"*.opus"},QDir::Files).isEmpty());
        audition->click();QVERIFY(!audio.isOutputReady());
    }
    void themeAndScale() {
        QTemporaryDir dir;MessageBoxManager messages(nullptr);Settings settings(messages,Paths::Portable::Portable);
        settings.getPaths().setPortablePath(dir.path());Style style;
        const auto previous=Style::getUiScale();
        VoiceChangerCard card(settings,style);card.resize(700,1400);card.show();
        for(int theme=0;theme<Style::getThemeColorNames().size();++theme) {
            if(!Style::isThemeColorAvailable(theme))continue;
            style.setThemeColor(theme,theme);
            for(int scale:{1,6,9}) {
                style.setUiScale(scale);card.refreshTheme();
                card.setStyleSheet(style.getStylesheet("window/general.qss",theme)+style.themeControlStyleSheet("settings")+Style::groupBoxGeometryStyleSheet());
                card.resize(700,1600);QCoreApplication::processEvents();
                card.findChild<ToggleSwitch*>("voiceChangerEnabled")->setChecked(true);
                for(auto* b:card.findChildren<QPushButton*>())if(b->isVisible()) {
                    QRect bounds(b->mapTo(&card,QPoint()),b->size());
                    QVERIFY2(card.rect().contains(bounds),qPrintable(b->text()));
                }
            }
        }
        style.setUiScale(previous);
    }
};
QTEST_MAIN(TestVoiceChangerCard)
#include "voicechangercard_test.moc"
