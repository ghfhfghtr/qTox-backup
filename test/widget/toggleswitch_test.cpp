/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/form/settings/toggleswitch.h"
#include "src/widget/style.h"

#include <QImage>
#include <QSignalSpy>
#include <QTest>
#include <utility>

namespace {
QColor trackPixel(ToggleSwitch& toggle)
{
    const auto image = toggle.grab().toImage();
    const qreal scale = Style::uiScaleFactor();
    const qreal x = toggle.width() - 34 * scale + (toggle.isChecked() ? 4 : 26) * scale;
    return image.pixelColor(qRound(x * image.devicePixelRatio()),
                            qRound(toggle.height() * image.devicePixelRatio() / 2));
}
}

class TestToggleSwitch : public QObject
{
    Q_OBJECT
private slots:
    void colorsAndState_data();
    void colorsAndState();
    void changingThemePreservesSignalsAndClick();
    void transparentParentKeepsOpaqueTracks();
    void scalingKeepsCapsuleGeometryAndClick();
    void explicitAccentSurvivesPalettePolish();
};

void TestToggleSwitch::explicitAccentSurvivesPalettePolish()
{
    Style style;
    style.setThemeColor(0, 0);
    ToggleSwitch toggle;
    const auto& colors = Style::defaultThemeColors();
    toggle.setThemeColors(colors.canvas, colors.text, colors.accent);
    toggle.setChecked(true);
    toggle.resize(toggle.sizeHint());
    toggle.setStyleSheet(QStringLiteral("QCheckBox { selection-background-color: #00aa46; }"));
    toggle.show();
    QTest::qWait(20);
    QCOMPARE(trackPixel(toggle).rgba(), colors.accent.rgba());
    toggle.setEnabled(false);
    QCOMPARE(trackPixel(toggle).rgba(), colors.accent.rgba());
}

void TestToggleSwitch::colorsAndState_data()
{
    QTest::addColumn<int>("themeIndex");
    QTest::addColumn<bool>("checked");
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<QColor>("background");
    QTest::addColumn<QColor>("accent");
    QTest::addColumn<QColor>("expected");
    const QColor light(244, 244, 244), gray(160, 160, 160), blue(32, 128, 224);
    QTest::newRow("默认开启") << 0 << true << true << light << gray << Style::defaultThemeColors().accent;
    QTest::newRow("默认关闭") << 0 << false << true << light << gray << QColor("#9CA3AF");
    const QColor profileCard(208, 208, 208);
    QTest::newRow("档案卡片关闭可见") << 0 << false << true << profileCard << gray << QColor("#9CA3AF");
    QTest::newRow("档案卡片开启清晰") << 0 << true << true << profileCard << gray << Style::defaultThemeColors().accent;
    QTest::newRow("禁用但已开启") << 0 << true << false << light << gray << Style::defaultThemeColors().accent;
    QTest::newRow("禁用且已关闭") << 0 << false << false << light << gray << QColor("#BBC0C8");
    QTest::newRow("透明父背景关闭仍是灰色") << 0 << false << true << QColor(Qt::transparent) << gray << QColor("#9CA3AF");
    QTest::newRow("透明父背景开启使用主题色") << 0 << true << true << QColor(Qt::transparent) << gray << Style::defaultThemeColors().accent;
    QTest::newRow("默认主题统一开启色") << 0 << true << true << light << blue << Style::defaultThemeColors().accent;
    QTest::newRow("其他主题使用自身强调色") << 2 << true << true << QColor(30, 30, 30) << blue << Style::lavenderThemeColors().accent;
    const auto& defaults = Style::defaultThemeColors();
    QTest::newRow("新版默认主题开启") << 0 << true << true << defaults.canvas << defaults.accent << defaults.accent;
    for (auto row : {std::make_pair(20, &Style::crystalGlassThemeColors()), std::make_pair(21, &Style::neonPrismThemeColors()), std::make_pair(5, &Style::mochaThemeColors()), std::make_pair(7, &Style::starNightThemeColors())}) {
        QTest::newRow(qPrintable(QString("theme-%1-on").arg(row.first))) << row.first << true << true << row.second->canvas << row.second->accent << row.second->accent;
        QTest::newRow(qPrintable(QString("theme-%1-off").arg(row.first))) << row.first << false << true << row.second->canvas << row.second->accent << row.second->border;
    }
    const auto& rose = Style::roseThemeColors();
    QTest::newRow("rose-on") << 3 << true << true << rose.canvas << rose.accent << rose.accent;
    QTest::newRow("rose-off") << 3 << false << true << rose.canvas << rose.accent << QColor("#C4ABB5");
    const auto& lavender = Style::lavenderThemeColors();
    QTest::newRow("lavender-on") << 2 << true << true << lavender.canvas << lavender.accent << lavender.accent;
    QTest::newRow("lavender-off") << 2 << false << true << lavender.canvas << lavender.accent << QColor("#B7ACBF");
    const auto& dark = Style::darkThemeColors();
    QTest::newRow("深色主题深蓝渐变开启") << 1 << true << true << dark.canvas << dark.accent << dark.accent;
    QTest::newRow("深色主题灰蓝关闭") << 1 << false << true << dark.canvas << dark.accent << QColor("#59636F");
    QTest::newRow("深色主题禁用开启") << 1 << true << false << dark.canvas << dark.accent << QColor("#394452");
}

void TestToggleSwitch::colorsAndState()
{
    QFETCH(int, themeIndex);
    Style theme;
    theme.setThemeColor(themeIndex, themeIndex);
    QFETCH(bool, checked);
    QFETCH(bool, enabled);
    QFETCH(QColor, background);
    QFETCH(QColor, accent);
    QFETCH(QColor, expected);
    ToggleSwitch toggle;
    toggle.resize(80, 28);
    toggle.setThemeColors(background, Qt::black, accent);
    QSignalSpy changed(&toggle, &QCheckBox::toggled);
    toggle.setChecked(checked);
    toggle.setEnabled(enabled);
    toggle.show();
    QTest::qWait(10);
    // 截图是八位像素，按实际显示色比较，避免颜色内部格式不同造成同色误报。
    if (themeIndex == 1 && accent == Style::darkThemeColors().accent && checked && enabled) {
        const auto pixel = trackPixel(toggle);
        QVERIFY(pixel.blue() > pixel.red());
        QVERIFY(pixel.lightness() < 120);
    } else if (themeIndex == 21 && checked && enabled) {
        const auto pixel = trackPixel(toggle);
        QVERIFY(pixel.green() > pixel.red());
        QVERIFY(pixel.blue() > pixel.red());
        QVERIFY(pixel.rgba() != expected.rgba()); // 青蓝渐变不能退回单一强调色。
    } else {
        QCOMPARE(trackPixel(toggle).rgba(), expected.rgba());
    }
    const auto image = toggle.grab().toImage();
    const qreal scale = Style::uiScaleFactor();
    const qreal knobCenter = toggle.width() - 34 * scale + (2 + (checked ? 12 : 0) + 7) * scale;
    QCOMPARE(image.pixelColor(qRound(knobCenter * image.devicePixelRatio()),
                              qRound(toggle.height() * image.devicePixelRatio() / 2)), QColor(Qt::white));
    QCOMPARE(toggle.isChecked(), checked);
    QCOMPARE(toggle.isEnabled(), enabled);
    QCOMPARE(changed.count(), checked ? 1 : 0);
}

void TestToggleSwitch::changingThemePreservesSignalsAndClick()
{
    Style theme;
    theme.setThemeColor(0, 0);
    ToggleSwitch toggle;
    toggle.resize(80, 28);
    toggle.setThemeColors(QColor(244, 244, 244), Qt::black, QColor(160, 160, 160));
    QSignalSpy changed(&toggle, &QCheckBox::toggled);
    toggle.setChecked(true);
    toggle.show();
    QCOMPARE(trackPixel(toggle), Style::defaultThemeColors().accent);
    theme.setThemeColor(2, 2);
    theme.applyTheme();
    QTRY_COMPARE(trackPixel(toggle), Style::lavenderThemeColors().accent);
    QCOMPARE(changed.count(), 1);
    QVERIFY(toggle.isChecked());
    QTest::mouseClick(&toggle, Qt::LeftButton, Qt::NoModifier, toggle.rect().center());
    QVERIFY(!toggle.isChecked());
    QCOMPARE(changed.count(), 2);
    theme.setThemeColor(1, 1);
    toggle.setThemeColors(Style::darkThemeColors().canvas, Qt::white, Style::darkThemeColors().accent);
    QTRY_COMPARE(trackPixel(toggle), QColor("#59636F"));
    QCOMPARE(changed.count(), 2);
    QTest::mouseClick(&toggle, Qt::LeftButton, Qt::NoModifier, toggle.rect().center());
    QTRY_VERIFY(trackPixel(toggle).blue() > trackPixel(toggle).red() && trackPixel(toggle).lightness() < 120);
    QCOMPARE(changed.count(), 3);
}

void TestToggleSwitch::transparentParentKeepsOpaqueTracks()
{
    Style theme;
    theme.setThemeColor(0, 0);
    QWidget card;
    card.setStyleSheet(QStringLiteral("QWidget { background: transparent; }"));
    card.resize(180, 76);
    ToggleSwitch off(QStringLiteral("关闭"), &card);
    ToggleSwitch on(QStringLiteral("开启"), &card);
    off.setGeometry(8, 6, 160, 28);
    on.setGeometry(8, 40, 160, 28);
    on.setChecked(true);
    for (auto* toggle : {&off, &on}) {
        toggle->setThemeColors(Qt::transparent, Qt::black, QColor(160, 160, 160));
    }
    card.show();
    QTest::qWait(10);
    QCOMPARE(trackPixel(off).rgba(), QColor("#9CA3AF").rgba());
    QCOMPARE(trackPixel(on).rgba(), Style::defaultThemeColors().accent.rgba());
    const QImage preview = card.grab().toImage();
    QVERIFY(preview.save(QStringLiteral("toggle-default-final-preview.png")));
}

void TestToggleSwitch::scalingKeepsCapsuleGeometryAndClick()
{
    Style style;
    const int previous = Style::getUiScale();
    ToggleSwitch toggle;
    toggle.setThemeColors(QColor(244, 244, 244), Qt::black, Style::defaultThemeColors().accent);
    toggle.setChecked(true);
    for (const int level : {1, Style::MaximumUiScale, 1}) {
        style.setUiScale(level);
        const qreal scale = Style::uiScaleFactor();
        toggle.resize(toggle.sizeHint());
        toggle.show();
        const QImage image = toggle.grab().toImage();
        const qreal dpr = image.devicePixelRatio();
        const qreal x = toggle.width() - 34 * scale;
        const qreal y = (toggle.height() - 18 * scale) / 2;
        // 圆角外透明，中线轨道可见，滑块保持白色圆形。
        const QColor corner = image.pixelColor(qRound(x * dpr), qRound(y * dpr));
        const QColor track = image.pixelColor(qRound((x + 4 * scale) * dpr),
                                              qRound(toggle.height() * dpr / 2));
        QVERIFY(corner != track);
        QCOMPARE(track, Style::toggleColors(toggle.palette().color(QPalette::Window),
                    toggle.palette().color(QPalette::Highlight), true, true).track);
        const QColor knob = image.pixelColor(qRound((x + 21 * scale) * dpr),
                                             qRound(toggle.height() * dpr / 2));
        QCOMPARE(knob, QColor(Qt::white));
        QTest::mouseClick(&toggle, Qt::LeftButton, Qt::NoModifier, toggle.rect().center());
        QVERIFY(!toggle.isChecked());
        toggle.setChecked(true);
        toggle.hide();
    }
    style.setUiScale(previous);
}

QTEST_MAIN(TestToggleSwitch)
#include "toggleswitch_test.moc"
