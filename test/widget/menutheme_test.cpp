/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 *
 * 右键菜单跟随主题的回归测试（离屏渲染，不需要显示器）。
 *
 * 复现的两条真实故障链：
 *   1. 聊天区设置了背景图后，GenericChatForm 会给容器链挂上
 *      "QWidget { background: transparent; }"；QMenu 是 QWidget 子类，
 *      又作为这些容器的子控件创建，于是背景被刷成透明 —— 透出深色聊天区
 *      就成了「黑菜单」，而默认主题文字本来就是近黑色，结果什么也看不见。
 *   2. ContextMenu::build() 先套主题配色，随后 MenuMetrics::apply() 用
 *      setStyleSheet() 整段覆盖，把配色的 ID 选择器规则连同不透明底色一起抹掉。
 *
 * 所以这里不比对样式表字符串，而是真的把菜单渲染出来，检查：
 *   背景不透明、颜色等于主题底色、文字与背景有明显对比度。
 */

#include "src/widget/menu/contextmenu.h"
#include "src/widget/menu/menumetrics.h"
#include "src/widget/style.h"
#include "src/widget/tool/popupwindowshape.h"

#include <QApplication>
#include <QHash>
#include <QImage>
#include <QMenu>
#include <QPainter>
#include <QTest>
#include <QWidget>

#include <memory>

namespace {

int luminance(QRgb px)
{
    // 与 Style::isLightColor 同一套感知亮度公式
    return qRound(0.299 * qRed(px) + 0.587 * qGreen(px) + 0.114 * qBlue(px));
}

// 渲染结果的关键指标
struct MenuLook
{
    bool opaque = false;      // 是否整片不透明
    QColor background;        // 出现次数最多的颜色（即底色）
    int contrast = 0;         // 区域内最亮与最暗的亮度差（文字是否可辨）
};

MenuLook inspect(QMenu& menu)
{
    MenuLook look;
    menu.adjustSize();
    if (menu.width() < 16 || menu.height() < 16) {
        return look;
    }

    const QImage image = menu.grab().toImage().convertToFormat(QImage::Format_ARGB32);
    // 真实圆角允许外侧透明；只对轮廓内部要求不透明，兼顾缩放及高分屏。
    const int inset = qMax(4, qRound(PopupWindowShape::radius() * image.devicePixelRatio()));
    const QRect area = image.rect().adjusted(inset, inset, -inset, -inset);

    QHash<QRgb, int> histogram;
    int minLum = 255;
    int maxLum = 0;
    bool opaque = true;

    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            const QRgb px = image.pixel(x, y);
            if (qAlpha(px) != 255) {
                opaque = false;
            }
            // 只统计完全不透明的像素，避免半透明边缘干扰底色判断
            if (qAlpha(px) == 255) {
                ++histogram[px];
                minLum = qMin(minLum, luminance(px));
                maxLum = qMax(maxLum, luminance(px));
            }
        }
    }

    look.opaque = opaque;
    int best = -1;
    for (auto it = histogram.constBegin(); it != histogram.constEnd(); ++it) {
        if (it.value() > best) {
            best = it.value();
            look.background = QColor(it.key());
        }
    }
    if (best > 0) {
        look.contrast = maxLum - minLum;
    }
    return look;
}

// 聊天区容器：设过聊天背景图之后就是这副样子
class TransparentChatHost : public QWidget
{
public:
    TransparentChatHost()
    {
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAutoFillBackground(false);
        setStyleSheet(QStringLiteral("QWidget { background: transparent; }"));
    }
};

} // namespace

class TestMenuTheme : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    void metricsKeepsThemeColors();
    void menuOpaqueUnderTransparentParent();
    void subMenuAlsoOpaque();
    void contextMenuBuildThemesMenu();
    void unmanagedMenuThemedOnShow();
    void menuReadableInDarkTheme();
    void checkedItemsStayVisibleInLightAndDarkThemes();
    void itemRepaintLeavesNoGhost();
    void subMenuItemReservesArrowSpace();
    void plainMenuStaysCompact();
    void iconsKeepShapeAndInternalColors_data();
    void iconsKeepShapeAndInternalColors();

private:
    std::unique_ptr<Style> style;
    QColor ground;
    QColor text;
};

void TestMenuTheme::initTestCase()
{
    // 固定用 Fusion，避免不同平台风格影响渲染结果
    QApplication::setStyle(QStringLiteral("Fusion"));
}

void TestMenuTheme::init()
{
    style = std::make_unique<Style>();
    const int lightTheme = Style::defaultThemeColor(Style::MainTheme::Light);
    style->setThemeColor(lightTheme, lightTheme);

    ground = style->getColor(Style::ColorPalette::GroundBase);
    text = style->getColor(Style::ColorPalette::MainText);
    QVERIFY2(ground.isValid(), "默认主题底色必须是有效颜色");
    QVERIFY2(text.isValid(), "默认主题文字色必须是有效颜色");
}

// 尺寸规则不得把主题配色整段覆盖掉
void TestMenuTheme::metricsKeepsThemeColors()
{
    QMenu menu;
    menu.addAction(QStringLiteral("复制"));

    style->applyThemeToMenu(&menu);
    const QString afterTheme = menu.styleSheet();
    QVERIFY2(afterTheme.contains(ground.name(), Qt::CaseInsensitive),
             qPrintable(QStringLiteral("主题底色未写入样式表：%1").arg(afterTheme)));

    MenuMetrics::apply(&menu);
    QVERIFY2(menu.styleSheet().contains(ground.name(), Qt::CaseInsensitive),
             qPrintable(QStringLiteral("套用尺寸规则后主题配色丢失：%1").arg(menu.styleSheet())));
    QVERIFY2(menu.styleSheet().contains(text.name(), Qt::CaseInsensitive),
             "套用尺寸规则后文字色丢失");
}

// 父控件整片透明时，菜单仍必须是不透明的主题底色
void TestMenuTheme::menuOpaqueUnderTransparentParent()
{
    TransparentChatHost host;
    host.resize(320, 240);
    host.show();

    QMenu menu(&host);
    menu.addAction(QStringLiteral("撤销"));
    menu.addAction(QStringLiteral("复制"));
    menu.addAction(QStringLiteral("粘贴"));

    style->applyThemeToMenu(&menu);
    MenuMetrics::apply(&menu);

    const MenuLook look = inspect(menu);
    QVERIFY2(look.opaque, "菜单背景是透明的，会透出深色聊天区（表现为黑菜单）");
    QVERIFY2(look.background.isValid(), "菜单没有画出底色");
    QVERIFY2(look.background.lightness() == ground.lightness(),
             qPrintable(QStringLiteral("菜单底色 %1 与主题底色 %2 不一致")
                            .arg(look.background.name(), ground.name())));
    QVERIFY2(look.contrast > 120,
             qPrintable(QStringLiteral("文字与背景对比度不足：%1").arg(look.contrast)));
}

// 子菜单同样不能是黑底
void TestMenuTheme::subMenuAlsoOpaque()
{
    TransparentChatHost host;
    host.show();

    QMenu menu(&host);
    QMenu* sub = menu.addMenu(QStringLiteral("加入分组"));
    sub->addAction(QStringLiteral("同事"));
    sub->addAction(QStringLiteral("家人"));

    style->applyThemeToMenu(&menu);
    MenuMetrics::apply(&menu);

    const MenuLook look = inspect(*sub);
    QVERIFY2(look.opaque, "子菜单背景是透明的（黑菜单）");
    QVERIFY2(look.background.lightness() == ground.lightness(), "子菜单底色未跟随主题");
}

// 组件统一出口构建出来的菜单必须已经是主题外观
void TestMenuTheme::contextMenuBuildThemesMenu()
{
    TransparentChatHost host;
    host.show();

    ContextMenu::MenuDesc desc;
    desc.addItem(ContextMenu::Action::Copy, QStringLiteral("复制"));
    desc.addItem(ContextMenu::Action::Delete, QStringLiteral("删除"));

    const std::unique_ptr<QMenu> menu = ContextMenu::build(desc, style.get(), &host);
    QVERIFY(menu != nullptr);

    const MenuLook look = inspect(*menu);
    QVERIFY2(look.opaque, "ContextMenu::build 出来的菜单背景透明（黑菜单）");
    QVERIFY2(look.background.lightness() == ground.lightness(), "ContextMenu::build 出来的菜单未跟随主题");
    QVERIFY2(look.contrast > 120, "ContextMenu::build 出来的菜单文字看不清");
}

// 完全没有调用主题上色的菜单（各处手拼的、栈上的），显示时也必须被兜底上色
void TestMenuTheme::unmanagedMenuThemedOnShow()
{
    TransparentChatHost host;
    host.show();

    QMenu menu(&host);
    menu.addAction(QStringLiteral("复制"));
    QMenu* sub = menu.addMenu(QStringLiteral("加入分组"));
    sub->addAction(QStringLiteral("同事"));

    // 故意不做任何主题处理，直接显示
    menu.ensurePolished();
    QShowEvent showEvent;
    QCoreApplication::sendEvent(&menu, &showEvent);
    QCoreApplication::sendEvent(sub, &showEvent);

    QVERIFY2(menu.styleSheet().contains(ground.name(), Qt::CaseInsensitive),
             qPrintable(QStringLiteral("显示时没有补上主题配色：%1").arg(menu.styleSheet())));

    const MenuLook look = inspect(menu);
    QVERIFY2(look.opaque, "未被主动上色的菜单显示后仍然透明（黑菜单）");
    QVERIFY2(look.background.lightness() == ground.lightness(), "未被主动上色的菜单显示后没有跟随主题");
}

// 深色主题下同样必须清晰：深底浅字，不能反过来变成白底白字或黑底黑字
void TestMenuTheme::menuReadableInDarkTheme()
{
    Style darkStyle;
    const int darkTheme = Style::defaultThemeColor(Style::MainTheme::Dark);
    darkStyle.setThemeColor(darkTheme, darkTheme);
    const QColor darkGround = darkStyle.getColor(Style::ColorPalette::GroundBase);
    QVERIFY(darkGround.isValid());

    TransparentChatHost host;
    host.show();

    QMenu menu(&host);
    menu.addAction(QStringLiteral("复制"));
    menu.addAction(QStringLiteral("粘贴"));
    darkStyle.applyThemeToMenu(&menu);

    const MenuLook look = inspect(menu);
    QVERIFY2(look.opaque, "深色主题下菜单背景透明（黑菜单）");
    QVERIFY2(look.background.lightness() == darkGround.lightness(), "深色主题下菜单底色不对");
    QVERIFY2(look.contrast > 120,
             qPrintable(QStringLiteral("深色主题下文字对比度不足：%1").arg(look.contrast)));
}

void TestMenuTheme::checkedItemsStayVisibleInLightAndDarkThemes()
{
    const int lightTheme = Style::defaultThemeColor(Style::MainTheme::Light);
    const int darkTheme = Style::defaultThemeColor(Style::MainTheme::Dark);
    for (const int theme : {lightTheme, darkTheme}) {
        style->setThemeColor(theme, theme);
        const QColor background = style->getColor(Style::ColorPalette::GroundBase);
        QMenu menu;
        auto* checked = menu.addAction(QStringLiteral("筛选已选项"));
        checked->setCheckable(true);
        checked->setChecked(true);
        menu.addAction(QStringLiteral("其他选项"));
        style->applyThemeToMenu(&menu);
        menu.show();
        QCoreApplication::processEvents();

        const QImage image = menu.grab().toImage();
        const qreal dpr = image.devicePixelRatio();
        const QRect row = menu.actionGeometry(checked);
        const QRect area(qRound(8 * dpr), qRound(row.top() * dpr),
                         qRound(20 * dpr), qRound(row.height() * dpr));
        int visibleMarkPixels = 0;
        for (int y = area.top(); y <= area.bottom(); ++y) {
            for (int x = area.left(); x <= area.right(); ++x) {
                const QColor pixel = image.pixelColor(x, y);
                visibleMarkPixels += pixel.alpha() == 255
                    && qAbs(luminance(pixel.rgba()) - luminance(background.rgba())) > 100;
            }
        }
        QVERIFY2(visibleMarkPixels >= 8,
                 qPrintable(QStringLiteral("Checked menu item mark is not visible in theme %1").arg(theme)));
        menu.hide();
    }
}

// 悬停高亮移开后必须完全恢复原样：菜单项背景写成 transparent 时，
// Qt 重绘不一定清底，旧的高亮/文字会留在原处，看起来就是字上叠了一层"重影"。
void TestMenuTheme::itemRepaintLeavesNoGhost()
{
    TransparentChatHost host;
    host.show();

    QMenu menu(&host);
    menu.addAction(QStringLiteral("截图"));
    QMenu* attach = menu.addMenu(QStringLiteral("附件"));
    attach->addAction(QStringLiteral("发送文件"));
    attach->addAction(QStringLiteral("发送文件夹"));
    style->applyThemeToMenu(&menu);

    menu.adjustSize();
    menu.show();
    QTest::qWait(50);

    const QImage before = menu.grab().toImage().convertToFormat(QImage::Format_ARGB32);

    // 模拟鼠标划过「附件」这一项，再移开
    menu.setActiveAction(attach->menuAction());
    QTest::qWait(30);
    menu.grab();
    menu.setActiveAction(nullptr);
    QTest::qWait(50);

    const QImage after = menu.grab().toImage().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(after.size(), before.size());

    int diff = 0;
    int maxDiff = 0;
    for (int y = 0; y < before.height(); ++y) {
        for (int x = 0; x < before.width(); ++x) {
            const QRgb a = before.pixel(x, y);
            const QRgb b = after.pixel(x, y);
            const int d = qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))),
                               qAbs(qBlue(a) - qBlue(b)));
            if (d > 8) {
                ++diff;
                maxDiff = qMax(maxDiff, d);
            }
        }
    }

    QVERIFY2(diff < 20,
             qPrintable(QStringLiteral("悬停移开后残留了 %1 个像素（最大色差 %2），菜单项文字会显得有重影")
                            .arg(diff)
                            .arg(maxDiff)));
}

// 带子菜单的项必须给箭头留出空间：箭头不能压在文字上（压上去就像字上有"重影"）。
// 这里直接量渲染结果：同一行里「文字最右像素」与「箭头最左像素」之间必须有明显空隙。
void TestMenuTheme::subMenuItemReservesArrowSpace()
{
    TransparentChatHost host;
    host.show();

    QMenu menu(&host);
    QMenu* sub = menu.addMenu(QStringLiteral("附件"));
    sub->addAction(QStringLiteral("发送文件"));
    style->applyThemeToMenu(&menu);

    menu.adjustSize();
    menu.show();
    QTest::qWait(50);

    QAction* item = sub->menuAction();
    const QRect row = menu.actionGeometry(item);
    QVERIFY(row.isValid());

    const QImage withArrow = menu.grab().toImage().convertToFormat(QImage::Format_ARGB32);

    // 直接识别真实渲染中的最右侧箭头笔画，不用已不参与自绘的 QSS 子控件。
    const QRect plainRow = row;
    const int bgLum = luminance(withArrow.pixel(2, plainRow.center().y()));
    QVector<bool> columns(plainRow.width(),false);
    for(int x=0;x<plainRow.width();++x)for(int y=plainRow.top();y<=plainRow.bottom();++y){
        const QRgb pixel=withArrow.pixel(plainRow.left()+x,y);
        if(qAlpha(pixel)>128 && qAbs(luminance(pixel)-bgLum)>60)columns[x]=true;
    }
    int arrowEnd=columns.size()-1;
    while(arrowEnd>=0 && !columns[arrowEnd])--arrowEnd;
    int arrowStart=arrowEnd;
    while(arrowStart>0 && columns[arrowStart-1])--arrowStart;
    int textEnd=arrowStart-1;
    while(textEnd>=0 && !columns[textEnd])--textEnd;
    QVERIFY(arrowEnd-arrowStart < qRound(12*Style::uiScaleFactor()));
    QVERIFY(plainRow.width()-1-arrowEnd <= qRound(16*Style::uiScaleFactor()));
    const int gap = arrowStart - textEnd - 1;
    qInfo() << "[ArrowSpace] row width =" << plainRow.width() << " textEnd =" << textEnd
            << " arrowStart =" << arrowStart << " arrowEnd =" << arrowEnd << " gap =" << gap;

    QVERIFY2(textEnd >= 0 && arrowStart >= 0, "没有识别到文字或子菜单箭头");
    QVERIFY2(gap >= 4,
             qPrintable(QStringLiteral("子菜单箭头压到文字上了（文字右缘 %1，箭头左缘 %2，间距 %3 像素）")
                            .arg(textEnd)
                            .arg(arrowStart)
                            .arg(gap)));
}

// 没有子菜单的普通菜单不应被无谓加宽（只有需要画箭头的菜单才留箭头空间）
void TestMenuTheme::plainMenuStaysCompact()
{
    TransparentChatHost host;
    host.show();

    QMenu plain(&host);
    plain.addAction(QStringLiteral("附件"));
    style->applyThemeToMenu(&plain);
    plain.adjustSize();

    QMenu withSub(&host);
    QMenu* sub = withSub.addMenu(QStringLiteral("附件"));
    sub->addAction(QStringLiteral("发送文件"));
    style->applyThemeToMenu(&withSub);
    withSub.adjustSize();

    qInfo() << "[ArrowSpace] plain width =" << plain.width()
            << " withSub width =" << withSub.width();

    QVERIFY2(withSub.width() > plain.width(),
             qPrintable(QStringLiteral("带子菜单的菜单没有为箭头留出宽度（普通 %1，带子菜单 %2）")
                            .arg(plain.width())
                            .arg(withSub.width())));
}

void TestMenuTheme::iconsKeepShapeAndInternalColors_data()
{
    QTest::addColumn<int>("theme");
    QTest::addColumn<int>("state");
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        for (int state = 0; state < 3; ++state)
            QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(theme).arg(state))) << theme << state;
    }
}

void TestMenuTheme::iconsKeepShapeAndInternalColors()
{
    QFETCH(int, theme);
    QFETCH(int, state);
    style->setThemeColor(theme, theme);
    QPixmap outline(16, 16);
    outline.fill(Qt::transparent);
    {
        QPainter painter(&outline);
        painter.setPen(QPen(Qt::green, 2));
        painter.drawRect(2, 2, 11, 11);
    }
    QPixmap multicolor(16, 16);
    multicolor.fill(QColor("#285ab4"));
    {
        QPainter painter(&multicolor);
        painter.fillRect(6, 2, 4, 12, Qt::white);
        painter.fillRect(2, 6, 12, 4, Qt::white);
    }
    const auto icon = [](const QPixmap& pixmap) {
        QIcon result;
        for (auto mode : {QIcon::Normal, QIcon::Selected, QIcon::Disabled}) result.addPixmap(pixmap, mode);
        return result;
    };
    QMenu root;
    QMenu* submenu = root.addMenu("More");
    for (auto* menu : {&root, submenu}) {
        auto* line = menu->addAction(icon(outline), "Outline");
        auto* color = menu->addAction(icon(multicolor), "Multicolor");
        line->setEnabled(state != 2);
        color->setEnabled(state != 2);
    }
    style->applyThemeToMenu(&root);
    for (auto* menu : {&root, submenu}) {
        menu->adjustSize();
        menu->show();
        QCoreApplication::processEvents();
        const auto actions = menu->actions();
        for (int index = actions.size() - 2; index < actions.size(); ++index) {
            auto* action = actions[index];
            menu->setActiveAction(state == 1 ? action : nullptr);
            const QImage image = menu->grab().toImage();
            const qreal dpr = image.devicePixelRatio();
            const QRect row = menu->actionGeometry(action);
            const QRect area(qRound(8 * dpr), qRound(row.top() * dpr),
                             qRound(30 * dpr), qRound(row.height() * dpr));
            const auto count = [&](const QColor& expected) {
                int pixels = 0;
                for (int y = area.top(); y <= area.bottom(); ++y)
                    for (int x = area.left(); x <= area.right(); ++x) {
                        const QColor actual = image.pixelColor(x, y);
                        pixels += qAbs(actual.red() - expected.red()) < 12
                            && qAbs(actual.green() - expected.green()) < 12
                            && qAbs(actual.blue() - expected.blue()) < 12;
                    }
                return pixels;
            };
            if (index == actions.size() - 1) {
                QVERIFY2(count(QColor("#285ab4")) > 20, "Icon background lost its original color");
                QVERIFY2(count(Qt::white) > 20, "Icon's internal cross was flattened into a solid block");
            } else {
                const auto group = state == 2 ? QPalette::Disabled : QPalette::Active;
                const QColor ink = menu->palette().color(group, state == 1 ? QPalette::HighlightedText : QPalette::WindowText);
                QVERIFY2(count(ink) > 16, "Monochrome icon is not visible against this theme");
            }
        }
        menu->hide();
    }
}

QTEST_MAIN(TestMenuTheme)
#include "menutheme_test.moc"
