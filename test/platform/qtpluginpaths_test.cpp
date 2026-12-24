/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/platform/qtpluginpaths.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

class TestQtPluginPaths : public QObject
{
    Q_OBJECT
private slots:
    void bundledLayout();
    void missingPlatformDoesNotUseSystemFallback();
    void systemLayoutDoesNotUseUnrelatedBundle();
    void inputMethodFallbackIsScoped();
};

namespace {
void fileAt(const QString& path)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("fixture");
}
}

void TestQtPluginPaths::bundledLayout()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    for (const auto& layout : {QStringLiteral("usr"), QStringLiteral("usr/lib/qtox")}) {
        const QString root = temp.path() + '/' + layout;
        fileAt(root + "/lib/libQt6Core.so.6");
        fileAt(root + "/plugins/platforms/libqxcb.so");
        QCOMPARE(QtPluginPaths::bundledRootForLibrary(root + "/lib/libQt6Core.so.6"),
                 QFileInfo(root + "/plugins").canonicalFilePath());
    }
}

void TestQtPluginPaths::missingPlatformDoesNotUseSystemFallback()
{
    QTemporaryDir temp;
    fileAt(temp.path() + "/usr/lib/libQt6Core.so.6");
    QVERIFY(QtPluginPaths::bundledRootForLibrary(temp.path() + "/usr/lib/libQt6Core.so.6").isEmpty());
}

void TestQtPluginPaths::systemLayoutDoesNotUseUnrelatedBundle()
{
    QTemporaryDir temp;
    fileAt(temp.path() + "/usr/lib/x86_64-linux-gnu/libQt6Core.so.6");
    fileAt(temp.path() + "/usr/lib/qtox/plugins/platforms/libqxcb.so");
    QVERIFY(QtPluginPaths::bundledRootForLibrary(temp.path() + "/usr/lib/x86_64-linux-gnu/libQt6Core.so.6").isEmpty());
}

void TestQtPluginPaths::inputMethodFallbackIsScoped()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString bundled = temp.path() + "/bundle/plugins";
    const QString fcitx = temp.path() + "/system-fcitx/plugins";
    const QString ibus = temp.path() + "/system-ibus/plugins";
    fileAt(bundled + "/platforminputcontexts/libibusplatforminputcontextplugin.so");
    fileAt(fcitx + "/platforminputcontexts/libfcitx5platforminputcontextplugin.so");
    fileAt(ibus + "/platforminputcontexts/libibusplatforminputcontextplugin.so");

    QCOMPARE(QtPluginPaths::inputMethodFallbackRoots(bundled, {fcitx, ibus}, QStringLiteral("fcitx")),
             QStringList{QFileInfo(fcitx).canonicalFilePath()});
    QVERIFY(QtPluginPaths::inputMethodFallbackRoots(bundled, {fcitx, ibus}, QStringLiteral("ibus")).isEmpty());
    QVERIFY(QtPluginPaths::inputMethodFallbackRoots(bundled, {fcitx, ibus}, {}).isEmpty());
}

QTEST_GUILESS_MAIN(TestQtPluginPaths)
#include "qtpluginpaths_test.moc"
