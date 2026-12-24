/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/notificationsounds.h"
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <QtEndian>

class NotificationSoundsTest : public QObject {
    Q_OBJECT
private slots:
    void importAndPreserve();
    void importProvidedSamples();
};

void NotificationSoundsTest::importAndPreserve()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto event = NotificationSounds::ReceivedActive;
    QVERIFY(!NotificationSounds::enabled(dir.path()));
    NotificationSounds::setEnabled(dir.path(), true);
    QCOMPARE(NotificationSounds::mode(dir.path(), event), 1);
    QVERIFY(NotificationSounds::selectedPath(dir.path(), event).startsWith(":/audio/"));

    const QString wavPath = dir.filePath(QStringLiteral("音频.wav"));
    QFile wav(wavPath);
    QVERIFY(wav.open(QIODevice::WriteOnly));
    QDataStream stream(&wav);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.writeRawData("RIFF", 4); stream << quint32(36 + 4410 * 4);
    stream.writeRawData("WAVEfmt ", 8); stream << quint32(16) << quint16(1) << quint16(2)
        << quint32(44100) << quint32(44100 * 4) << quint16(4) << quint16(16);
    stream.writeRawData("data", 4); stream << quint32(4410 * 4);
    for (int i = 0; i < 4410; ++i) stream << qint16(10000) << qint16(10000);
    wav.close();
    QString error;
    QVERIFY2(NotificationSounds::importFile(dir.path(), event, wavPath, &error), qPrintable(error));
    QCOMPARE(NotificationSounds::mode(dir.path(), event), 2);
    QFile pcm(NotificationSounds::selectedPath(dir.path(), event));
    QVERIFY(pcm.open(QIODevice::ReadOnly));
    const QByteArray before = pcm.readAll();
    QVERIFY(before.size() > 9000 && before.size() <= 9600);
    pcm.close();
    QVERIFY(!NotificationSounds::importFile(dir.path(), event, dir.filePath("missing"), &error));
    QVERIFY(pcm.open(QIODevice::ReadOnly));
    QCOMPARE(pcm.readAll(), before);
    NotificationSounds::setEnabled(dir.path(), false);
    QVERIFY(NotificationSounds::selectedPath(dir.path(), event).isEmpty());
}

void NotificationSoundsTest::importProvidedSamples()
{
    const QString path = qEnvironmentVariable("QTOX_TEST_SOUND_DIR");
    if (path.isEmpty()) QSKIP("No external sound samples supplied");
    const QFileInfoList files = QDir(path).entryInfoList(QDir::Files);
    QCOMPARE(files.size(), int(NotificationSounds::Count));
    QTemporaryDir output;
    QVERIFY(output.isValid());
    for (int i = 0; i < files.size(); ++i) {
        QString error;
        QVERIFY2(NotificationSounds::importFile(output.path(), static_cast<NotificationSounds::Event>(i),
                                               files[i].absoluteFilePath(), &error), qPrintable(error));
    }
    const QString presetPath = qEnvironmentVariable("QTOX_TEST_PRESET_DIR");
    if (!presetPath.isEmpty()) {
        const QStringList names = {QStringLiteral("用户发送消息的声音.aiff"),
            QStringLiteral("用户激活软件窗口后来消息的声音.caf"),
            QStringLiteral("用户未激活软件时来消息的声音.m4r"),
            QStringLiteral("结束语音通话.aif"), QStringLiteral("语音呼叫.aif"),
            QStringLiteral("语音通话来电.m4r")};
        for (int i = 0; i < names.size(); ++i) {
            const auto event = static_cast<NotificationSounds::Event>(i);
            QString error;
            QVERIFY2(NotificationSounds::importFile(output.path(), event, QDir(path).filePath(names[i]), &error),
                     qPrintable(error));
            NotificationSounds::setEnabled(output.path(), true);
            QFile imported(NotificationSounds::selectedPath(output.path(), event));
            QFile preset(QDir(presetPath).filePath(QStringLiteral("custom-") +
                                                   NotificationSounds::eventKey(event) + QStringLiteral(".s16le.pcm")));
            QVERIFY(imported.open(QIODevice::ReadOnly));
            QVERIFY(preset.open(QIODevice::ReadOnly));
            const QByteArray actual = imported.readAll();
            const QByteArray expected = preset.readAll();
            QVERIFY(qAbs(actual.size() - expected.size()) < 1000);
            const int samples = qMin(actual.size(), expected.size()) / 2;
            qint64 difference = 0, amplitude = 0;
            for (int j = 0; j < samples; ++j) {
                const int a = qFromLittleEndian<qint16>(actual.constData() + j * 2);
                const int b = qFromLittleEndian<qint16>(expected.constData() + j * 2);
                difference += qAbs(a - b);
                amplitude += qAbs(b);
            }
            QVERIFY2(difference <= amplitude / 8 + qint64(samples) * 12,
                     qPrintable(names[i] + QStringLiteral(" does not match its preset")));
        }
    }
}
QTEST_GUILESS_MAIN(NotificationSoundsTest)
#include "notificationsounds_test.moc"
