/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/widget/style.h"
#include "src/chatlog/content/threedotsbutton.h"
#include <QGraphicsScene>
#include <QGraphicsProxyWidget>
#include <QGraphicsSceneHoverEvent>
#include "src/widget/tool/glassmaterial.h"
#include "src/video/videosurface.h"
#include "src/widget/avatareditor.h"
#include "src/widget/tool/themeshimmer.h"
#include <QVariantAnimation>
#include <QEnterEvent>
#include "src/widget/tool/chatcontrolappearance.h"
#include "src/widget/tool/attachmenubutton.h"
#include "src/widget/chatformheader.h"
#include "src/widget/disappearingmessagepanel.h"
#include "src/widget/disappearingmessagepopup.h"
#include "src/widget/tool/discreteslider.h"
#include "src/widget/updatedialog.h"
#include <QRadioButton>
#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/tool/edgealignedseparator.h"
#include "src/widget/tool/chatbackgroundselector.h"
#include "src/widget/tool/roundedinputsurface.h"
#include "src/widget/form/settings/verticalonlyscroller.h"
#include "src/widget/tool/themedcomboarrow.h"
#include "src/widget/tool/combopopuplayout.h"
#include "src/widget/tool/combopopupfilter.h"
#include "src/widget/tool/responsivepage.h"
#include "src/widget/tool/firstframereveal.h"
#include "src/platform/x11_display.h"
#include "src/widget/tool/svgiconbutton.h"
#include <QScrollArea>

#include <QtTest/QtTest>
#include "src/widget/form/settings/genericsettings.h"
#include <cmath>
#include <QPushButton>
#include <QLabel>
#include <QVBoxLayout>
#include <QSplitter>
#include <QSplitterHandle>
#include <QFrame>
#include <QStyle>
#include <QStyleOptionButton>
#include <QRegularExpression>
#include <QPainter>
#include <QStyleFactory>
#include <algorithm>
#include <memory>
#include <QToolTip>
#include <QSpinBox>
#include "src/widget/roundedframe.h"
#include <QFormLayout>
#include "src/widget/tool/popupwindowshape.h"
#include <QBuffer>
#include <QHelpEvent>
#include <QTabWidget>
#include <QTabBar>
#include <QComboBox>
#include <QAbstractItemView>
#include <QStackedWidget>
#include <QScrollBar>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QProgressBar>
#include <QAbstractButton>
#include <QMenu>
#include <QLineEdit>
#include <QGroupBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include "src/widget/form/settings/toggleswitch.h"
#include "src/widget/form/settings/advancedform.h"
#include "src/widget/form/relaynodedialog.h"
#include <QTreeWidget>
#include <QHeaderView>
#include "src/widget/form/settings/aboutform.h"
#include "src/net/updatecheck.h"
#include <QToolButton>
#include <QTemporaryDir>
#include <QListWidget>
#include "src/persistence/settings.h"
#include "src/widget/searchform.h"
#include "src/widget/loginscreen.h"
#include "src/widget/tool/messageboxmanager.h"
#include "src/widget/menu/contextmenu.h"
#include "ui_advancedsettings.h"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

class TestStyle : public QObject
{
    Q_OBJECT
private slots:
    void videoCallAvatarKeepsAspectRatio();
    void bubbleDotsHoverIsVisibleOnLightAndDarkThemes();
    void capsuleHoverPreservesButtonGeometry();
    void fractionalScaleKeepsControlsAndTitlesStable();
    void typographyStartsAtSavedScaleWithoutDoubling();
    void menuItemsStayCenteredAndScale();
    void shortMenusKeepAllRowsAndModestSpacing();
    void collapsedSeparatorsDoNotCoverMenuOptions();
    void auxiliaryPagesAndDialogsScaleTogether();
    void updateDialogFollowsCurrentScale();
    void crystalGlassMaterialIsReadableAndReleasesOnThemeChange();
    void glassControlsStayInsideFrontFaceAtEveryScale();
    void successfulLoginIgnoresRepeatedSubmissionAndLateFailure();
    void profileCreationIgnoresRepeatedSubmission();
    void searchConditionsUseFittedPopup();
    void nativePopupUsesRoundedWindowRegion();
    void longMenusCanReachLastOption();
    void headerIconsStayInsideButtonsAtFractionalScale();
    void headerOutlinesShareColorAndStayHollow();
    void headerButtonsIgnoreLegacyBackgroundAndBorders();
    void sliderAndDisappearingControlsScale();
    void chatHeaderShowsCurrentFriendStatus();
    void videoPreviewFitsWidthAndKeepsAspect();
    void avatarCropKeepsResolutionAndCenter();
    void shimmerIsSingleShotAndPreservesInteraction();
    void starNightThemeIsCompleteAndAdditive();
    void darkActionSurfacesAndSwitchesShareDeepBlue();
    void darkOutlineEmphasisAndSearchStylesUseSharedRules();
    void chatToolsMatchThemeSizeAndFriendPresence();
    void roseReferenceRendersPinkLilacAndThemedChatTools();
    void neonPrismReplacesRetiredThemeWithoutRenumbering();
    void referenceThemesPreserveNamesAndReadableColors();
    void deepBlueBubblesUseGentleReadableColors();
    void darkReferenceOutlinesReallyRenderGradients();
    void firstFrameKeepsPreviousWindowUntilPainted();
    void transferActionVectorsRenderAtViewScale();
    void composerButtonsStayCircularAcrossThemes();
    void detailPageDoesNotSqueezeSidebar();
    void primaryButtonUsesThemeAccent();
    void comboPopupsFitRowsAndKeepRoundedWindows();
    void loginDropdownAndSidebarBoundaryFollowEveryTheme();
    void settingsTabsMatchCardEdgesAcrossResizeAndScale();
    void disclosureIconsStayReadableAcrossThemes();
    void isLightColorBasic();
    void isLightColorBoundary();
    void themedInputBackgroundLight();
    void themedInputBackgroundDark();
    void themedBorderLight();
    void themedBorderDark();
    void themedBorderContrast();
    void uiScalePreservesOldLevelsAndAddsLargerLevels();
    void uiScaleFitsLogicalScreenSpace();
    void uiScaleStyleSheetPreservesResourcePaths();
    void uiScaleTreeDoesNotCompound();
    void uiScaleInheritedControlHeightIsScaledOnce();
    void hiddenThemeUpdatesAreCoalescedBeforeShow();
    void settingsPagesOnlyRefreshWhenShown();
    void reparentedSettingsTabsRefreshWhileControllerIsHidden();
    void rebuiltPageRemainsVisibleOnFirstShow();
    void tooltipOverridesInheritedBlackLabelStyle();
    void longTooltipsWrapWithoutLosingContent();
    void tooltipsKeepNaturalWidthAndImageRatio();
    void capsuleButtonPaintsRoundedCorners_data();
    void capsuleButtonPaintsRoundedCorners();
    void dialogTextButtonsKeepHorizontalProportions();
    void contactSearchAndResetFollowThemes();
    void pageHeadingsFollowScaleDespiteParentStyle();
    void linuxNativeTitleWithoutBorder();
    void groupedCapsulesHaveEqualSize();
    void outlinedCapsulesStayVisibleAcrossThemes();
    void searchPanelStaysOpaqueOverChatBackground();
    void headerSeparatorCoversSplitterGap();
    void sidebarBackgroundCoversRealHandleAndFollowsPageVisibility();
    void backgroundPreviewUsesActualThemedToolTip();
    void backgroundPreviewUsesActualThemedToolTip_data();
    void progressOutlineTracksThemeWithoutResettingDownload();
    void microphoneMessageBoxUsesThemeWithTransparentChatParent();
    void reusablePopupsFollowUiScale();
    void relayCardStaysCompactAndMemberMenuKeepsPrivateChat();
    void switchesStayFlatAndCardBordersStayContinuous();
    void switchesRefreshAcrossAllThemePages();
    void relayNodeListScalesWithoutLosingState();
    void neonSwitchesShareButtonGradient();
    void roundedInputsKeepCornersAcrossScaleAndResize();
    void retainedThemeCatalogKeepsNamesAndColors();
    void unmodifiedThemesAndDarkBubblesKeepOriginalPalettes();
    void defaultThemeLoginAndSurfacesStayCoherent();
    void darkLoginAndControlsUseMutedBlue();
    void tintedLightLoginsUseMatchingSurfacesAndControls();
    void previewCardsKeepDistinctOpaqueBackgrounds();
    void menuButtonIndicatorsStayCenteredAndClearOfText();
    void chatBackgroundGalleryActionsFollowUiScale();
};

void TestStyle::fractionalScaleKeepsControlsAndTitlesStable()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(1);
    QWidget page;
    page.resize(800, 500);
    auto* layout = new QVBoxLayout(&page);
    auto* card = new QGroupBox(QStringLiteral("设置标题"));
    QFont title;
    title.setPointSize(14);
    card->setFont(title);
    layout->addWidget(card);
    auto* form = new QFormLayout(card);
    auto* label = new QLabel(QStringLiteral("说明标题"));
    label->setStyleSheet(QStringLiteral("font-size: 18px;"));
    form->addRow(label);
    auto* edit = new QLineEdit(QStringLiteral("输入内容"));
    auto* spin = new QSpinBox;
    spin->setValue(130);
    auto* combo = new QComboBox;
    combo->addItems({QStringLiteral("第一项"), QStringLiteral("第二项")});
    form->addRow(QStringLiteral("文字"), edit);
    form->addRow(QStringLiteral("数值"), spin);
    form->addRow(QStringLiteral("选项"), combo);
    page.show();
    for (int level : {1, 3, 6, 3, 1}) {
        style.setUiScale(level);
        style.setThemeColor(0, 0);
        page.setStyleSheet(style.getStylesheet(QStringLiteral("window/general.qss"), 0));
        Style::scaleUiTree(&page);
        QCoreApplication::processEvents();
        const int height = edit->height();
        const int font = label->fontMetrics().height();
        for (int repeat = 0; repeat < 3; ++repeat) Style::scaleUiTree(&page);
        QCoreApplication::processEvents();
        QCOMPARE(edit->height(), height);
        QCOMPARE(label->fontMetrics().height(), font);
        QCOMPARE(label->font().pixelSize(), qRound(18 * Style::uiScaleFactor()));
        for (auto* field : {static_cast<QWidget*>(edit), static_cast<QWidget*>(spin), static_cast<QWidget*>(combo)})
            QVERIFY2(field->height() >= field->fontMetrics().height(), field->metaObject()->className());
        auto* editor = spin->findChild<QLineEdit*>();
        QVERIFY(editor);
        QVERIFY(spin->rect().contains(editor->geometry()));
        QVERIFY(editor->height() >= editor->fontMetrics().height());
    }
    style.setUiScale(previous);
}

void TestStyle::typographyStartsAtSavedScaleWithoutDoubling()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(3);
    QWidget page;
    QLabel raw(QStringLiteral("未缩放标题"), &page);
    QFont font;
    font.setPixelSize(18);
    raw.setFont(font);
    QLabel managed(QStringLiteral("组件已缩放文字"), &page);
    QFont computed;
    computed.setPixelSize(qRound(12 * Style::uiScaleFactor()));
    Style::setScaledFont(&managed, computed);
    for (int repeat = 0; repeat < 3; ++repeat) {
        Style::ensureReadableControls(&page);
        QCOMPARE(raw.font().pixelSize(), qRound(18 * Style::uiScaleFactor()));
        QCOMPARE(managed.font().pixelSize(), qRound(12 * Style::uiScaleFactor()));
    }
    style.setUiScale(previous);
}

void TestStyle::menuItemsStayCenteredAndScale()
{
    Style style;
    const int previous = Style::getUiScale();
    QWidget host;
    host.setStyleSheet(QStringLiteral("QMenu::item { padding-left: 0px; padding-right: 60px; font-size: 9px; }"));
    QMenu menu(&host);
    auto* first = menu.addAction(QStringLiteral("菜单文字"));
    auto* child = menu.addMenu(QStringLiteral("更多操作"));
    child->addAction(QStringLiteral("子菜单"));
    auto* checked = menu.addAction(QStringLiteral("勾选选项"));
    checked->setCheckable(true);
    checked->setChecked(true);
    for (int theme : {0, 1}) {
        style.setThemeColor(theme, 0);
        for (int level : {1, 3, 6, 1}) {
            style.setUiScale(level);
            style.applyThemeToMenu(&menu);
            menu.popup(QPoint(100, 100));
            QCoreApplication::processEvents();
            menu.setActiveAction(nullptr);
            const QRect item = QRect(0,menu.actionGeometry(first).top(),menu.width(),menu.actionGeometry(first).height());
            QVERIFY(menu.width() >= menu.fontMetrics().horizontalAdvance(first->text()));
            QVERIFY(menu.width() < qRound(240 * Style::uiScaleFactor()));
            QCOMPARE(menu.font().pixelSize(), qRound(13 * Style::uiScaleFactor()));
            QVERIFY(menu.rect().contains(item));
            QVERIFY(!menu.mask().isEmpty());
            QVERIFY(!menu.mask().contains(QPoint(0, 0)));
            QVERIFY(menu.mask().contains(menu.rect().center()));
            const QImage image = menu.grab().toImage();
            const qreal dpr = image.devicePixelRatio();
            QRect ink;
            const QColor text = menu.palette().color(QPalette::WindowText);
            const QRect pixels = item.adjusted(qRound(12*Style::uiScaleFactor()),0,-qRound(12*Style::uiScaleFactor()),0);
            for (int y = qRound(pixels.top() * dpr); y < qRound(pixels.bottom() * dpr); ++y)
                for (int x = qRound(pixels.left() * dpr); x < qRound(pixels.right() * dpr); ++x)
                    {
                        const auto pixel = image.pixelColor(x, y);
                        const auto background = menu.palette().color(QPalette::Window);
                        auto difference = [](const QColor& a, const QColor& b) {
                            return qAbs(a.red() - b.red()) + qAbs(a.green() - b.green()) + qAbs(a.blue() - b.blue());
                        };
                        if (difference(pixel, text) < difference(pixel, background))
                            ink = ink.united(QRect(x,y,1,1));
                    }
            QVERIFY(!ink.isEmpty());
            QVERIFY(qAbs(ink.left() / dpr - (qRound(4*Style::uiScaleFactor())+1+qRound(8*Style::uiScaleFactor())+qRound(16*Style::uiScaleFactor())+qRound(5*Style::uiScaleFactor()))) < 5 * Style::uiScaleFactor());
            QVERIFY(image.pixelColor(0, 0).alpha() == 0);
            menu.setActiveAction(child->menuAction());
            QTest::keyClick(&menu, Qt::Key_Right);
            QTRY_VERIFY(child->isVisible());
            QVERIFY(qAbs(child->frameGeometry().left()-menu.frameGeometry().right()) < qRound(12*Style::uiScaleFactor()));
            child->hide();
            const bool before = checked->isChecked();
            menu.setActiveAction(checked);
            QTest::keyClick(&menu, Qt::Key_Return);
            QCOMPARE(checked->isChecked(), !before);
            menu.hide();
        }
    }
    style.setUiScale(previous);
}

void TestStyle::shortMenusKeepAllRowsAndModestSpacing()
{
    Style style;
    const int previous = Style::getUiScale();
    for (int theme : {0, 1}) {
        style.setThemeColor(theme, 0);
        for (int level : {1, 3, 6}) {
            style.setUiScale(level);
            QMenu menu;
            for (const QString& text : {QStringLiteral("复制"), QStringLiteral("粘贴"), QStringLiteral("删除")})
                menu.addAction(text);
            style.applyThemeToMenu(&menu);
            menu.popup(QPoint(100,100));
            QCoreApplication::processEvents();
            menu.setActiveAction(nullptr);
            QVERIFY(menu.width() < qRound(145 * Style::uiScaleFactor()));
            const auto image = menu.grab().toImage();
            for (auto* action : menu.actions()) {
                const QRect row = menu.actionGeometry(action).intersected(menu.rect());
                QVERIFY(menu.rect().contains(row));
                const int line = QFontMetrics(action->font()).height();
                QVERIFY(row.height() >= line + qRound(6 * Style::uiScaleFactor()));
                QVERIFY(row.height() <= line + qRound(20 * Style::uiScaleFactor()));
                QRect ink;
                const auto text = menu.palette().color(QPalette::WindowText);
                const auto bg = menu.palette().color(QPalette::Window);
                for (int y=row.top(); y<=row.bottom(); ++y) for(int x=row.left(); x<=row.right(); ++x) {
                    const auto c = image.pixelColor(qRound(x*image.devicePixelRatio()),qRound(y*image.devicePixelRatio()));
                    auto delta=[](QColor a,QColor b) { return qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue()); };
                    if(delta(c,text)<delta(c,bg)) ink=ink.united(QRect(x,y,1,1));
                }
                QVERIFY(!ink.isEmpty());
                // 字体回退的排版边界不等于可见笔画；以同字体完整渲染为参照，继续检查是否裁字。
                const qreal dpr = image.devicePixelRatio();
                const QSize referenceSize(QFontMetrics(action->font()).horizontalAdvance(action->text())+20, line*3);
                QImage reference(qRound(referenceSize.width()*dpr),qRound(referenceSize.height()*dpr),QImage::Format_ARGB32);
                reference.setDevicePixelRatio(dpr); reference.fill(bg);
                QPainter referencePainter(&reference); referencePainter.setFont(action->font()); referencePainter.setPen(text);
                referencePainter.drawText(QRect(QPoint(),referenceSize),Qt::AlignLeft|Qt::AlignVCenter,action->text()); referencePainter.end();
                QRect fullInk;
                for(int y=0;y<reference.height();++y)for(int x=0;x<reference.width();++x){
                    const auto c=reference.pixelColor(x,y);
                    auto delta=[](QColor a,QColor b){return qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());};
                    if(delta(c,text)<delta(c,bg))fullInk=fullInk.united(QRect(x,y,1,1));
                }
                QVERIFY(!fullInk.isEmpty());
                if(ink.height()*dpr < fullInk.height()-3*dpr){
                    qWarning() << "菜单文字诊断" << theme << level << action->text() << row << ink << fullInk << action->font() << menu.font();
                    const QString capture=qEnvironmentVariable("QTOX_MENU_CAPTURE");
                    if(!capture.isEmpty()){image.save(capture+QStringLiteral("-menu.png"));reference.save(capture+QStringLiteral("-reference.png"));}
                }
                QVERIFY2(ink.height()*dpr >= fullInk.height()-3*dpr,
                         "Menu scrolling strips must not paint over any option");
            }
            menu.hide();
        }
    }
    style.setUiScale(previous);
}

void TestStyle::collapsedSeparatorsDoNotCoverMenuOptions()
{
    Style style;const int previous=Style::getUiScale();
    style.setThemeColor(0,0);
    for(int level:{1,3,6}) {
        style.setUiScale(level);
        QMenu menu;menu.addSeparator();
        auto* first=menu.addAction(QStringLiteral("复制"));first->setShortcut(QKeySequence::Copy);
        menu.addSeparator();menu.addSeparator();
        auto* last=menu.addAction(QStringLiteral("粘贴"));last->setShortcut(QKeySequence::Paste);
        menu.addSeparator();
        menu.popup(QPoint(100,100));QCoreApplication::processEvents();menu.setActiveAction(nullptr);
        const QImage image=menu.grab().toImage();
        const QString capture=qEnvironmentVariable("QTOX_MENU_CAPTURE");
        if(!capture.isEmpty())image.save(capture+QStringLiteral("/compact-menu-%1.png").arg(level));
        for(auto* action:{first,last}) {
            QRect ink;const QRect row=menu.actionGeometry(action).intersected(menu.rect());
            const auto text=menu.palette().color(QPalette::WindowText),bg=menu.palette().color(QPalette::Window);
            for(int y=row.top();y<=row.bottom();++y)for(int x=row.left();x<=row.right();++x) {
                const QPoint pixel(qRound(x*image.devicePixelRatio()),qRound(y*image.devicePixelRatio()));
                if(!image.rect().contains(pixel))continue;
                const auto c=image.pixelColor(pixel);
                auto delta=[](QColor a,QColor b){return qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());};
                if(delta(c,text)<delta(c,bg))ink=ink.united(QRect(x,y,1,1));
            }
            const int expectedWidth=menu.fontMetrics().horizontalAdvance(action->text())+
                menu.fontMetrics().horizontalAdvance(action->shortcut().toString(QKeySequence::NativeText));
            QVERIFY2(ink.width()>=expectedWidth*.8,"Both label and complete shortcut must remain visible");
            QVERIFY2(ink.height()>=QFontMetrics(action->font()).tightBoundingRect(action->text()).height()-3,
                qPrintable(QString("row=%1 ink=%2 expected=%3").arg(action->text()).arg(ink.height()).arg(QFontMetrics(action->font()).tightBoundingRect(action->text()).height())));
        }
        const int content=menu.fontMetrics().horizontalAdvance(first->text())+
            menu.fontMetrics().horizontalAdvance(first->shortcut().toString(QKeySequence::NativeText));
        QVERIFY2(menu.width()<=content+qRound(40*Style::uiScaleFactor()),qPrintable(QString("width=%1 content=%2").arg(menu.width()).arg(content)));
        menu.hide();
    }
    style.setUiScale(previous);
}

void TestStyle::videoCallAvatarKeepsAspectRatio()
{
    QPixmap avatar(100, 100);
    avatar.fill(Qt::red);
    VideoSurface surface(avatar, nullptr, true);
    surface.resize(600, 300);
    surface.show();
    QCoreApplication::processEvents();
    const QImage image = surface.grab().toImage();
    QRect redBounds;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (image.pixelColor(x, y).red() > 240 && image.pixelColor(x, y).green() < 20)
                redBounds = redBounds.united(QRect(x, y, 1, 1));
    QVERIFY(!redBounds.isEmpty());
    QCOMPARE(redBounds.width(), redBounds.height());
    QVERIFY(qAbs(redBounds.center().x() - image.rect().center().x()) <= 1);
    QCOMPARE(image.pixelColor(0, image.height() / 2), QColor(Qt::black));
}

void TestStyle::capsuleHoverPreservesButtonGeometry()
{
    Style style;
    QPushButton button(QStringLiteral("好友"));
    button.setObjectName(QStringLiteral("filterFriendsTab"));
    button.setFixedSize(100, 32);
    button.setStyleSheet(QStringLiteral("QPushButton { background: #888888; border: none; }"));
    style.applyCapsuleHover(&button);
    button.show();
    QCoreApplication::processEvents();
    QCOMPARE(button.size(), QSize(100, 32));
    QImage image(button.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    button.render(&image);
    QVERIFY(image.pixelColor(50, 3) != image.pixelColor(0, 0));
}

void TestStyle::bubbleDotsHoverIsVisibleOnLightAndDarkThemes()
{
    Style style;
    for (int theme : {0, 1}) {
        style.setThemeColor(theme, theme);
        style.applyTheme();
        const QColor background = style.getColor(Style::ColorPalette::GroundBase);
        QGraphicsScene scene;
        auto* button = new ThreeDotsButton(style);
        scene.addItem(button);
        button->setVisible(true);
        QGraphicsSceneHoverEvent enter(QEvent::GraphicsSceneHoverEnter);
        QVERIFY(scene.sendEvent(button, &enter));
        QImage image(46, 56, QImage::Format_ARGB32_Premultiplied);
        image.fill(background);
        QPainter painter(&image);
        button->paint(&painter, nullptr, nullptr);
        painter.end();
        const QColor hover = image.pixelColor(31, 28);
        QVERIFY2(Style::contrastRatio(background, hover) >= 1.25,
                 "Hover circle must remain visible on the chat background");
        if (!Style::isLightColor(background)) QVERIFY(hover.lightness() > background.lightness());
    }
}

void TestStyle::profileCreationIgnoresRepeatedSubmission()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    Paths paths(Paths::Portable::Portable);
    paths.setPortablePath(temporary.path());
    Style style;
    LoginScreen login(paths, style, 0);
    auto* username = login.findChild<QLineEdit*>(QStringLiteral("newUsername"));
    auto* create = login.findChild<QPushButton*>(QStringLiteral("createAccountButton"));
    QVERIFY(username);
    QVERIFY(create);
    username->setText(QStringLiteral("new-account"));
    QSignalSpy created(&login, &LoginScreen::createNewProfile);
    QSignalSpy errors(&login, &LoginScreen::failure);
    create->click();
    QCOMPARE(created.count(), 1);
    QFile profile(temporary.filePath(QStringLiteral("new-account.tox")));
    QVERIFY(profile.open(QIODevice::WriteOnly));
    profile.close();
    create->click();
    QCOMPARE(created.count(), 1);
    QCOMPARE(errors.count(), 0);
    login.onProfileLoaded();
    create->click();
    QCOMPARE(errors.count(), 0);

    Paths otherPaths(Paths::Portable::Portable);
    otherPaths.setPortablePath(temporary.path());
    LoginScreen existing(otherPaths, style, 0);
    existing.findChild<QLineEdit*>(QStringLiteral("newUsername"))->setText(QStringLiteral("new-account"));
    QSignalSpy existingErrors(&existing, &LoginScreen::failure);
    existing.findChild<QPushButton*>(QStringLiteral("createAccountButton"))->click();
    QCOMPARE(existingErrors.count(), 1);
    QVERIFY(profile.exists());
}

void TestStyle::successfulLoginIgnoresRepeatedSubmissionAndLateFailure()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    Paths paths(Paths::Portable::Portable); paths.setPortablePath(temporary.path());
    Style style;
    LoginScreen login(paths, style, 0);
    auto* names = login.findChild<QComboBox*>(QStringLiteral("loginUsernames"));
    QVERIFY(names);
    names->addItem(QStringLiteral("test-account"));
    names->setCurrentText(QStringLiteral("test-account"));
    QSignalSpy requests(&login, &LoginScreen::loadProfile);
    QVERIFY(QMetaObject::invokeMethod(&login, "onLogin", Qt::DirectConnection));
    QCOMPARE(requests.count(), 1);
    QVERIFY(QMetaObject::invokeMethod(&login, "onLogin", Qt::DirectConnection));
    QCOMPARE(requests.count(), 1);
    QVERIFY(QMetaObject::invokeMethod(&login, "onProfileLoaded", Qt::DirectConnection));
    int errors = 0;
    QTimer::singleShot(20, &login, [&] {
        for (auto* window : QApplication::topLevelWidgets())
            if (auto* message = qobject_cast<QMessageBox*>(window)) { ++errors; message->reject(); }
    });
    QVERIFY(QMetaObject::invokeMethod(&login, "onProfileLoadFailed", Qt::DirectConnection));
    QTest::qWait(30);
    QCOMPARE(errors, 0);
    QVERIFY(QMetaObject::invokeMethod(&login, "onLogin", Qt::DirectConnection));
    QCOMPARE(requests.count(), 1);
}

void TestStyle::searchConditionsUseFittedPopup()
{
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    Style style;
    const int previous = Style::getUiScale();
    SearchForm panel(settings, style); panel.show();
    auto* combo = panel.findChild<QComboBox*>(QStringLiteral("startSearchComboBox"));
    QVERIFY(combo); QCOMPARE(combo->count(), 4);
    for (int scale : {1, 3, 6}) {
        style.setUiScale(scale); QCoreApplication::processEvents();
        combo->showPopup(); QCoreApplication::processEvents();
        QCOMPARE(combo->view()->verticalScrollBar()->maximum(), 0);
        QVERIFY(combo->view()->window()->property("qtoxRoundedPopup").isValid() || !combo->view()->window()->mask().isEmpty());
        combo->hidePopup();
    }
    style.setUiScale(previous); QCoreApplication::processEvents();
}

void TestStyle::referenceThemesPreserveNamesAndReadableColors()
{
    Style style;
    const QStringList names = Style::getThemeColorNames();
    const QStringList expected{QStringLiteral("蓝焰赤影（Azure Flame）"), QStringLiteral("星穹紫脉（Stellar Violet）"),
        QStringLiteral("幻紫流光（Violet Glow）"), QStringLiteral("曜黑橙锋（Obsidian Orange）"), QStringLiteral("琥珀鎏金（Amber Gold）")};
    const QStringList canvases{QStringLiteral("#080d20"), QStringLiteral("#0b0d32"),
        QStringLiteral("#210b2d"), QStringLiteral("#10100f"), QStringLiteral("#1d1110")};
    for (int i = 0; i < 5; ++i) {
        const int id = 22 + i;
        QVERIFY(Style::isThemeColorAvailable(id));
        QCOMPARE(names.at(id), expected.at(i));
        style.setThemeColor(id, id);
        QVERIFY(style.isTintedTheme());
        const auto* colors = style.controlThemeColors();
        QVERIFY(colors);
        QCOMPARE(colors->canvas.name(), canvases.at(i));
        QVERIFY(Style::contrastRatio(colors->canvas, colors->text) >= 4.5);
        QVERIFY(Style::contrastRatio(colors->surface, colors->text) >= 4.5);
        QVERIFY(style.actionSurfaceStyleSheet(QStringLiteral("QPushButton")).contains(QStringLiteral("qlineargradient")));
    }
    QVERIFY(!Style::isThemeColorAvailable(4));
    QVERIFY(!Style::isThemeColorAvailable(6));
    QVERIFY(!Style::isThemeColorAvailable(14));
    QVERIFY(!Style::isThemeColorAvailable(16));
}

void TestStyle::neonPrismReplacesRetiredThemeWithoutRenumbering()
{
    Style style;
    QVERIFY(!Style::isThemeColorAvailable(4));
    style.setThemeColor(4,4); QVERIFY(style.isDefaultTheme());
    style.setThemeColor(20,20); QVERIFY(style.isCrystalGlassTheme());
    style.setThemeColor(21,21);
    QCOMPARE(style.controlThemeColors(), &Style::neonPrismThemeColors());
    const auto& colors = Style::neonPrismThemeColors();
    QVERIFY(!Style::isLightColor(colors.canvas));
    QVERIFY(Style::contrastRatio(colors.text,colors.canvas)>7);
    QVERIFY(Style::contrastRatio(colors.secondary,colors.input)>4.5);
    QCOMPARE(style.getColor(Style::ColorPalette::Action),colors.accent);
    for (const QString& scope : {QStringLiteral("login"),QStringLiteral("settings"),QStringLiteral("profile"),QStringLiteral("dialog")}) {
        const QString sheet=style.themeControlStyleSheet(scope);
        QVERIFY(sheet.contains(QStringLiteral("gradient(")));
        QVERIFY(sheet.contains(colors.input.name()));
        QVERIFY(!sheet.contains(QStringLiteral("__")));
    }
    QCOMPARE(style.getColor(Style::ColorPalette::TransferGood), QColor("#2fbf7e"));
    if (qEnvironmentVariableIsSet("QTOX_NEON_CAPTURE")) {
        const int previous=Style::getUiScale(); style.setUiScale(1);
        QTemporaryDir temporary; Paths paths(Paths::Portable::Portable); paths.setPortablePath(temporary.path());
        LoginScreen login(paths,style,21); login.show(); QCoreApplication::processEvents();
        auto* brand=login.findChild<QWidget*>(QStringLiteral("leftPanel")); QVERIFY(brand);
        const auto image=brand->grab().toImage();
        // 品牌区中心是白色标志，角落才是没有子控件覆盖的导航背景。
        const auto background = image.pixelColor(16,16);
        QVERIFY(!Style::isLightColor(background));
        QVERIFY(Style::contrastRatio(background, colors.navigationText) > 7);
        QVERIFY(login.grab().save(qEnvironmentVariable("QTOX_NEON_CAPTURE")));
        style.setUiScale(previous);
    }
    style.setThemeColor(0,0);
}

void TestStyle::crystalGlassMaterialIsReadableAndReleasesOnThemeChange()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setThemeColor(20, 20);
    QCoreApplication::processEvents();
    QVERIFY(style.isCrystalGlassTheme());
    QVERIFY(Style::isThemeColorAvailable(20));
    const auto& colors = Style::crystalGlassThemeColors();
    QCOMPARE(style.controlThemeColors(), &colors);
    for (const QColor& surface : {colors.canvas, colors.surface, colors.input}) {
        QVERIFY(Style::contrastRatio(surface, colors.text) >= 7);
        QVERIFY(Style::contrastRatio(surface, colors.secondary) >= 4.5);
    }
    QVERIFY(Style::contrastRatio(colors.accent, Qt::white) >= 4.5);
    QWidget host; host.setObjectName(QStringLiteral("centralwidget")); host.resize(540, 360);
    host.setStyleSheet(style.themeControlStyleSheet(QStringLiteral("settings")) + Style::groupBoxGeometryStyleSheet());
    auto* layout = new QVBoxLayout(&host);
    auto* card = new QGroupBox(QStringLiteral("琉璃幻光"));
    auto* controls = new QVBoxLayout(card);
    auto* input = new QLineEdit(QStringLiteral("冰蓝与淡紫的晶透玻璃"));
    auto* button = new QPushButton(QStringLiteral("操作按钮"));
    controls->addWidget(input); controls->addWidget(button); layout->addWidget(card);
    host.show(); QCoreApplication::processEvents();
    GlassMaterial::refresh(style);
    auto* material = card->findChild<QWidget*>(QStringLiteral("qtoxGlassMaterial"));
    QVERIFY(material);
    QVERIFY(material->testAttribute(Qt::WA_TransparentForMouseEvents));
    QCOMPARE(material->geometry(), card->rect());
    for (int scale : {1, 3, 6}) {
        style.setUiScale(scale); QCoreApplication::processEvents();
        Style::scaleUiTree(&host);
        host.resize(540 + scale*20, 360 + scale*10); QCoreApplication::processEvents();
        QCOMPARE(material->geometry(), card->rect());
    }
    const QImage glass = material->grab().toImage();
    const auto upper = glass.pixelColor(glass.width()/4, glass.height()/4);
    const auto lower = glass.pixelColor(glass.width()*3/4, glass.height()*3/4);
    QVERIFY(upper != lower);
    if (qEnvironmentVariableIsSet("QTOX_GLASS_CAPTURE")) host.grab().save(qEnvironmentVariable("QTOX_GLASS_CAPTURE"));
    style.setThemeColor(0, 0); style.applyTheme(); QCoreApplication::processEvents();
    QTRY_VERIFY(!card->findChild<QWidget*>(QStringLiteral("qtoxGlassMaterial")));
    style.setUiScale(previous); QCoreApplication::processEvents();
}

void TestStyle::glassControlsStayInsideFrontFaceAtEveryScale()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(1); style.setThemeColor(20, 20); style.applyTheme();
    QWidget host;
    auto* outer = new QVBoxLayout(&host);
    auto* group = new QGroupBox(QStringLiteral("玻璃卡片"));
    auto* frame = new RoundedFrame;
    for (QWidget* card : {static_cast<QWidget*>(group), static_cast<QWidget*>(frame)}) {
        auto* layout = new QVBoxLayout(card);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addStretch();
        layout->addWidget(new QSpinBox);
        layout->addWidget(new QPushButton(QStringLiteral("靠近底部的操作按钮")));
        outer->addWidget(card);
    }
    host.resize(800, 650); host.show();
    for (int level : {1, 3, 6, 1, 6}) {
        style.setUiScale(level); style.applyTheme();
        QCoreApplication::processEvents();
        Style::scaleUiTree(&host); GlassMaterial::refresh(style);
        QCoreApplication::processEvents();
        const qreal scale = Style::uiScaleFactor();
        const auto& colors = Style::crystalGlassThemeColors();
        frame->setColors(colors.surface, colors.border, qRound(14*scale));
        GlassMaterial::apply(frame, style);
        for (QWidget* card : {static_cast<QWidget*>(group), static_cast<QWidget*>(frame)}) {
            QPainterPath face;
            const qreal radius = 14*scale;
            face.addRoundedRect(QRectF(card->rect()).adjusted(2, 1.5, -2,
                -qMin(radius*.5, card->height()/12.0)-2), radius, radius);
            for (auto* control : card->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
                if (!qobject_cast<QAbstractButton*>(control) && !qobject_cast<QSpinBox*>(control)) continue;
                const QRect controlRect = control->geometry();
                QVERIFY2(face.contains(QRectF(control->geometry())),
                         qPrintable(QStringLiteral("%1 %2 scale=%3 control=%4 rect=(%5,%6 %7x%8)")
                             .arg(QString::fromLatin1(card->metaObject()->className()), card->objectName())
                             .arg(scale).arg(QString::fromLatin1(control->metaObject()->className()))
                             .arg(controlRect.x()).arg(controlRect.y()).arg(controlRect.width()).arg(controlRect.height())));
            }
            QCOMPARE(card->layout()->contentsMargins().bottom(), qRound(22*scale));
        }
        QVERIFY(!frame->findChild<QWidget*>(QStringLiteral("qtoxGlassMaterial")));
    }
    style.setThemeColor(0, 0); style.applyTheme();
    QTRY_COMPARE(group->layout()->contentsMargins(), QMargins());
    QTRY_COMPARE(frame->layout()->contentsMargins(), QMargins());
    style.setUiScale(previous); QCoreApplication::processEvents();
}

void TestStyle::auxiliaryPagesAndDialogsScaleTogether()
{
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(1);
    style.setThemeColor(0, 0);
    QCoreApplication::processEvents();
    settings.setProxyAddr(QStringLiteral("proxy-unreachable.invalid"));
    QElapsedTimer proxyTimer; proxyTimer.start();
    AdvancedForm proxy(settings, style, messages);
    QVERIFY2(proxyTimer.elapsed() < 1500, "Proxy settings must not perform blocking DNS queries");
    proxy.resize(650,1000); proxy.show();
    QCoreApplication::processEvents();
    auto* reset=proxy.findChild<QPushButton*>(QStringLiteral("resetButton"));
    auto* relay=proxy.findChild<QGroupBox*>(QStringLiteral("relayGroup"));
    QVERIFY(reset);
    if (!relay) for (auto* card:proxy.findChildren<QGroupBox*>())
        if(card->title().contains(QStringLiteral("中继"))) relay=card;
    QVERIFY(relay);
    QVERIFY(reset->geometry().top() - relay->geometry().bottom() < 30);
    UpdateCheck checker(settings);
    AboutForm about(checker,QString(),QString(),style);
    about.resize(800,650);about.show();
    QCoreApplication::processEvents();
    auto* group=about.findChild<QGroupBox*>(QStringLiteral("changelogGroup"));
    QVERIFY(group);
    const auto headings=group->findChildren<QToolButton*>();
    QVERIFY(!headings.isEmpty());
    QVERIFY(QRegularExpression(QStringLiteral(R"(^v[0-9]{4}\.[0-9]{2} \([0-9]{4}-[0-9]{2}-[0-9]{2}\)$)"))
                .match(headings.first()->text()).hasMatch());
    headings.first()->setChecked(true);
    const int initial=headings.first()->fontMetrics().height();
    QDialog dialog;
    auto* layout=new QVBoxLayout(&dialog);
    auto* label=new QLabel(QStringLiteral("弹窗文字"));
    auto* action=new QPushButton(QStringLiteral("确定"));
    layout->addWidget(label);layout->addWidget(action);
    PopupWindowShape::apply(&dialog,style);dialog.show();
    QCoreApplication::processEvents();
    const int dialogInitial=action->fontMetrics().height();
    QTemporaryDir loginDirectory;
    Paths paths(Paths::Portable::Portable); paths.setPortablePath(loginDirectory.path());
    LoginScreen login(paths,style,0);login.show();
    QCoreApplication::processEvents();
    QMap<QString,int> loginSizes;
    for(const auto& name:{"fieldLabel","toggleLabel","loginButton","newUsername","newPass","linkBtn"}) {
        auto* control=login.findChild<QWidget*>(QString::fromLatin1(name));
        QVERIFY(control);loginSizes.insert(QString::fromLatin1(name),control->fontMetrics().height());
    }
    style.setUiScale(6);
    QTRY_VERIFY(headings.first()->fontMetrics().height() > initial*1.6);
    QVERIFY(headings.first()->isChecked());
    QTRY_VERIFY(action->fontMetrics().height() > dialogInitial*1.6);
    for(auto it=loginSizes.cbegin();it!=loginSizes.cend();++it) {
        auto* control=login.findChild<QWidget*>(it.key());
        QTRY_VERIFY2(control->fontMetrics().height()>it.value()*1.6,qPrintable(it.key()));
    }
    style.setUiScale(previous);
}

void TestStyle::longMenusCanReachLastOption()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(3);
    QMenu menu;
    QAction* last = nullptr;
    for (int i = 0; i < 80; ++i) last = menu.addAction(QStringLiteral("操作选项 %1").arg(i));
    style.applyThemeToMenu(&menu);
    menu.popup(QPoint(100, 100));
    QCoreApplication::processEvents();
    QTest::keyClick(&menu, Qt::Key_End);
    QTRY_COMPARE(menu.activeAction(), last);
    QVERIFY(menu.rect().contains(menu.actionGeometry(last).center()));
    menu.hide();
    style.setUiScale(previous);
}

void TestStyle::nativePopupUsesRoundedWindowRegion()
{
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() != QStringLiteral("windows")) QSKIP("仅原生 Windows 平台执行区域检查");
    Style style;
    QWidget popup(nullptr, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    popup.resize(240, 140);
    popup.winId();
    PopupWindowShape::apply(&popup, style);
    QCoreApplication::processEvents();
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    QVERIFY(region);
    const int kind = GetWindowRgn(reinterpret_cast<HWND>(popup.winId()), region);
    const bool cornerOutside = !PtInRegion(region, 0, 0);
    const bool centerInside = PtInRegion(region, 120, 70);
    DeleteObject(region);
    QVERIFY(kind != ERROR);
    QVERIFY(cornerOutside);
    QVERIFY(centerInside);
    QVERIFY(!popup.isVisible());
#else
    QSKIP("Windows 原生窗口区域验证");
#endif
}

void TestStyle::headerIconsStayInsideButtonsAtFractionalScale()
{
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    Style style;
    const int previous = Style::getUiScale();
    ChatFormHeader header(settings, style);
    header.resize(700, 120);
    header.show();
    for (int level : {1, 3, 6, 1}) {
        style.setUiScale(level);
        style.applyTheme();
        QCoreApplication::processEvents();
        auto* button = header.findChild<QPushButton*>(QStringLiteral("searchButton"));
        QVERIFY(button);
        QTRY_COMPARE(button->size(), QSize(qRound(34 * Style::uiScaleFactor()), qRound(34 * Style::uiScaleFactor())));
        QCOMPARE(button->size(), header.findChild<QPushButton*>(QStringLiteral("callButton"))->size());
        QCOMPARE(button->iconSize(), QSize(qRound(22 * Style::uiScaleFactor()), qRound(22 * Style::uiScaleFactor())));
        QVERIFY(button->width() >= button->iconSize().width());
        QVERIFY(button->height() >= button->iconSize().height());
        QVERIFY(header.rect().contains(QRect(button->mapTo(&header, QPoint()), button->size())));
    }
    style.setUiScale(previous);
}

void TestStyle::headerButtonsIgnoreLegacyBackgroundAndBorders()
{
    MessageBoxManager messages(nullptr); Settings settings(messages, Paths::Portable::Portable); Style style;
    const int previous = Style::getUiScale();
    ChatFormHeader header(settings, style); header.resize(800, 120); header.show();
    for (int theme : {0, 1, 2, 3}) for (int scale : {1, 3, 6}) {
        style.setThemeColor(theme, theme); style.setUiScale(scale);
        header.reloadTheme(); header.updateCallButtons(true, false, false);
        for (const auto* name : {"callButton", "videoButton", "searchButton"}) {
            auto* button = header.findChild<QPushButton*>(QString::fromLatin1(name));
            QVERIFY(button); QVERIFY(button->property("qtoxSingleOutlinePaint").toBool());
            // 人为留下旧背景图和边框，实际按钮也必须只显示一份空心图标。
            button->setStyleSheet(button->styleSheet() + QStringLiteral(
                "QPushButton { border:4px solid #ff0000; background-image:url(:/themes/default/chatForm/callButton.svg); }"));
            QCoreApplication::processEvents();
            QVERIFY(!button->findChild<QWidget*>(QStringLiteral("qtoxThemeShimmerOverlay")));
            const auto rendered = button->grab().toImage();
            int redBorder = 0;
            for (int y=0; y<rendered.height(); ++y) for (int x=0; x<rendered.width(); ++x) {
                const auto pixel=rendered.pixelColor(x,y);
                if (pixel.red()>245 && pixel.green()<10 && pixel.blue()<10) ++redBorder;
            }
            QCOMPARE(redBorder, 0);
            QVERIFY(!button->testAttribute(Qt::WA_StyledBackground));
            QSignalSpy clicks(button, &QPushButton::clicked);
            QTest::mouseClick(button, Qt::LeftButton);
            QCOMPARE(clicks.count(), 1);
        }
    }
    style.setUiScale(previous); QCoreApplication::processEvents();
}

void TestStyle::headerOutlinesShareColorAndStayHollow()
{
    MessageBoxManager messages(nullptr);Settings settings(messages,Paths::Portable::Portable);Style style;
    const int previous=Style::getUiScale();
    ChatFormHeader header(settings,style);header.resize(800,130);header.show();
    for(int theme=0;theme<Style::getThemeColorNames().size();++theme) {
        if(!Style::isThemeColorAvailable(theme))continue;
        style.setThemeColor(theme,theme);
        for(int level:{1,3,6}) {
            style.setUiScale(level);header.reloadTheme();
            for(bool online:{true,false}) {
                header.updateCallButtons(online,false,false);
                const QColor expected=online?style.controlAccent(Style::ColorPalette::Action):QColor("#888888");
                for(const auto& name:{"searchButton","callButton","videoButton"}) {
                    auto* button=header.findChild<QPushButton*>(QString::fromLatin1(name));QVERIFY(button);
                    auto image=button->icon().pixmap(button->iconSize(),button->isEnabled()?QIcon::Normal:QIcon::Disabled).toImage();
                    int painted=0,opaque=0;
                    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x) {
                        const auto c=image.pixelColor(x,y);if(c.alpha()>10)++painted;
                        if(c.alpha()>220){++opaque;QVERIFY(qAbs(c.red()-expected.red())<=2);QVERIFY(qAbs(c.green()-expected.green())<=2);QVERIFY(qAbs(c.blue()-expected.blue())<=2);}
                    }
                    QVERIFY(opaque>5);QVERIFY(painted<image.width()*image.height()*0.55);
                    QVERIFY(button->styleSheet().contains(QStringLiteral("background-image:none")));
                }
            }
        }
    }
    style.setUiScale(previous);
}

void TestStyle::sliderAndDisappearingControlsScale()
{
    MessageBoxManager messages(nullptr);Settings settings(messages,Paths::Portable::Portable);Style style;
    const int previous=Style::getUiScale();style.setUiScale(1);
    DisappearingMessagePanel panel(settings,style);panel.resize(700,500);panel.show();
    DiscreteSlider slider;slider.setRange(0,1);slider.setTickLabels({QStringLiteral("100%"),QStringLiteral("200%")});
    slider.setTickPosition(QSlider::NoTicks);
    QFont tiny;tiny.setPixelSize(8);slider.setFont(tiny);
    QCoreApplication::processEvents();
    const auto toggles=panel.findChildren<ToggleSwitch*>();QCOMPARE(toggles.size(),3);
    const int initial=toggles.first()->fontMetrics().height();
    const int initialHeight=slider.sizeHint().height();
    int textHeight=0;
    for(int level:{1,6,1,6}) {
        style.setUiScale(level);QCoreApplication::processEvents();
        for(auto* toggle:toggles) QCOMPARE(toggle->font().pixelSize(),Style::getFont(Style::Font::Medium).pixelSize());
        if(level==6){QVERIFY(toggles.first()->fontMetrics().height()>initial*1.6);QVERIFY(slider.sizeHint().height()>initialHeight*1.7);}
        for(auto* radio:panel.findChildren<QRadioButton*>())QVERIFY(radio->fontMetrics().height()>=toggles.first()->fontMetrics().height()-2);
        slider.resize(600,slider.sizeHint().height());slider.show();QCoreApplication::processEvents();
        const auto image=slider.grab().toImage();QRect ink;
        const auto color=slider.palette().color(QPalette::WindowText);
        for(int y=slider.height()/2+qRound(8*Style::uiScaleFactor());y<slider.height();++y)
            for(int x=0;x<slider.width();++x){const auto c=image.pixelColor(x,y);if(qAbs(c.red()-color.red())+qAbs(c.green()-color.green())+qAbs(c.blue()-color.blue())<60)ink=ink.united(QRect(x,y,1,1));}
        QVERIFY(!ink.isEmpty());
        if(level==1)textHeight=ink.height();else QVERIFY(ink.height()>textHeight*1.6);
    }
    UpdateDialog update(style);update.reloadTheme();
    QVERIFY(update.findChild<QPushButton*>(QStringLiteral("updateDialogDownloadBtn")));
    style.setUiScale(previous);
}

void TestStyle::updateDialogFollowsCurrentScale()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(1);
    UpdateDialog dialog(style);
    auto* download = dialog.findChild<QPushButton*>(QStringLiteral("updateDialogDownloadBtn"));
    QVERIFY(download);
    for (int level : {1, 6, 1}) {
        style.setUiScale(level);
        dialog.showUpdateDialog(QStringLiteral("2611.13"), QStringLiteral("2611.14"));
        QCoreApplication::processEvents();
        const qreal factor = Style::uiScaleFactor();
        QCOMPARE(dialog.size(), QSize(qRound(300 * factor), qRound(200 * factor)));
        const QRect buttonRect(download->mapTo(&dialog, QPoint()), download->size());
        QVERIFY(dialog.rect().contains(buttonRect));
        dialog.hide();
    }
    style.setUiScale(previous);
}

void TestStyle::chatHeaderShowsCurrentFriendStatus()
{
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    Style style;
    ChatFormHeader header(settings, style);
    header.resize(700, 100);
    header.show();
    auto* label = header.findChild<QLabel*>(QStringLiteral("nameLabel"));
    QVERIFY(label);
    header.setName(QStringLiteral("好友旧名称"));
    for (auto status : {Status::Status::Online, Status::Status::Away,
                         Status::Status::Busy, Status::Status::Offline}) {
        header.setFriendStatus(status);
        header.setName(QStringLiteral("好友新名称"));
        header.reloadTheme();
        QCoreApplication::processEvents();
        QCOMPARE(label->text(), Status::getTitle(status));
        QCOMPARE(header.getAvatar()->property("qtoxAvatarStatus").toInt(), static_cast<int>(status));
        const QImage rendered = header.getAvatar()->grab().toImage();
        QVERIFY(!rendered.isNull());
    }
    ChatFormHeader group(settings, style);
    group.setMode(ChatFormHeader::None);
    group.setName(QStringLiteral("群名称"));
    QCOMPARE(group.findChild<QLabel*>(QStringLiteral("nameLabel"))->text(), QStringLiteral("群名称"));
    QVERIFY(!group.getAvatar()->property("qtoxAvatarStatus").isValid());
}

void TestStyle::detailPageDoesNotSqueezeSidebar()
{
    for (int contentWidth : {900, 1800}) {
        QSplitter split;
        auto* sidebar = new QWidget;
        sidebar->setMinimumWidth(60);
        auto* host = new QWidget;
        auto* layout = new QVBoxLayout(host);
        split.addWidget(sidebar); split.addWidget(host);
        split.resize(800, 600); split.setSizes({240, 560}); split.show();
        QCoreApplication::processEvents();
        const int before = sidebar->width();
        auto* page = new QWidget;
        auto* column = new QVBoxLayout(page);
        auto* scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        auto* content = new QWidget;
        content->setMinimumSize(contentWidth, 800);
        scroll->setWidget(content); column->addWidget(scroll);
        ResponsivePage::apply(page, scroll);
        layout->addWidget(page);
        QCoreApplication::processEvents();
        QCOMPARE(sidebar->width(), before);
        QVERIFY(page->width() <= host->width());
        QVERIFY(scroll->horizontalScrollBar()->maximum() > 0);
        QCOMPARE(split.width(), 800);
    }
}

void TestStyle::videoPreviewFitsWidthAndKeepsAspect()
{
    QWidget host;
    auto* layout = new QVBoxLayout(&host);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* video = new VideoSurface(QPixmap(), &host);
    layout->addWidget(video);
    host.resize(640, 480);
    video->setPreviewAutoFit(true);
    host.show();
    QCoreApplication::processEvents();
    QCOMPARE(host.height(), 360);
    QCOMPARE(video->getBoundingRect().size(), QSize(640, 360));
    host.resize(320, 180);
    QCoreApplication::processEvents();
    QCOMPARE(host.height(), 180);
    QCOMPARE(video->getBoundingRect().size(), QSize(320, 180));
    video->setPreviewAutoFit(false);
    QCOMPARE(host.maximumHeight(), QWIDGETSIZE_MAX);
}

void TestStyle::avatarCropKeepsResolutionAndCenter()
{
    QPixmap original(512, 512);
    original.fill(Qt::red);
    {
        QPainter painter(&original);
        painter.fillRect(QRect(256, 0, 256, 512), Qt::green);
    }
    AvatarEditorDialog editor(nullptr, original);
    const auto result = editor.getCroppedPixmap();
    QCOMPARE(result.size(), QSize(256, 256));
    QCOMPARE(result.devicePixelRatioF(), 1.0);
    const auto pixels = result.toImage();
    QCOMPARE(pixels.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(pixels.pixelColor(64, 128), QColor(Qt::red));
    QCOMPARE(pixels.pixelColor(192, 128), QColor(Qt::green));
}

void TestStyle::shimmerIsSingleShotAndPreservesInteraction()
{
    {
        Style theme;
        theme.setThemeColor(1, 1);
        QWidget host;
        QComboBox combo(&host);
        combo.setEditable(true);
        ThemeShimmer::apply(&combo, theme);
        ThemeShimmer::apply(combo.lineEdit(), theme);
        QVERIFY(combo.property("qtoxThemeShimmerInstalled").toBool());
        QVERIFY(!combo.lineEdit()->property("qtoxThemeShimmerInstalled").toBool());
        QCOMPARE(combo.lineEdit()->findChildren<QWidget*>(QStringLiteral("qtoxThemeShimmerOverlay")).size(), 0);
    }
    const QString existing = QStringLiteral("QPushButton { background: qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #112233,stop:1 #445566); }");
    QCOMPARE(ThemeShimmer::gradientBackgrounds(existing), existing);
    QVERIFY(ThemeShimmer::gradientBackgrounds(QStringLiteral("QPushButton { background: #123456; color: #ffffff; }")).contains(QStringLiteral("stop:0.5 #123456")));
    Style theme;
    theme.setThemeColor(0, 0);
    QWidget host;
    QPushButton button(QStringLiteral("确定"), &host);
    button.setGeometry(20, 20, 160, 32);
    host.resize(220, 100);
    host.show();
    QCoreApplication::processEvents();
    const QRect geometry = button.geometry();
    QPointer<QVariantAnimation> previousAnimation;
    for (int index = 0; index < Style::getThemeColorNames().size(); ++index) {
        if (!Style::isThemeColorAvailable(index)) continue;
        theme.setThemeColor(index, index);
        ThemeShimmer::refresh(theme);
        auto* overlay = button.findChild<QWidget*>(QStringLiteral("qtoxThemeShimmerOverlay"));
        const bool light = Style::isLightColor(theme.getColor(Style::ColorPalette::GroundBase));
        if (light) {
            QVERIFY(!overlay);
            QVERIFY(!button.property("qtoxThemeShimmerInstalled").toBool());
            QVERIFY(previousAnimation.isNull());
            QCOMPARE(button.geometry(), geometry);
            continue;
        }
        QVERIFY(overlay);
        QVERIFY(overlay->testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(overlay->focusPolicy(), Qt::NoFocus);
        auto* animation = overlay->findChild<QVariantAnimation*>(QStringLiteral("qtoxThemeShimmerAnimation"));
        QVERIFY(animation);
        previousAnimation = animation;
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(&button, &leave);
        QEnterEvent enter(QPointF(10, 10), QPointF(10, 10), QPointF(30, 30));
        QCoreApplication::sendEvent(&button, &enter);
        QCOMPARE(animation->state(), QAbstractAnimation::Running);
        animation->setCurrentTime(300);
        QVERIFY(!button.grab().isNull());
        animation->setCurrentTime(animation->duration());
        QCOMPARE(animation->state(), QAbstractAnimation::Stopped);
        QCOMPARE(button.geometry(), geometry);
    }
    QSignalSpy clicked(&button, &QPushButton::clicked);
    QTest::mouseClick(&button, Qt::LeftButton);
    QCOMPARE(clicked.count(), 1);
    theme.setThemeColor(1, 1);
    ThemeShimmer::refresh(theme);
    auto* animation = button.findChild<QVariantAnimation*>(QStringLiteral("qtoxThemeShimmerAnimation"));
    QVERIFY(animation);
    button.setEnabled(false);
    QEnterEvent enter(QPointF(10, 10), QPointF(10, 10), QPointF(30, 30));
    QCoreApplication::sendEvent(&button, &enter);
    QCOMPARE(animation->state(), QAbstractAnimation::Stopped);
}

void TestStyle::primaryButtonUsesThemeAccent()
{
    Style style;
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme, theme);
        QPushButton button;
        button.resize(180, 40);
        button.setStyleSheet(style.themeControlStyleSheet(QStringLiteral("primaryButton")));
        button.show();
        QCoreApplication::processEvents();
        const QColor enabled = button.grab().toImage().pixelColor(90, 20);
        if (style.themeControlStyleSheet(QStringLiteral("primaryButton")).contains(QStringLiteral("qlineargradient"))) {
            const QImage pixels = button.grab().toImage();
            QVERIFY(pixels.pixelColor(35, 10) != pixels.pixelColor(145, 10));
        } else {
            QCOMPARE(enabled, style.controlAccent(Style::ColorPalette::TransferGood));
        }
        button.setEnabled(false);
        QCoreApplication::processEvents();
        QVERIFY(button.grab().toImage().pixelColor(90, 20) != enabled);
    }
}

void TestStyle::comboPopupsFitRowsAndKeepRoundedWindows()
{
    Style style;
    ComboPopupDownFilter positioning;
    qApp->installEventFilter(&positioning);
    const int previous = Style::getUiScale();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme, theme);
        for (int scale : {1, 6}) {
            style.setUiScale(scale);
            for (int count : {1, 3, 4, 5, 12}) {
                QComboBox combo;
                combo.setMaxVisibleItems(6);
                combo.resize(qRound(300 * Style::uiScaleFactor()), qRound(32 * Style::uiScaleFactor()));
                combo.setFont(Style::getFont(Style::Font::Medium));
                for (int i = 0; i < count; ++i) combo.addItem(QStringLiteral("Choice %1").arg(i));
                combo.setItemData(count - 1, QSize(140, qRound(35 * Style::uiScaleFactor())), Qt::SizeHintRole);
                ComboPopupLayout::apply(&combo, style);
                ComboPopupLayout::apply(&combo, style);
                combo.show();
                combo.showPopup();
                const QRect firstGeometry = combo.view()->window()->geometry();
                QTest::qWait(20);
                auto* view = combo.view();
                auto* popup = view->window();
                QCOMPARE(popup->geometry(), firstGeometry);
                QVERIFY(popup->isVisible());
                QVERIFY(!popup->mask().isEmpty());
                const auto pixels = popup->grab().toImage();
                QCOMPARE(pixels.pixelColor(0, 0).alpha(), 0);
                QCOMPARE(pixels.pixelColor(pixels.width()/2, pixels.height()/2).alpha(), 255);
                QCOMPARE(combo.findChildren<QObject*>("comboPopupLayout", Qt::FindDirectChildrenOnly).size(), 1);
                QCOMPARE(view->verticalScrollMode(), QAbstractItemView::ScrollPerPixel);
                if (count <= combo.maxVisibleItems()) QCOMPARE(view->verticalScrollBar()->maximum(), 0);
                view->scrollToBottom();
                QCoreApplication::processEvents();
                const QRect last = view->visualRect(combo.model()->index(count - 1, 0));
                const int blank = view->viewport()->height() - last.bottom() - 1;
                QVERIFY2(blank >= 0 && blank <= 1, qPrintable(QString("theme=%1 scale=%2 count=%3 bottom blank=%4").arg(theme).arg(scale).arg(count).arg(blank)));
                const int target = count > 1 ? 1 : 0;
                const QModelIndex index = combo.model()->index(target, 0);
                view->scrollTo(index);
                QCoreApplication::processEvents();
                QSignalSpy activated(&combo, &QComboBox::activated);
                QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, view->visualRect(index).center());
                QTRY_COMPARE(combo.currentIndex(), target);
                QCOMPARE(activated.count(), 1);
                QVERIFY(!popup->isVisible());
            }
        }
    }
    style.setUiScale(previous);
}

void TestStyle::loginDropdownAndSidebarBoundaryFollowEveryTheme()
{
    QTemporaryDir data;
    QVERIFY(data.isValid());
    Paths paths(Paths::Portable::Portable);
    paths.setPortablePath(data.path());
    Style style;
    const int previous = Style::getUiScale();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        for (int scale : {1, 6}) {
            style.setUiScale(scale);
            LoginScreen login(paths, style, theme);
            auto* combo = login.findChild<QComboBox*>("loginUsernames");
            QVERIFY(combo);
            combo->addItems({QStringLiteral("profile-one"), QStringLiteral("profile-two")});
            combo->setEnabled(true);
            auto* stack = login.findChild<QStackedWidget*>("formStack");
            QVERIFY(stack);
            stack->setCurrentIndex(0);
            login.show();
            QCoreApplication::processEvents();
            auto* arrow = combo->findChild<QToolButton*>("comboArrowButton");
            QVERIFY(arrow && arrow->isVisible());
            QVERIFY(combo->rect().contains(arrow->geometry()));
            const QImage icon = arrow->icon().pixmap(arrow->iconSize()).toImage();
            int visible = 0;
            const QColor ink = style.getColor(Style::ColorPalette::MainText);
            for (int y = 0; y < icon.height(); ++y)
                for (int x = 0; x < icon.width(); ++x)
                    if (icon.pixelColor(x, y).alpha() == 255) {
                        QCOMPARE(icon.pixelColor(x, y).rgb(), ink.rgb());
                        ++visible;
                    }
            QVERIFY(visible > 2);
            const auto text = combo->currentText();
            QTest::mouseClick(arrow, Qt::LeftButton);
            QTRY_VERIFY(combo->view()->isVisible());
            combo->hidePopup();
            QCOMPARE(combo->currentText(), text);
            QSplitter splitter;
            splitter.addWidget(new QWidget);
            splitter.addWidget(new QWidget);
            splitter.setHandleWidth(6);
            splitter.resize(420, 240);
            splitter.show();
            EdgeAlignedSeparator::applySidebarBoundary(&splitter, style);
            EdgeAlignedSeparator::applySidebarBoundary(&splitter, style);
            QCoreApplication::processEvents();
            auto* handle = splitter.handle(1);
            handle->setStyleSheet(QStringLiteral("QSplitterHandle { background: #804060; }"));
            auto* line = handle->findChild<QFrame*>("sidebarBoundary");
            QVERIFY(line && line->isVisible());
            QCOMPARE(handle->findChildren<QFrame*>("sidebarBoundary").size(), 1);
            QCOMPARE(line->width(), 1);
            QCOMPARE(line->height(), handle->height());
            QVERIFY(line->testAttribute(Qt::WA_TransparentForMouseEvents));
            const QImage boundary = handle->grab().toImage();
            const int middle = boundary.height() / 2;
            const QColor edge = boundary.pixelColor(0, middle);
            const QColor beside = boundary.pixelColor(boundary.width() - 1, middle);
            QCOMPARE(edge, style.getColor(Style::ColorPalette::CardBorder));
            QVERIFY(edge != beside);
            QWidget rail;
            rail.setObjectName(QStringLiteral("navRail"));
            rail.setStyleSheet(style.getStylesheet(QStringLiteral("navRail/navRail.qss"), theme));
            rail.resize(70,220);
            QFrame divider(&rail);
            divider.setObjectName(QStringLiteral("navRailSeparator"));
            divider.setGeometry(8,100,50,1);
            rail.show();
            QCoreApplication::processEvents();
            const QColor railLine=divider.grab().toImage().pixelColor(20,0);
            const QColor navigation=style.getColor(Style::ColorPalette::ThemeDark);
            const auto distance=[](const QColor& a,const QColor& b) {
                return qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());
            };
            QVERIFY(distance(railLine,navigation)<distance(style.getAccentColor(),navigation));
            QCOMPARE(divider.height(),1);
            splitter.resize(500, 310);
            QCoreApplication::processEvents();
            QCOMPARE(line->height(), handle->height());
        }
    }
    style.setUiScale(previous);
}

void TestStyle::settingsTabsMatchCardEdgesAcrossResizeAndScale()
{
    Style style;
    const int previous = Style::getUiScale();
    SettingsTabWidget tabs;
    tabs.setStyleSheet("QTabWidget::pane { border: none; } QTabBar::tab { padding: 6px 10px; margin: 0; } QScrollBar:vertical { width: 4px; }");
    QVector<QGroupBox*> cards;
    for (int i = 0; i < 6; ++i) {
        auto* page = new QWidget;
        auto* outer = new QVBoxLayout(page);
        outer->setContentsMargins(i + 4, 6, i + 7, 6);
        auto* scroll = new VerticalOnlyScroller(page);
        scroll->setWidgetResizable(true);
        outer->addWidget(scroll);
        auto* content = new QWidget;
        auto* column = new QVBoxLayout(content);
        column->setContentsMargins(9, 9, 6, 9);
        auto* card = new QGroupBox("Card");
        card->setMinimumHeight(i % 2 ? 800 : 60);
        column->addWidget(card);
        column->addStretch();
        cards.append(card);
        scroll->setWidget(content);
        tabs.addTab(page, QStringLiteral("Page %1").arg(i));
    }
    tabs.show();
    for (int scale : {1, 4, 6, 1}) {
        style.setUiScale(scale);
        Style::scaleUiTree(&tabs);
        for (int width : {1000, 640, 420, 1000}) {
            tabs.resize(width, 360);
            int commonLeft = -1, commonRight = -1;
            for (int page = 0; page < tabs.count(); ++page) {
                tabs.setCurrentIndex(page);
                QTest::qWait(10);
                auto* bar = tabs.tabBar();
                auto* card = cards[page];
                const int left = card->mapTo(&tabs, QPoint()).x();
                const int right = left + card->width();
                QCOMPARE(bar->x(), left);
                QCOMPARE(bar->x() + bar->width(), right);
                if (commonLeft >= 0) { QCOMPARE(left, commonLeft); QCOMPARE(right, commonRight); }
                commonLeft = left;
                commonRight = right;
                if (width == 1000) {
                    QVERIFY(qAbs(bar->tabRect(0).width() - bar->tabRect(5).width()) <= 1);
                    QCOMPARE(bar->tabRect(5).right() + 1, bar->width());
                }
            }
        }
    }
    style.setUiScale(previous);
}

void TestStyle::disclosureIconsStayReadableAcrossThemes()
{
    Style style;
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme, theme);
        const QColor handle = style.expandHandleColor();
        const auto luminance = [](const QColor& c) {
            const auto linear = [](qreal x) { return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4); };
            return 0.2126 * linear(c.redF()) + 0.7152 * linear(c.greenF()) + 0.0722 * linear(c.blueF());
        };
        for (auto role : {Style::ColorPalette::GroundBase, Style::ColorPalette::CardBackground}) {
            const qreal a = luminance(handle), b = luminance(style.getColor(role));
            QVERIFY2((qMax(a, b) + 0.05) / (qMin(a, b) + 0.05) >= 3.0,
                     qPrintable(Style::getThemeColorNames().at(theme)));
        }
        const QImage nav = style.disclosureIcon(false, 32, 1, false, true).pixmap(32, 32).toImage();
        QPushButton composer;
        style.applyComposerExpandButton(&composer, false);
        const QImage input = composer.icon().pixmap(composer.iconSize()).toImage();
        for (const QImage& image : {nav, input}) {
            int solid = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x) {
                    const QColor pixel = image.pixelColor(x, y);
                    if (pixel.alpha() == 255) { QCOMPARE(pixel.rgb(), handle.rgb()); ++solid; }
                }
            QVERIFY(solid > 0);
            QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
        }
        const QColor expected = style.getColor(Style::ColorPalette::MainText);
        for (bool filled : {false, true}) {
            const QImage collapsed = style.disclosureIcon(false, 32, 1, filled).pixmap(32, 32).toImage();
            const QImage expanded = style.disclosureIcon(true, 32, 1, filled).pixmap(32, 32).toImage();
            QVERIFY(collapsed != expanded);
            int opaque = 0;
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x) {
                    const QColor pixel = collapsed.pixelColor(x, y);
                    if (pixel.alpha() == 255) { QCOMPARE(pixel.rgb(), expected.rgb()); ++opaque; }
                }
            QVERIFY(opaque > 10);
            QCOMPARE(collapsed.pixelColor(0, 0).alpha(), 0);
            QCOMPARE(collapsed.pixelColor(14, 16).alpha() > 0, filled);
        }
    }
}

void TestStyle::tintedLightLoginsUseMatchingSurfacesAndControls()
{
    QTemporaryDir data;
    Paths paths(Paths::Portable::Portable);
    paths.setPortablePath(data.path());
    Style style;
    const int previous = Style::getUiScale();
    for (int theme : {2, 3, 5, 9, 18, 19}) {
        style.setThemeColor(theme, theme);
        const auto& colors = *style.controlThemeColors();
        for (int scale : {1, 6, 1}) {
            style.setUiScale(scale);
            LoginScreen login(paths, style, theme);
            login.show();
            QCoreApplication::processEvents();
            QVERIFY(style.isTintedTheme());
            QCOMPARE(style.getColor(Style::ColorPalette::GroundBase), colors.canvas);
            QCOMPARE(style.getColor(Style::ColorPalette::CardBackground), colors.surface);
            QCOMPARE(style.getColor(Style::ColorPalette::Action), colors.accent);
            QCOMPARE(style.getButtonHighlight(), colors.accent);
            auto* left = login.findChild<QWidget*>("leftPanel");
            auto* right = login.findChild<QWidget*>("rightPanel");
            auto* input = login.findChild<QLineEdit*>("newUsername");
            QVERIFY(left && right && input);
            if (theme == 2 || theme == 3 || theme == 5 || theme == 9 || theme == 18 || theme == 19) {
                const QImage pixels = left->grab().toImage();
                QVERIFY(pixels.pixelColor(3, 3) != pixels.pixelColor(3, pixels.height() - 4));
            } else {
                QCOMPARE(left->grab().toImage().pixelColor(3, 3), colors.navigation);
            }
            if ((theme == 2 || theme == 3 || theme == 5 || theme == 9 || theme == 18 || theme == 19) && qEnvironmentVariableIsSet("QTOX_LOTUS_CAPTURE_DIR")) {
                const QString capture = qEnvironmentVariable("QTOX_LOTUS_CAPTURE_DIR");
                QDir().mkpath(capture);
                QVERIFY(login.grab().save(capture + QStringLiteral("/light-%1-login-%2.png").arg(theme).arg(scale)));
            }
            QCOMPARE(right->grab().toImage().pixelColor(3, 3), colors.canvas);
            QCOMPARE(input->palette().color(QPalette::Base), colors.input);
            for (auto* toggle : login.findChildren<ToggleSwitch*>()) {
                toggle->setChecked(true);
                const QImage pixels = toggle->grab().toImage();
                int purple = 0;
                for (int y = 0; y < pixels.height(); ++y)
                    for (int x = 0; x < pixels.width(); ++x)
                        purple += pixels.pixelColor(x, y).rgb() == colors.accent.rgb();
                QVERIFY(purple > 10);
            }
            const auto capture = qEnvironmentVariable("QTOX_TINTED_THEME_CAPTURE_DIR");
            if (!capture.isEmpty()) {
                QDir().mkpath(capture);
                QVERIFY(login.grab().save(capture + QStringLiteral("/theme-%1-login-%2.png").arg(theme).arg(scale)));
            }
        }
    }
    style.setUiScale(previous);
}

void TestStyle::darkLoginAndControlsUseMutedBlue()
{
    QTemporaryDir data;
    QVERIFY(data.isValid());
    Paths paths(Paths::Portable::Portable);
    paths.setPortablePath(data.path());
    Style style;
    const int previous = Style::getUiScale();
    const auto& colors = Style::darkThemeColors();
    for (int level : {1, 6, 1}) {
        style.setUiScale(level);
        LoginScreen login(paths, style, 1);
        login.show();
        QCoreApplication::processEvents();
        QVERIFY(style.isDarkTheme());
        auto* left = login.findChild<QWidget*>("leftPanel");
        auto* action = login.findChild<QPushButton*>("loginButton");
        QVERIFY(left && action);
        const QImage leftPixels = left->grab().toImage();
        QVERIFY(!Style::isLightColor(leftPixels.pixelColor(3, 3)));
        QVERIFY(leftPixels.pixelColor(3, 3) != leftPixels.pixelColor(leftPixels.width() - 4, leftPixels.height() - 4));
        QVERIFY(action->styleSheet().contains(QStringLiteral("#0752ac"), Qt::CaseInsensitive));
        for (auto* toggle : login.findChildren<ToggleSwitch*>()) {
            toggle->setChecked(true);
            QCoreApplication::processEvents();
            const QImage pixels = toggle->grab().toImage();
            int bluePixels = 0;
            for (int y = 0; y < pixels.height(); ++y)
                for (int x = 0; x < pixels.width(); ++x)
                    bluePixels += pixels.pixelColor(x, y).blue() > pixels.pixelColor(x, y).red() + 15
                        && pixels.pixelColor(x, y).lightness() < 125;
            QVERIFY2(bluePixels > 10, "Dark login toggle must use the shared deep blue surface");
        }
        const QString capture = qEnvironmentVariable("QTOX_DARK_THEME_CAPTURE_DIR");
        if (!capture.isEmpty()) {
            QDir().mkpath(capture);
            QVERIFY(login.grab().save(capture + QStringLiteral("/dark-login-%1.png").arg(level)));
        }
    }
    style.setUiScale(previous);
}

void TestStyle::defaultThemeLoginAndSurfacesStayCoherent()
{
    QTemporaryDir data;
    QVERIFY(data.isValid());
    Paths paths(Paths::Portable::Portable);
    paths.setPortablePath(data.path());
    Style style;
    const int previous = Style::getUiScale();
    const auto& colors = Style::defaultThemeColors();
    QCOMPARE(colors.accent, QColor("#006B7A"));
    style.setThemeColor(0, 0);
    QCOMPARE(style.getColor(Style::ColorPalette::TransferGood), QColor("#247A50"));
    QCOMPARE(style.controlAccent(Style::ColorPalette::TransferGood), colors.accent);
    for (int level : {1, 6, 1}) {
        style.setUiScale(level);
        LoginScreen login(paths, style, 0);
        login.show();
        QCoreApplication::processEvents();
        QVERIFY(style.isDefaultTheme());
        QCOMPARE(style.getColor(Style::ColorPalette::GroundBase), colors.canvas);
        QCOMPARE(style.getColor(Style::ColorPalette::Action), colors.accent);
        QCOMPARE(style.getColor(Style::ColorPalette::ChatBubbleIncoming), colors.incoming);
        QCOMPARE(style.getColor(Style::ColorPalette::ChatBubbleOutgoing), colors.outgoing);
        auto* left = login.findChild<QWidget*>("leftPanel");
        auto* right = login.findChild<QWidget*>("rightPanel");
        auto* logo = login.findChild<QLabel*>("logoLabel");
        QVERIFY(left && right && logo);
        QCOMPARE(left->grab().toImage().pixelColor(3, 3), colors.navigation);
        QCOMPARE(right->grab().toImage().pixelColor(3, 3), colors.canvas);
        const QImage image = logo->pixmap().toImage();
        bool whiteLogo = false;
        for (int y = 0; y < image.height() && !whiteLogo; ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y).alpha() == 255) {
                    QCOMPARE(image.pixelColor(x, y), colors.navigationText);
                    whiteLogo = true;
                    break;
                }
        QVERIFY(whiteLogo);
        const QString capture = qEnvironmentVariable("QTOX_DEFAULT_THEME_CAPTURE_DIR");
        if (!capture.isEmpty()) {
            QDir().mkpath(capture);
            QVERIFY(login.grab().save(capture + QStringLiteral("/login-%1.png").arg(level)));
            auto* tab = login.findChild<QPushButton*>("tabLogin");
            QVERIFY(tab);
            tab->click();
            QCoreApplication::processEvents();
            QVERIFY(login.grab().save(capture + QStringLiteral("/login-form-%1.png").arg(level)));
        }
    }
    style.setUiScale(previous);
}

void TestStyle::unmodifiedThemesAndDarkBubblesKeepOriginalPalettes()
{
    QJsonObject snapshot;
    Style style;
    for (int theme = 1; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(0, 0);
        style.setThemeColor(theme, theme);
        QCOMPARE(style.themeControlStyleSheet(QStringLiteral("settings")).isEmpty(), false);
        QJsonObject colors;
        for (int role = 0; role <= static_cast<int>(Style::ColorPalette::HighlightActive); ++role)
            colors.insert(QString::number(role), style.getColor(static_cast<Style::ColorPalette>(role)).name(QColor::HexArgb));
        snapshot.insert(QString::number(theme), colors);
    }
    style.setThemeColor(0, 0);
    if (qEnvironmentVariableIsSet("QTOX_CAPTURE_THEME_PALETTES")) {
        QFile output(qEnvironmentVariable("QTOX_CAPTURE_THEME_PALETTES"));
        QVERIFY(output.open(QIODevice::WriteOnly));
        output.write(QJsonDocument(snapshot).toJson());
        return;
    }
    QVERIFY(!snapshot.take(QStringLiteral("7")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("8")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("9")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("10")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("11")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("12")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("13")).toObject().isEmpty());
    QVERIFY(!snapshot.contains(QStringLiteral("14")));
    QVERIFY(!snapshot.take(QStringLiteral("15")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("16")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("17")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("18")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("19")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("20")).toObject().isEmpty());
    QVERIFY(!snapshot.take(QStringLiteral("21")).toObject().isEmpty());
    QFile reference(QFINDTESTDATA("preserved-theme-palettes.json"));
    QVERIFY(reference.open(QIODevice::ReadOnly));
    QJsonObject baseline = QJsonDocument::fromJson(reference.readAll()).object();
    const auto darkBefore = baseline.take("1").toObject();
    const auto darkAfter = snapshot.take("1").toObject();
    for (auto role : {Style::ColorPalette::ChatBubbleIncoming, Style::ColorPalette::ChatBubbleOutgoing,
                     Style::ColorPalette::ChatBubbleIncomingText, Style::ColorPalette::ChatBubbleOutgoingText,
                     Style::ColorPalette::TransferGood, Style::ColorPalette::TransferBad,
                     Style::ColorPalette::TransferWait, Style::ColorPalette::TransferMiddle}) {
        const auto key = QString::number(static_cast<int>(role));
        QCOMPARE(darkAfter.value(key), darkBefore.value(key));
    }
    QFile darkReference(QFINDTESTDATA("preserved-dark-theme-palette.json"));
    QVERIFY(darkReference.open(QIODevice::ReadOnly));
    QCOMPARE(darkAfter, QJsonDocument::fromJson(darkReference.readAll()).object());
    const auto lavenderBefore = baseline.take("2").toObject();
    const auto lavenderAfter = snapshot.take("2").toObject();
    for (auto role : {Style::ColorPalette::ChatBubbleIncoming, Style::ColorPalette::ChatBubbleOutgoing,
                     Style::ColorPalette::ChatBubbleIncomingText, Style::ColorPalette::ChatBubbleOutgoingText,
                     Style::ColorPalette::TransferGood, Style::ColorPalette::TransferBad,
                     Style::ColorPalette::TransferWait, Style::ColorPalette::TransferMiddle}) {
        const auto key = QString::number(static_cast<int>(role));
        QCOMPARE(lavenderAfter.value(key), lavenderBefore.value(key));
    }
    QFile lavenderReference(QFINDTESTDATA("preserved-lavender-theme-palette.json"));
    QVERIFY(lavenderReference.open(QIODevice::ReadOnly));
    QCOMPARE(lavenderAfter, QJsonDocument::fromJson(lavenderReference.readAll()).object());
    const auto roseBefore = baseline.take("3").toObject();
    const auto roseAfter = snapshot.take("3").toObject();
    for (auto role : {Style::ColorPalette::ChatBubbleIncoming, Style::ColorPalette::ChatBubbleOutgoing,
                     Style::ColorPalette::ChatBubbleIncomingText, Style::ColorPalette::ChatBubbleOutgoingText,
                     Style::ColorPalette::TransferGood, Style::ColorPalette::TransferBad,
                     Style::ColorPalette::TransferWait, Style::ColorPalette::TransferMiddle}) {
        const auto key = QString::number(static_cast<int>(role));
        QCOMPARE(roseAfter.value(key), roseBefore.value(key));
    }
    QFile roseReference(QFINDTESTDATA("preserved-rose-theme-palette.json"));
    QVERIFY(roseReference.open(QIODevice::ReadOnly));
    QCOMPARE(roseAfter, QJsonDocument::fromJson(roseReference.readAll()).object());
    for (const QString& theme : {QStringLiteral("5")}) {
        const auto before = baseline.take(theme).toObject();
        const auto after = snapshot.take(theme).toObject();
        for (auto role : {Style::ColorPalette::ChatBubbleIncoming, Style::ColorPalette::ChatBubbleOutgoing,
                         Style::ColorPalette::ChatBubbleIncomingText, Style::ColorPalette::ChatBubbleOutgoingText,
                         Style::ColorPalette::TransferGood, Style::ColorPalette::TransferBad,
                         Style::ColorPalette::TransferWait, Style::ColorPalette::TransferMiddle}) {
            const auto key = QString::number(static_cast<int>(role));
            QCOMPARE(after.value(key), before.value(key));
        }
    }
    QCOMPARE(snapshot, baseline);
    style.setThemeColor(1, 1);
    const auto& c = Style::darkThemeColors();
    QCOMPARE(style.getColor(Style::ColorPalette::Action), c.accent);
    QCOMPARE(style.getColor(Style::ColorPalette::CardBorder), c.border);
    QCOMPARE(style.accentOrOriginal(Style::ColorPalette::TransferGood), c.accent);
    QCOMPARE(style.controlAccent(Style::ColorPalette::TransferGood), c.accent);
    QVERIFY(style.spinBoxArrowStylesheet().contains(c.accent.name().mid(1)));
    for (const QString name : {QStringLiteral("chatForm/sendButton.svg"), QStringLiteral("ui/comboDownArrow.svg")}) {
        QFile icon(style.getImagePath(name, 1));
        QVERIFY(icon.open(QIODevice::ReadOnly));
        const auto svg = icon.readAll().toLower();
        QVERIFY(svg.contains(c.accent.name().toUtf8()));
        QVERIFY(!svg.contains("#3cc963"));
    }
    style.setThemeColor(0, 0);
    QCOMPARE(style.getColor(Style::ColorPalette::Action), Style::defaultThemeColors().accent);
}

void TestStyle::retainedThemeCatalogKeepsNamesAndColors()
{
    const QStringList expected{QStringLiteral("默认"), QStringLiteral("深色（Dark）"),
        QStringLiteral("薰衣草（Lavender）"), QStringLiteral("玫瑰粉（Rose Pink）"),
        QString(), QStringLiteral("奶茶棕（Mocha Brown）"),
        QString(), QStringLiteral("星夜青（Starry Cyan）"), QStringLiteral("幻夜紫（Phantom Violet）"), QStringLiteral("碧荷青（Jade Lotus）"), QStringLiteral("深海智蓝（Ocean Blue）"), QStringLiteral("曜金星环（Golden Orbit）"), QStringLiteral("紫月星眠（Moonlit Dream）"), QStringLiteral("鎏金墨曜（Gilded Onyx）"), QString(), QStringLiteral("赤曜脉冲（Crimson Pulse）"), QString(), QStringLiteral("暮墨柔紫（Dusky Mauve）"), QStringLiteral("苔青晨雾（Moss Mist）"), QStringLiteral("杏陶暖霞（Apricot Clay）"), QStringLiteral("琉璃幻光（Crystal Glass）"), QStringLiteral("幻域霓光（Neon Prism）"), QStringLiteral("蓝焰赤影（Azure Flame）"), QStringLiteral("星穹紫脉（Stellar Violet）"), QStringLiteral("幻紫流光（Violet Glow）"), QStringLiteral("曜黑橙锋（Obsidian Orange）"), QStringLiteral("琥珀鎏金（Amber Gold）")};
    QCOMPARE(Style::getThemeColorNames(), expected);
    QVERIFY(!Style::isThemeColorAvailable(6));
    QVERIFY(!Style::isThemeColorAvailable(14));
    QVERIFY(!Style::isThemeColorAvailable(16));
    Style retired;
    retired.setThemeColor(6, 6);
    QVERIFY(retired.isDefaultTheme());
    retired.setThemeColor(14, 14);
    QVERIFY(retired.isDefaultTheme());
    retired.setThemeColor(16, 16);
    QVERIFY(retired.isDefaultTheme());
    retired.setThemeColor(7, 7);
    QCOMPARE(retired.controlThemeColors(), &Style::starNightThemeColors());
    const QList<QColor> colors{QColor(), QColor(), QColor("#F3E8FF"), QColor("#FFE4E6"),
                              QColor(), QColor("#F5F0EB"), QColor(), QColor("#070B18"), QColor("#0B0817"), QColor("#D7E9C4"), QColor("#060E30"), QColor("#09090F"), QColor("#241E43"), QColor("#111212"), QColor(), QColor("#0D0A0D"), QColor(), QColor("#141218"), QColor("#F5F8EE"), QColor("#FFF8F5"), QColor("#E9ECFC"), QColor("#180E3A")};
    Style style;
    for (int index = 0; index < colors.size(); ++index) {
        style.setThemeColor(index, index);
        QCOMPARE(style.getCurrentThemeColor(), colors[index]);
    }
    style.setThemeColor(0, 0);
}

void TestStyle::roundedInputsKeepCornersAcrossScaleAndResize()
{
    Style style;
    QWidget host;
    host.setStyleSheet(QStringLiteral("QWidget#inputTestHost { background: #ff00ff; }"));
    host.setObjectName(QStringLiteral("inputTestHost"));
    host.resize(660, 240);
    QWidget input(&host);
    input.move(12, 12);
    input.resize(300, 44);
    host.show();
    input.show();
    for (int level : {0, 4, 6, 0, 6}) {
        style.setUiScale(level);
        RoundedInputSurface::apply(&input, QColor("#202020"), QColor("#808080"));
        for (int height : {44, 88, 120, 44}) {
            input.resize(300, height);
            QCoreApplication::processEvents();
            const QImage image = host.grab().toImage();
            QCOMPARE(image.pixelColor(12, 12), QColor("#ff00ff"));
            QCOMPARE(image.pixelColor(311, 12), QColor("#ff00ff"));
            QCOMPARE(image.pixelColor(12, 11 + height), QColor("#ff00ff"));
            QCOMPARE(image.pixelColor(311, 11 + height), QColor("#ff00ff"));
            QCOMPARE(image.pixelColor(162, 12 + height / 2), QColor("#202020"));
        }

        const QSize size = host.size();
        Style::scaleUiTree(&host);
        QCoreApplication::processEvents();
        const QImage image = host.grab().toImage();
        QCOMPARE(image.pixelColor(input.x(), input.y()), QColor("#ff00ff"));
        QCOMPARE(host.size(), size);
        input.resize(300, 44);
    }
    style.setUiScale(0);
}

void TestStyle::previewCardsKeepDistinctOpaqueBackgrounds()
{
    Style style;
    const int previous = Style::getUiScale();
    QWidget host;
    host.setStyleSheet(QStringLiteral("QWidget { background: transparent; }"));
    RoundedFrame card(&host);
    auto* layout = new QHBoxLayout(&card);
    layout->setContentsMargins(10, 4, 6, 4);
    auto* label = new QLabel("Reply preview", &card);
    auto* cancel = new QPushButton(QStringLiteral("\u2715"), &card);
    cancel->setProperty("qtoxManagedGeometryStyle", true);
    layout->addWidget(label, 1);
    layout->addWidget(cancel);
    QSignalSpy clicked(cancel, &QPushButton::clicked);
    host.resize(700, 220);
    host.show();
    for (int level : {0, 3, 6}) {
        style.setUiScale(level);
        const qreal scale = Style::uiScaleFactor();
        card.setFixedSize(qRound(310 * scale), qRound(40 * scale));
        cancel->setFixedSize(qRound(22 * scale), qRound(22 * scale));
        for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
            if (!Style::isThemeColorAvailable(theme)) continue;
            style.setThemeColor(theme, theme);
            style.applyPreviewCardTheme(&card);
            GlassMaterial::apply(&card, style);
            card.show();
            QCoreApplication::processEvents();
            const auto image = card.grab().toImage();
            const QColor background = image.pixelColor(image.width() / 2, image.height() / 2);
            QCOMPARE(background.alpha(), 255);
            QVERIFY2(Style::contrastRatio(background, style.getColor(Style::ColorPalette::GroundBase)) >= 1.12,
                     qPrintable(QStringLiteral("Preview blends into theme %1").arg(theme)));
            QVERIFY(Style::contrastRatio(background, label->palette().color(QPalette::WindowText)) >= 4.5);
            const auto labelImage = label->grab().toImage();
            QCOMPARE(labelImage.pixelColor(labelImage.width() - 2, labelImage.height() / 2).alpha(), 0);
            QVERIFY(card.rect().contains(cancel->geometry()));
            QVERIFY(!card.findChild<QObject*>(QStringLiteral("qtoxGlassContentInsets")));
            const int before = clicked.count();
            QTest::mouseClick(cancel, Qt::LeftButton);
            QCOMPARE(clicked.count(), before + 1);
            card.hide();
        }
    }
    style.setUiScale(previous);
}

void TestStyle::menuButtonIndicatorsStayCenteredAndClearOfText()
{
    Style style;
    const int previous = Style::getUiScale();
    for (const auto& native : QStyleFactory::keys()) {
        QWidget host;
        std::unique_ptr<QStyle> nativeStyle(QStyleFactory::create(native));
        QVERIFY(nativeStyle);
        host.setStyle(nativeStyle.get());
        host.resize(900, 260);
        QPushButton button("Add shared folders...", &host);
        QMenu menu(&button);
        menu.addAction("Add folder");
        button.setMenu(&menu);
        host.show();
        for (bool managed : {false, true}) {
            if (managed) style.applyCapsuleButton(&button);
            else style.ensureButtonShape(&button);
            for (int level : {0, 3, 6}) {
                style.setUiScale(level);
                const qreal scale = Style::uiScaleFactor();
                for (int theme : {0, 1, 2, 7}) {
                    style.setThemeColor(theme, theme);
                    style.themeReload();
                    button.setLayoutDirection(Qt::LeftToRight);
                    button.adjustSize();
                    QCoreApplication::processEvents();
                    const auto image = button.grab().toImage();
                    const qreal dpr = image.devicePixelRatio();
                    const int padding = qRound(12 * scale);
                    const int side = qRound(12 * scale);
                    const int x = button.width() - padding - side - 2;
                    const QRect area(qRound(x * dpr), qRound(4 * scale * dpr),
                                     qRound((side + 4) * dpr), qRound((button.height() - 8 * scale) * dpr));
                    const QColor base = managed ? style.accentOrOriginal(Style::ColorPalette::TransferGood)
                                                : style.getColor(Style::ColorPalette::GroundBase);
                    const QColor arrow = Style::isLightColor(base) ? QColor("#1c1c1c") : QColor("#c3c3c3");
                    QRect ink;
                    for (int y = area.top(); y <= area.bottom(); ++y)
                        for (int px = area.left(); px <= area.right(); ++px) {
                            const QColor actual = image.pixelColor(px, y);
                            if (qAbs(actual.red() - arrow.red()) < 24 && qAbs(actual.green() - arrow.green()) < 24
                                && qAbs(actual.blue() - arrow.blue()) < 24)
                                ink |= QRect(px, y, 1, 1);
                        }
                    QVERIFY2(!ink.isEmpty(), qPrintable(native + QStringLiteral(" menu arrow is missing")));
                    QVERIFY2(qAbs(ink.center().y() - image.height() / 2.0) <= 2 * scale * dpr,
                             "Menu arrow slipped below the button center");
                    QVERIFY2(ink.height() <= 8 * scale * dpr, "Menu text overlaps the arrow reserve");
                    QVERIFY(button.width() >= button.fontMetrics().horizontalAdvance(button.text()) + qRound(42 * scale));
                }
            }
        }
    }
    style.setUiScale(previous);
}

void TestStyle::chatBackgroundGalleryActionsFollowUiScale()
{
    Style style;
    const int previous = Style::getUiScale();
    ChatBackgroundSelector selector(style);
    selector.resize(900, 600);
    selector.show();
    for (const int level : {0, 3, 6, 0}) {
        style.setUiScale(level);
        Style::scaleUiTree(&selector);
        style.themeReload();
        QCoreApplication::processEvents();
        const auto buttons = selector.findChildren<QPushButton*>();
        QVERIFY(!buttons.isEmpty());
        const auto previews = selector.findChildren<QPushButton*>(QString(), Qt::FindChildrenRecursively);
        const auto firstPreview = std::find_if(previews.cbegin(), previews.cend(), [](const QPushButton* button) {
            return button->property("backgroundPreview").toBool()
                && !button->property("backgroundAction").toBool();
        });
        QVERIFY(firstPreview != previews.cend());
        const QSize expectedSize = (*firstPreview)->size();
        for (auto* button : buttons) {
            if (!button->property("backgroundPreview").toBool()) continue;
            QCOMPARE(button->size(), expectedSize);
        }
    }
    style.setUiScale(previous);
}

void TestStyle::neonSwitchesShareButtonGradient()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setThemeColor(21,21); style.applyTheme(); QCoreApplication::processEvents();
    const auto& colors = Style::neonPrismThemeColors();
    for (int level : {1,3,6}) {
        style.setUiScale(level); QCoreApplication::processEvents();
        ToggleSwitch toggle;
        toggle.setChecked(true); toggle.resize(toggle.sizeHint()); toggle.show();
        QCoreApplication::processEvents();
        QCOMPARE(toggle.palette().color(QPalette::Highlight), colors.accent);
        const auto brush = Style::toggleTrackBrush(QRectF(0,0,30,18), colors.surface, colors.accent, true, true);
        QVERIFY(brush.gradient());
        const auto stops = brush.gradient()->stops();
        QCOMPARE(stops.size(), 3);
        QCOMPARE(stops.first().second, QColor("#53E4ED"));
        QCOMPARE(stops.last().second, QColor("#78ACF2"));
        const auto buttons = style.actionSurfaceStyleSheet(QStringLiteral("QPushButton"));
        for (const auto& stop : stops) QVERIFY(buttons.contains(stop.second.name(), Qt::CaseInsensitive));
        const qreal scale = Style::uiScaleFactor();
        const auto pixels = toggle.grab().toImage();
        const int x = qRound((toggle.width()-34*scale+6*scale)*pixels.devicePixelRatio());
        const int y = qRound(toggle.height()/2.0*pixels.devicePixelRatio());
        const auto track = pixels.pixelColor(x,y);
        QVERIFY2(track.blue()>180 && track.green()>150 && track.red()<170, "开启轨道必须显示青蓝渐变，不能回退绿色");
        QVERIFY(!Style::toggleTrackBrush(QRectF(0,0,30,18),colors.surface,colors.accent,false,true).gradient());
        QVERIFY(!Style::toggleTrackBrush(QRectF(0,0,30,18),colors.surface,colors.accent,true,false).gradient());
    }
    style.setUiScale(previous); style.setThemeColor(0,0); style.applyTheme(); QCoreApplication::processEvents();
}

void TestStyle::relayNodeListScalesWithoutLosingState()
{
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(1);
    const QJsonArray nodes{QJsonObject{{"maintainer", "Relay example"}, {"location", "US"},
        {"tcp_ports", QJsonArray{443,33445}}, {"status_tcp", true}, {"version", "0.2.23"}}};
    RelayNodeDialog page(nodes, style, settings);
    page.resize(900,600); static_cast<QWidget&>(page).show();
    auto* tree = page.findChild<QTreeWidget*>(); QVERIFY(tree);
    auto* back = page.findChild<QPushButton*>(); QVERIFY(back);
    QCOMPARE(tree->topLevelItemCount(), 1);
    auto* group = tree->topLevelItem(0); QCOMPARE(group->childCount(), 1);
    auto* node = group->child(0); group->setExpanded(true); tree->setCurrentItem(node);
    int originalHeight = 0;
    for (int level : {1,3,6,1}) {
        style.setUiScale(level); style.applyTheme();
        QTRY_COMPARE(tree->iconSize(), QSize(qRound(14*Style::uiScaleFactor()), qRound(14*Style::uiScaleFactor())));
        const int pixels = Style::getFont(Style::Font::Medium).pixelSize();
        QCOMPARE(tree->font().pixelSize(), pixels);
        QCOMPARE(tree->header()->font().pixelSize(), pixels);
        QCOMPARE(group->font(1).pixelSize(), pixels); QVERIFY(group->font(1).bold());
        QCOMPARE(node->font(1).pixelSize(), pixels);
        QCOMPARE(back->size(), QSize(qRound(22*Style::uiScaleFactor()),qRound(22*Style::uiScaleFactor())));
        QCoreApplication::processEvents();
        const int height = tree->visualItemRect(node).height();
        if(level==1) {if(originalHeight) QCOMPARE(height,originalHeight); else originalHeight=height;}
        else QVERIFY(height>originalHeight);
        QCOMPARE(node->text(1), QStringLiteral("Relay example"));
        QCOMPARE(node->data(0,Qt::UserRole).toInt(),0);
        QVERIFY(group->isExpanded()); QCOMPARE(tree->currentItem(),node);
    }
    page.hide(); style.setUiScale(6); style.applyTheme(); QCoreApplication::processEvents();
    static_cast<QWidget&>(page).show();
    QTRY_COMPARE(tree->font().pixelSize(), Style::getFont(Style::Font::Medium).pixelSize());
    style.setUiScale(previous); QCoreApplication::processEvents();
}

void TestStyle::switchesRefreshAcrossAllThemePages()
{
    Style style;
    QWidget page;
    ToggleSwitch shown(&page), hidden(&page);
    shown.setChecked(true); hidden.setChecked(true);
    shown.resize(90, 32); page.resize(200, 100); page.show(); hidden.hide();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme, theme); style.applyTheme();
        const auto expected = style.getColor(Style::ColorPalette::Action);
        QTRY_COMPARE(shown.palette().color(QPalette::Highlight), expected);
        QTRY_COMPARE(hidden.palette().color(QPalette::Highlight), expected);
        hidden.show(); QCoreApplication::processEvents();
        QCOMPARE(hidden.palette().color(QPalette::Highlight), expected); hidden.hide();
        ToggleSwitch created;
        created.setChecked(true); created.resize(90,32); created.show();
        QCoreApplication::processEvents();
        QCOMPARE(created.palette().color(QPalette::Highlight), expected);
        QSignalSpy spy(&shown, &QCheckBox::toggled);
        shown.setChecked(false); shown.setChecked(true); QCOMPARE(spy.count(), 2);
        const QColor custom("#9F52CB");
        QCOMPARE(Style::toggleColors(Qt::white, custom, true, true).track, custom);
        QCOMPARE(Style::toggleColors(Qt::white, custom, true, false).track, custom);
    }
    style.setThemeColor(0,0); style.applyTheme(); QCoreApplication::processEvents();
}

void TestStyle::switchesStayFlatAndCardBordersStayContinuous()
{
    Style style;
    for (int level : {0, 6}) {
        style.setUiScale(level);
        for (int theme : {0, 1, 2, 4}) {
            style.setThemeColor(theme, theme);
            for (bool checked : {false, true}) {
                ToggleSwitch toggle;
                toggle.setThemeColors(style.getColor(Style::ColorPalette::CardBackground),
                                      style.getColor(Style::ColorPalette::MainText),
                                      style.getColor(Style::ColorPalette::Action));
                toggle.setChecked(checked);
                toggle.resize(toggle.sizeHint());
                toggle.show();
                QCoreApplication::processEvents();
                const auto colors = Style::toggleColors(toggle.palette().color(QPalette::Window),
                                                       toggle.palette().color(QPalette::Highlight), checked, true);
                QCOMPARE(colors.border.alpha(), 0);
                QCOMPARE(colors.knobBorder.alpha(), 0);
                QCOMPARE(colors.knob, QColor(Qt::white));
                const QColor off = style.isDarkTheme() ? QColor("#59636F")
                    : style.isLavenderTheme() ? QColor("#B7ACBF")
                    : style.getCurrentThemeColor() == QColor("#FFE4E6") ? QColor("#C4ABB5")
                    : style.isTintedTheme() ? style.controlThemeColors()->border : QColor("#9CA3AF");
                const QColor on = style.controlThemeColors() ? style.controlThemeColors()->accent : QColor("#00AA46");
                QCOMPARE(colors.track, checked ? on : off);
                const QImage pixels = toggle.grab().toImage();
                QVERIFY(!pixels.isNull());
            }
            QGroupBox box("Card title");
            box.setStyleSheet(QStringLiteral("QGroupBox { border: 1px solid red; border-radius: 10px; background: white; } QGroupBox::title { color: black; }")
                              + Style::groupBoxGeometryStyleSheet());
            box.resize(340, 160);
            box.show();
            QCoreApplication::processEvents();
            const QImage card = box.grab().toImage();
            for (int x : {24, 40, 60, 90, 120, 180, 260}) {
                const QColor edge = card.pixelColor(x, 0);
                QVERIFY2(edge.red() > 200 && edge.green() < 80, "Group title interrupts the top border");
            }
        }
    }
    style.setUiScale(0);
}

void TestStyle::relayCardStaysCompactAndMemberMenuKeepsPrivateChat()
{
    Style style;
    style.setUiScale(1);
    QWidget host;
    Ui::AdvancedSettings ui;
    ui.setupUi(&host);
    host.resize(750, 650);
    host.show();
    QTest::qWait(30);
    host.resize(750, 1100);
    QTest::qWait(30);
    // 首次字体与样式完成布局后高度可微调；卡片不能吸收窗口变高带来的空白。
    QVERIFY(ui.relayGroup->height() <= ui.relayGroup->sizeHint().height());
    const auto menu = ContextMenu::peerMenu(QStringLiteral("成员"), false, true, false, false, false);
    bool privateChat = false;
    for (const auto& item : menu.items) {
        QVERIFY(item.action != ContextMenu::Action::CopyId);
        privateChat |= item.action == ContextMenu::Action::PrivateChat;
    }
    QVERIFY(privateChat);
}

void TestStyle::reusablePopupsFollowUiScale()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(0);
    QWidget host;
    QLabel tooltip(QStringLiteral("一个可以复用的悬停提示"), &host, Qt::ToolTip);
    style.applyThemeToToolTip(&tooltip);
    QMenu menu;
    menu.addAction(QStringLiteral("复制消息"));
    style.applyThemeToMenu(&menu);
    const int baseTipWidth = tooltip.width();
    const int baseMenuFont = menu.font().pixelSize();
    const int baseMenuHeight = menu.sizeHint().height();
    QMessageBox box(QMessageBox::Warning, QStringLiteral("提示"), QStringLiteral("麦克风不可用"));
    style.applyThemeToMessageBox(&box);
    for (const int level : {4, 0, 4, 0}) {
        style.setUiScale(level);
        QCoreApplication::processEvents();
        menu.show();
        QCoreApplication::processEvents();
        if (level == 4) {
            QVERIFY(tooltip.width() > baseTipWidth);
            QVERIFY(menu.font().pixelSize() > baseMenuFont);
            QVERIFY(menu.sizeHint().height() > baseMenuHeight);
        } else {
            QCOMPARE(tooltip.width(), baseTipWidth);
            QCOMPARE(menu.font().pixelSize(), baseMenuFont);
            QCOMPARE(menu.sizeHint().height(), baseMenuHeight);
        }
        QCOMPARE(tooltip.font().pixelSize(), qRound(12 * Style::uiScaleFactor()));
        QCOMPARE(box.font(), Style::getFont(Style::Font::Medium));
        menu.hide();
    }
    style.setUiScale(previous);
}

void TestStyle::progressOutlineTracksThemeWithoutResettingDownload()
{
    Style style;
    const int previousScale = Style::getUiScale();
    style.setUiScale(0);
    QWidget parent;
    parent.setStyleSheet("QWidget { background: #000000; } QProgressBar { border: none; min-height: 12px; max-height: 12px; }");
    auto* layout = new QVBoxLayout(&parent);
    QProgressBar bar;
    bar.setRange(0, 100);
    bar.setValue(37);
    bar.setMinimumWidth(260);
    layout->addWidget(&bar);
    style.applyThemeToProgressBar(&bar);
    parent.show();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme, theme);
        style.themeReload();
        QCoreApplication::processEvents();
        QCOMPARE(bar.minimum(), 0);
        QCOMPARE(bar.maximum(), 100);
        QCOMPARE(bar.value(), 37);
        const auto image = bar.grab().toImage();
        const qreal dpr = image.devicePixelRatio();
        const int x = qRound((bar.width() - 16) * dpr);
        const QColor edge = image.pixelColor(x, 0);
        const QColor track = image.pixelColor(x, qRound(bar.height() * dpr / 2));
        const QColor expected = Style::themedBorder(style.getColor(Style::ColorPalette::GroundBase));
        if (style.isDarkTheme()) {
            QVERIFY(edge.blue() > edge.red());
            QVERIFY(edge != image.pixelColor(qRound(16 * dpr), 0));
        } else {
            QCOMPARE(edge.rgba(), expected.rgba());
        }
        const int contrast = qAbs(edge.red() - track.red()) + qAbs(edge.green() - track.green()) + qAbs(edge.blue() - track.blue());
        QVERIFY2(contrast > 60, qPrintable(Style::getThemeColorNames().at(theme)));
    }
    bar.setRange(0, 0);
    style.setUiScale(4);
    style.themeReload();
    QCOMPARE(bar.minimum(), 0);
    QCOMPARE(bar.maximum(), 0);
    QVERIFY(bar.height() >= qRound(20 * Style::uiScaleFactor()));
    style.setUiScale(previousScale);
}

void TestStyle::microphoneMessageBoxUsesThemeWithTransparentChatParent()
{
    Style style;
    QWidget chat;
    chat.setStyleSheet("QWidget { background: transparent; } QLabel { color: black; }");
    QMessageBox box(QMessageBox::Warning, QStringLiteral("麦克风不可用"),
                    QStringLiteral("未检测到可用的麦克风设备，请检查："), QMessageBox::Ok, &chat);
    box.setInformativeText(QStringLiteral("请检查麦克风连接与系统权限。"));
    style.applyThemeToMessageBox(&box);
    box.show();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme, theme);
        style.themeReload();
        QCoreApplication::processEvents();
        const QColor background = style.getColor(Style::ColorPalette::GroundBase);
        const QColor text = style.getColor(Style::ColorPalette::MainText);
        QCOMPARE(box.palette().color(QPalette::Window).rgba(), background.rgba());
        const auto image = box.grab().toImage();
        const qreal dpr = image.devicePixelRatio();
        const QColor renderedBackground = image.pixelColor(qRound((box.width() - 6) * dpr), qRound(box.height() * dpr / 2));
        if (style.isCrystalGlassTheme()) {
            QCOMPARE(renderedBackground.alpha(), 255);
            QVERIFY(Style::contrastRatio(renderedBackground, text) >= 7);
        } else QCOMPARE(renderedBackground.rgba(), background.rgba());
        auto* titleBar = box.findChild<QWidget*>(QStringLiteral("qtoxPopupTitleBar"));
        QVERIFY(titleBar);
        const QColor titleBackground = Style::themedInputBackground(background);
        QVERIFY(titleBackground != background);
        QCOMPARE(image.pixelColor(qRound(box.width() * dpr / 2), qRound(2 * dpr)).rgba(),
                 titleBackground.rgba());
        const QColor rightEdge = image.pixelColor(image.width() - 1, image.height() / 2);
        if (style.isDarkTheme()) {
            const QColor leftEdge = image.pixelColor(0, image.height() / 2);
            QVERIFY(leftEdge.red() > rightEdge.red());
            QVERIFY(rightEdge.blue() > rightEdge.red());
        } else {
            QCOMPARE(rightEdge.rgba(), Style::themedBorder(background).rgba());
        }
        for (auto* label : box.findChildren<QLabel*>()) {
            if (label->text().isEmpty()) continue;
            QCOMPARE(label->palette().color(QPalette::WindowText).rgba(), text.rgba());
            QVERIFY(label->palette().color(QPalette::WindowText) != background);
        }
        QVERIFY(box.button(QMessageBox::Ok)->isEnabled());
    }
    QTest::mouseClick(box.button(QMessageBox::Ok), Qt::LeftButton);
    QVERIFY(!box.isVisible());
}

void TestStyle::isLightColorBasic()
{
    QVERIFY(Style::isLightColor(QColor(255, 255, 255))); // 纯白
    QVERIFY(!Style::isLightColor(QColor(0, 0, 0)));      // 纯黑
    QVERIFY(Style::isLightColor(QColor(209, 209, 209))); // default 主题 groundExtra #d1d1d1
    QVERIFY(!Style::isLightColor(QColor(30, 30, 30)));   // 典型深色主题背景
}

void TestStyle::isLightColorBoundary()
{
    // 亮度公式：luminance = (0.299R + 0.587G + 0.114B)/255，> 0.5 为浅色
    // 纯绿 G=255 -> 0.587 > 0.5 为浅色
    QVERIFY(Style::isLightColor(QColor(0, 255, 0)));
    // 纯红 R=255 -> 0.299 < 0.5 为深色
    QVERIFY(!Style::isLightColor(QColor(255, 0, 0)));
    // 纯蓝 B=255 -> 0.114 < 0.5 为深色
    QVERIFY(!Style::isLightColor(QColor(0, 0, 255)));
    // 中灰 128：128/255 = 0.502 > 0.5，为浅色
    QVERIFY(Style::isLightColor(QColor(128, 128, 128)));
    // 中灰 127：127/255 = 0.498 < 0.5，为深色
    QVERIFY(!Style::isLightColor(QColor(127, 127, 127)));
}

void TestStyle::themedInputBackgroundLight()
{
    // 浅底：输入框应比背景更深（darker(108)）
    const QColor base(255, 255, 255);
    const QColor input = Style::themedInputBackground(base);
    QVERIFY(input.lightnessF() < base.lightnessF());
}

void TestStyle::themedInputBackgroundDark()
{
    // 深底：输入框应比背景更亮（lighter(140)）
    const QColor base(30, 30, 30);
    const QColor input = Style::themedInputBackground(base);
    QVERIFY(input.lightnessF() > base.lightnessF());
}

void TestStyle::themedBorderLight()
{
    // 浅底：边框应比背景更深
    const QColor base(255, 255, 255);
    const QColor border = Style::themedBorder(base);
    QVERIFY(border.lightnessF() < base.lightnessF());
}

void TestStyle::themedBorderDark()
{
    // 深底：边框应比背景更亮
    const QColor base(30, 30, 30);
    const QColor border = Style::themedBorder(base);
    QVERIFY(border.lightnessF() > base.lightnessF());
}

void TestStyle::themedBorderContrast()
{
    // 边框相对输入框应形成更强对比（darker(135) vs darker(108) on light）
    const QColor base(255, 255, 255);
    const QColor input = Style::themedInputBackground(base);
    const QColor border = Style::themedBorder(base);
    QVERIFY(border.lightnessF() < input.lightnessF());
}

void TestStyle::uiScalePreservesOldLevelsAndAddsLargerLevels()
{
    QCOMPARE(Style::requestedUiScaleFactor(0), qreal(0.85));
    QCOMPARE(Style::requestedUiScaleFactor(1), qreal(1.0));
    QCOMPARE(Style::requestedUiScaleFactor(4), qreal(1.5));
    QCOMPARE(Style::requestedUiScaleFactor(Style::MaximumUiScale), qreal(2.0));
    QCOMPARE(Style::requestedUiScaleFactor(9), qreal(2.0));
    QCOMPARE(Style::fittedUiScaleFactor(Style::AutomaticUiScale, QSize(15360, 8640)), qreal(2.0));
    for (int level = 1; level <= Style::MaximumUiScale; ++level)
        QVERIFY(Style::requestedUiScaleFactor(level) > Style::requestedUiScaleFactor(level - 1));
}

void TestStyle::uiScaleFitsLogicalScreenSpace()
{
    // 4K 屏幕在系统 200% 缩放后约为 1920x1080 逻辑像素，不能再乘一次 DPI。
    QCOMPARE(Style::fittedUiScaleFactor(Style::AutomaticUiScale, QSize(1920, 1040)), qreal(1.0));
    QVERIFY(Style::fittedUiScaleFactor(Style::AutomaticUiScale, QSize(3840, 2080)) > 1.5);
    for (const QSize screen : {QSize(800, 600), QSize(1366, 728), QSize(1920, 1040),
                               QSize(3840, 2080), QSize(7680, 4240)}) {
        const qreal factor = Style::fittedUiScaleFactor(Style::AutomaticUiScale, screen);
        QCOMPARE(Style::fittedUiScaleFactor(Style::MaximumUiScale, screen), qreal(2.0));
        QVERIFY(1000 * factor <= screen.width() - 32);
        QVERIFY(720 * factor <= screen.height() - 64);
        const QSize window = Style::fittedWindowSize(QSize(580 * factor, 360 * factor), screen);
        QVERIFY(window.width() <= screen.width() - 32);
        QVERIFY(window.height() <= screen.height() - 64);
    }
    QCOMPARE(Style::fittedUiScaleFactor(Style::MaximumUiScale, QSize(7680, 4240)), qreal(2.0));
}

void TestStyle::uiScaleStyleSheetPreservesResourcePaths()
{
    const QString source = QStringLiteral("QLabel { font-size: 12px; padding: 2px 4px;"
                                          " image: url(:/icons/16px.png); color: #123456; }");
    const QString scaled = Style::scaleStyleSheet(source, 2.0);
    QVERIFY(scaled.contains(QStringLiteral("font-size: 24px")));
    QVERIFY(scaled.contains(QStringLiteral("padding: 4px 8px")));
    QVERIFY(scaled.contains(QStringLiteral("url(:/icons/16px.png)")));
    QVERIFY(scaled.contains(QStringLiteral("#123456")));
}

void TestStyle::uiScaleTreeDoesNotCompound()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(4);
    QWidget page;
    auto* layout = new QVBoxLayout(&page);
    auto* button = new QPushButton(QStringLiteral("Test"), &page);
    button->setFixedSize(100, 40);
    button->setStyleSheet(QStringLiteral("QPushButton { font-size: 12px; border-radius: 8px; }"));
    layout->addWidget(button);
    Style::scaleUiTree(&page);
    const QSize minimum = button->minimumSize();
    const QSize maximum = button->maximumSize();
    const QString first = button->styleSheet();
    Style::scaleUiTree(&page);
    QCOMPARE(button->minimumSize(), minimum);
    QCOMPARE(button->maximumSize(), maximum);
    QCOMPARE(button->styleSheet(), first);
    style.setUiScale(0);
    Style::scaleUiTree(&page);
    QCOMPARE(button->minimumWidth(), qRound(100 * Style::uiScaleFactor()));
    style.setUiScale(previous);
}

void TestStyle::uiScaleInheritedControlHeightIsScaledOnce()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(4);
    QWidget page;
    page.setStyleSheet(QStringLiteral("QPushButton { min-height: 40px; max-height: 40px; font-size: 10px; }"));
    auto* layout = new QVBoxLayout(&page);
    auto* button = new QPushButton(QStringLiteral("Test"), &page);
    layout->addWidget(button);
    button->ensurePolished();
    Style::scaleUiTree(&page);
    QCOMPARE(button->height(), qRound(28 * Style::uiScaleFactor()));
    Style::scaleUiTree(&page);
    QCOMPARE(button->height(), qRound(28 * Style::uiScaleFactor()));
    style.setUiScale(previous);
}

void TestStyle::hiddenThemeUpdatesAreCoalescedBeforeShow()
{
    Style style;
    QWidget page;
    int refreshCount = 0;
    style.connectThemeReload(&page, [&] { ++refreshCount; });
    // 多次全局刷新不会重排隐藏页面，显示前只应用最新一次。
    style.themeReload();
    style.themeReload();
    QCOMPARE(refreshCount, 0);
    page.show();
    QCOMPARE(refreshCount, 1);
    style.themeReload();
    QCOMPARE(refreshCount, 2);
    page.hide();
    style.themeReload();
    style.themeReload();
    QCOMPARE(refreshCount, 2);
    page.show();
    QCOMPARE(refreshCount, 3);
}

void TestStyle::reparentedSettingsTabsRefreshWhileControllerIsHidden()
{
    Style style;
    QWidget controller;
    QWidget mainContent;
    auto* layout = new QVBoxLayout(&mainContent);
    auto* tabs = new QTabWidget(&controller);
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("settingsThemeTestPage"));
    page->setAttribute(Qt::WA_StyledBackground);
    tabs->addTab(page, QStringLiteral("settings"));
    QColor expected(Qt::white);
    int refreshCount = 0;
    // 与设置页一致：控制对象隐藏，实际标签页移入主界面。
    style.connectThemeReload(tabs, [&] {
        ++refreshCount;
        tabs->setStyleSheet(QStringLiteral("QTabWidget::pane, QWidget#settingsThemeTestPage { background: %1; }")
                                .arg(expected.name()));
    });
    layout->addWidget(tabs);
    mainContent.show();
    QVERIFY(!controller.isVisible());
    QTRY_VERIFY(tabs->isVisible());
    for (const QColor color : {QColor("#202020"), QColor("#145070"), QColor(Qt::white)}) {
        expected = color;
        style.themeReload();
        QCOMPARE(refreshCount, color == QColor("#202020") ? 1 : color == QColor("#145070") ? 2 : 3);
        QVERIFY(tabs->styleSheet().contains(color.name()));
        const auto rendered = tabs->grab().toImage();
        const QPoint sample = page->mapTo(tabs, page->rect().center()) * rendered.devicePixelRatio();
        QCOMPARE(rendered.pixelColor(sample).rgba(), color.rgba());
    }
    tabs->hide();
    expected = QColor("#303040");
    style.themeReload();
    style.themeReload();
    QCOMPARE(refreshCount, 3);
    tabs->show();
    QCOMPARE(refreshCount, 4);
    QVERIFY(tabs->styleSheet().contains(expected.name()));
}

void TestStyle::rebuiltPageRemainsVisibleOnFirstShow()
{
    Style style;
    QWidget page;
    page.resize(480, 360);
    auto* initialLayout = new QVBoxLayout(&page);
    initialLayout->addWidget(new QLabel("initial", &page));
    page.hide();
    int generation = 0;
    auto rebuild = [&] {
        Style::rebuildWidgetContents(&page, [&] {
            auto* layout = new QVBoxLayout(&page);
            auto* label = new QLabel(QString::number(++generation), &page);
            label->setObjectName("details-content");
            layout->addWidget(label);
        });
    };
    style.connectThemeReload(&page, rebuild);
    style.themeReload();
    style.themeReload();
    page.show(); // 第一次显示期间刷新主题，不能隐藏整页。
    QVERIFY(page.isVisible());
    QCOMPARE(generation, 1);
    auto* label = page.findChild<QLabel*>("details-content");
    QVERIFY(label);
    QTRY_VERIFY(label->isVisible());
    QCOMPARE(label->text(), QString("1"));
    style.themeReload();
    QVERIFY(page.isVisible());
    QCOMPARE(generation, 2);
    page.hide();
    rebuild();
    QVERIFY(page.isHidden()); // 主动隐藏的页重建后也不能擅自弹出。
    page.show();
    QVERIFY(page.isVisible());
    QCOMPARE(page.findChild<QLabel*>("details-content")->text(), QString("3"));
}

void TestStyle::tooltipsKeepNaturalWidthAndImageRatio()
{
    Style style;
    const int previous = Style::getUiScale();
    QWidget host;
    host.show();
    QImage image(320, 180, QImage::Format_ARGB32);
    image.fill(QColor("#486AA0"));
    QByteArray bytes;
    QBuffer buffer(&bytes);
    QVERIFY(buffer.open(QIODevice::WriteOnly));
    QVERIFY(image.save(&buffer, "PNG"));
    const QString picture = QStringLiteral("<img src=\"data:image/png;base64,%1\"/>")
                                .arg(QString::fromLatin1(bytes.toBase64()));
    for (int scale : {1, 2}) {
        style.setUiScale(scale);
        for (const QString& text : {QStringLiteral("复制"), picture, QStringLiteral("打开文件所在文件夹"),
                                    QStringLiteral("<b>设置</b>"), QStringLiteral("确定")}) {
            QToolTip::showText(QPoint(100, 100), text, &host);
            QTRY_VERIFY(QToolTip::isVisible());
            QLabel* actual = nullptr;
            for (auto* top : QApplication::topLevelWidgets())
                if (top->windowType() == Qt::ToolTip && top->isVisible())
                    actual = qobject_cast<QLabel*>(top);
            QVERIFY(actual);
            QCoreApplication::processEvents();
            if (text == picture) {
                QVERIFY2(actual->width() >= image.width(), qPrintable(QString::number(actual->width())));
                QVERIFY(actual->height() >= image.height());
                QVERIFY(actual->width() > actual->height());
                const QImage painted = actual->grab().toImage();
                QRect pictureBounds;
                for (int y = 0; y < painted.height(); ++y)
                    for (int x = 0; x < painted.width(); ++x)
                        if (painted.pixelColor(x, y).rgb() == image.pixelColor(0, 0).rgb())
                            pictureBounds = pictureBounds.united(QRect(x, y, 1, 1));
                const qreal dpr = painted.devicePixelRatio();
                QVERIFY(qAbs(pictureBounds.width() / dpr - image.width()) <= 1);
                QVERIFY(qAbs(pictureBounds.height() / dpr - image.height()) <= 1);
            } else {
                QVERIFY(!actual->wordWrap());
                QVERIFY(actual->width() > actual->height());
                const int height = actual->height();
                style.applyThemeToToolTip(actual);
                QCOMPARE(actual->height(), height);
            }
        }
    }
    QToolTip::hideText();
    style.setUiScale(previous);
}

void TestStyle::longTooltipsWrapWithoutLosingContent()
{
    Style style;
    const int previous = Style::getUiScale();
    const QString text = QStringLiteral("设置说明需要完整保留，较长内容应自动换行，不能超出屏幕，也不能截断重要信息。").repeated(5);
    QLabel tooltip(text, nullptr, Qt::ToolTip);
    for (const int scale : {1, 2}) {
        style.setUiScale(scale);
        style.applyThemeToToolTip(&tooltip);
        QCOMPARE(tooltip.text(), text);
        QVERIFY(tooltip.wordWrap());
        QVERIFY(tooltip.width() <= qRound(360 * Style::uiScaleFactor()));
        QVERIFY(tooltip.width() >= qRound(300 * Style::uiScaleFactor()));
        QVERIFY(tooltip.height() > tooltip.fontMetrics().height() * 2);
    }
    style.setUiScale(1);
    QWidget host;
    host.show();
    QToolTip::showText(QPoint(100, 100), text, &host);
    QTRY_VERIFY(QToolTip::isVisible());
    QLabel* actual = nullptr;
    for (auto* top : QApplication::topLevelWidgets())
        if (top->windowType() == Qt::ToolTip && top->isVisible() && top != &tooltip)
            actual = qobject_cast<QLabel*>(top);
    QVERIFY(actual);
    QTRY_VERIFY(actual->width() >= qRound(300 * Style::uiScaleFactor()));
    QVERIFY(actual->width() > actual->height());
    QToolTip::hideText();
    style.setUiScale(previous);
}

void TestStyle::tooltipOverridesInheritedBlackLabelStyle()
{
    Style style;
    style.setThemeColor(0, 0);
    QWidget host;
    host.setStyleSheet(QStringLiteral("QLabel { background: #000000; color: #000000; }"));
    QLabel tooltip(QStringLiteral("背景提示"), &host, Qt::ToolTip);
    style.applyThemeToToolTip(&tooltip);
    tooltip.resize(180, 40);
    tooltip.show();
    QTest::qWait(10);
    const QColor background = style.getColor(Style::ColorPalette::GroundBase);
    QVERIFY(Style::isLightColor(background));
    QVERIFY(!Style::isLightColor(tooltip.palette().color(QPalette::ToolTipText)));
    QCOMPARE(tooltip.palette().color(QPalette::Inactive, QPalette::ToolTipBase), background);
    const QImage image = tooltip.grab().toImage();
    const qreal dpr = image.devicePixelRatio();
    QCOMPARE(image.pixelColor(qRound((tooltip.width() - 10) * dpr),
                              qRound(tooltip.height() * dpr / 2)).rgba(), background.rgba());
}

void TestStyle::dialogTextButtonsKeepHorizontalProportions()
{
    Style style;
    const int previous = Style::getUiScale();
    style.setUiScale(1);
    QDialog dialog;
    dialog.setStyleSheet("QPushButton { padding: 0; min-width: 0; }");
    auto* layout = new QVBoxLayout(&dialog);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    for (auto* button : buttons->buttons()) button->setMaximumWidth(28);
    layout->addWidget(buttons);
    auto* iconClose = new QPushButton(QString::fromUtf8("×"), &dialog);
    iconClose->setFixedSize(22, 22);
    layout->addWidget(iconClose);
    QSignalSpy accepted(buttons, &QDialogButtonBox::accepted);
    QSignalSpy rejected(buttons, &QDialogButtonBox::rejected);
    dialog.show();
    for (int theme : {0, 2, 9}) {
        style.setThemeColor(theme, theme);
        for (int level : {1, 4, Style::MaximumUiScale, 1}) {
            style.setUiScale(level);
            Style::scaleUiTree(&dialog);
            QTest::qWait(30);
            for (auto* button : buttons->buttons()) {
                QVERIFY(button->width() >= qRound(72 * Style::uiScaleFactor()));
                QVERIFY(button->width() >= 2 * button->height());
                QVERIFY(button->width() >= button->fontMetrics().horizontalAdvance(button->text())
                                               + qRound(24 * Style::uiScaleFactor()));
            }
            QCOMPARE(iconClose->width(), qRound(22 * Style::uiScaleFactor()));
            QCOMPARE(iconClose->height(), iconClose->width());
        }
    }
    QTest::mouseClick(buttons->button(QDialogButtonBox::Cancel), Qt::LeftButton);
    QCOMPARE(rejected.count(), 1);
    QTest::mouseClick(buttons->button(QDialogButtonBox::Ok), Qt::LeftButton);
    QCOMPARE(accepted.count(), 1);
    style.setUiScale(4);
    auto* promoted = new QPushButton(QStringLiteral("确定"), &dialog);
    layout->addWidget(promoted);
    promoted->ensurePolished();
    style.applyCapsuleButton(promoted, false, false);
    for (int repeat = 0; repeat < 3; ++repeat) {
        Style::scaleUiTree(&dialog);
        QTest::qWait(30);
        QVERIFY(promoted->minimumWidth() >= qRound(72 * Style::uiScaleFactor()));
        QVERIFY(promoted->minimumWidth() <= qRound(90 * Style::uiScaleFactor()));
    }
    style.setUiScale(previous);
}

void TestStyle::capsuleButtonPaintsRoundedCorners_data(){
    QTest::addColumn<QString>("native");
    for(const auto& name:QStyleFactory::keys())QTest::newRow(qPrintable(name))<<name;
}

void TestStyle::capsuleButtonPaintsRoundedCorners()
{
    QFETCH(QString,native);
    Style style;
    style.setThemeColor(0, 0);
    QWidget host;
    host.setStyleSheet("QWidget { background: #ffffff; } QPushButton { border-radius: 0px; }");
    host.resize(240, 180);
    if (auto* nativeStyle = QStyleFactory::create(native)) {
        nativeStyle->setParent(&host);
        host.setStyle(nativeStyle);
    }
    QPushButton button("+ Add members", &host);
    button.move(20, 20);
    style.applyCapsuleButton(&button);
    host.show();
    for (const QSize size : {QSize(140, 32), QSize(170, 48), QSize(140, 32)}) {
        button.hide();
        button.resize(size);
        style.themeReload();
        button.show();
        QCoreApplication::processEvents();
        QTest::mouseMove(&button,button.rect().center());
        QCoreApplication::processEvents();
        const QImage image = host.grab().toImage();
        const qreal dpr = image.devicePixelRatio();
        QCOMPARE(image.pixelColor(qRound((button.x() + 2) * dpr),
                                  qRound((button.y() + 2) * dpr)), QColor(Qt::white));
        QVERIFY(image.pixelColor(qRound((button.x() + button.width() / 2) * dpr),
                                  qRound((button.y() + 2) * dpr))
                != QColor(Qt::white));
    }
}

void TestStyle::headerSeparatorCoversSplitterGap()
{
    Style style;
    style.setThemeColor(0, 0);
    QSplitter splitter(Qt::Horizontal);
    splitter.setStyleSheet("QWidget { background: #ffffff; } QSplitter::handle { background: #ff0000; }");
    splitter.setHandleWidth(6);
    splitter.resize(600, 240);
    auto* sidebar = new QWidget(&splitter);
    auto* pane = new QWidget(&splitter);
    auto* layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* header = new QWidget(pane);
    header->setFixedHeight(50);
    layout->addWidget(header);
    auto* separator = new QFrame(pane);
    EdgeAlignedSeparator::apply(separator, style);
    layout->addWidget(separator);
    layout->addWidget(new QWidget(pane), 1);
    splitter.show();
    for (const int width : {180, 240, 150}) {
        splitter.setSizes({width, 600 - width - 6});
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        QCOMPARE(splitter.count(), 2); // 装饰控件不能被 splitter 收编为额外面板。
        QCOMPARE(splitter.handleWidth(), 6);
        const QImage image = splitter.grab().toImage();
        const qreal dpr = image.devicePixelRatio();
        const int y = separator->mapTo(&splitter, QPoint()).y();
        const QColor color = Style::themedBorder(style.getColor(Style::ColorPalette::GroundBase));
        for (int x = sidebar->geometry().right() + 1; x < splitter.width(); ++x)
            QCOMPARE(image.pixelColor(qRound(x * dpr), qRound(y * dpr)), color);
        auto* extension = splitter.handle(1)->findChild<QFrame*>("headerSeparatorExtension");
        QVERIFY(extension);
        QVERIFY(extension->testAttribute(Qt::WA_TransparentForMouseEvents));
        style.themeReload();
    }
    separator->hide();
    QCoreApplication::processEvents();
    QVERIFY(splitter.handle(1)->findChild<QFrame*>("headerSeparatorExtension")->isHidden());
}

void TestStyle::contactSearchAndResetFollowThemes()
{
    Style style;
    QWidget host;
    QLineEdit search(&host);
    QToolButton filter(&host);
    auto* layout = new QHBoxLayout(&host);
    layout->addWidget(&search, 1);
    layout->addWidget(&filter);
    filter.setText(QStringLiteral("全部"));
    host.resize(400, 100);
    filter.setMask(QRegion(0, 0, 10, 10));
    QPushButton reset(QStringLiteral("恢复默认"), &host);
    style.setThemeColor(0, 0);
    style.applyCapsuleButton(&reset, true, true);
    host.show();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme, theme);
        style.applyTheme();
        for (int scale : {1, 4, 1}) {
            style.setUiScale(scale);
            style.applyContactSearchStyle(&search, &filter);
            QCoreApplication::processEvents();
            QVERIFY(filter.mask().isEmpty());
            QVERIFY(host.rect().contains(search.geometry()));
            QVERIFY(host.rect().contains(filter.geometry()));
            QCOMPARE(search.height(), filter.height());
            QCOMPARE(search.height(), qRound(26 * Style::uiScaleFactor()));
            const QString radius = QStringLiteral("border-radius: %1px").arg(search.height() / 2);
            QVERIFY(search.styleSheet().contains(radius));
            QVERIFY(filter.styleSheet().contains(radius));
            const QString accent = style.accentOrOriginal(Style::ColorPalette::TransferGood).name();
            QVERIFY(reset.styleSheet().contains(accent));
        }
    }
}

void TestStyle::pageHeadingsFollowScaleDespiteParentStyle()
{
    Style style;
    const int previous = Style::getUiScale();
    QWidget host;
    host.setStyleSheet(QStringLiteral("QLabel { font-size: 9px; } QGroupBox::title { font-size: 9px; }"));
    QLabel heading(QStringLiteral("添加好友"), &host);
    QGroupBox group(QStringLiteral("群聊邀请"), &host);
    host.show();
    int normal = 0;
    for (int level : {1, 6, 1}) {
        style.setUiScale(level);
        Style::setPageHeadingFont(&heading);
        Style::setPageHeadingFont(&group);
        Style::scaleUiTree(&host);
        QCoreApplication::processEvents();
        const int expected = Style::getFont(Style::Font::MediumBold).pixelSize();
        QCOMPARE(heading.font().pixelSize(), expected);
        QVERIFY(group.styleSheet().contains(QStringLiteral("font-size: %1px").arg(expected)));
        if (level == 1) {
            if (normal) QCOMPARE(expected, normal);
            else normal = expected;
        } else {
            QVERIFY(expected >= normal * 1.8);
        }
    }
    style.setUiScale(previous);
}

void TestStyle::linuxNativeTitleWithoutBorder()
{
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID) && defined(QTOX_PLATFORM_EXT)
    if (QGuiApplication::platformName() != QStringLiteral("xcb")) QSKIP("需要 X11 平台验证窗口提示");
    QWidget window;
    Platform::X11Display::requestTitleOnlyDecorations(&window);
    QVERIFY(!window.windowFlags().testFlag(Qt::FramelessWindowHint));
    QVERIFY(Platform::X11Display::hasTitleOnlyDecorations(&window));
#else
    QSKIP("仅适用于 Linux X11");
#endif
}

void TestStyle::outlinedCapsulesStayVisibleAcrossThemes()
{
    Style style;
    const int previous = Style::getUiScale();
    QWidget host;
    host.move(10000, 10000);
    host.resize(520, 350);
    auto* layout = new QVBoxLayout(&host);
    QList<QPushButton*> buttons;
    const QColor selected("#b87838");
    for (int i = 0; i < 5; ++i) {
        auto* button = new QPushButton(i == 4 ? QStringLiteral("恢复主题默认") : QStringLiteral("默认"), &host);
        button->setFocusPolicy(Qt::NoFocus);
        button->setProperty("qtoxCapsuleOutline", true);
        if (i == 2) button->setProperty("qtoxCapsuleColor", selected);
        if (i == 0) button->ensurePolished(); // 验证从普通按钮接管后不残留旧尺寸遮罩。
        style.applyCapsuleButton(button, false, false);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        layout->addWidget(button);
        buttons.append(button);
    }
    const auto luminance = [](const QColor& color) {
        const auto channel = [](qreal value) {
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return .2126 * channel(color.redF()) + .7152 * channel(color.greenF()) + .0722 * channel(color.blueF());
    };
    host.show();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme, theme);
        for (int level : {1, 4}) {
            style.setUiScale(level);
            style.themeReload();
            QTest::qWait(30);
            for (auto* button : buttons) {
                const QImage image = button->grab().toImage();
                const QColor border = image.pixelColor(image.width() / 2, 0);
                for (auto surface : {Style::ColorPalette::GroundBase, Style::ColorPalette::CardBackground}) {
                    const qreal a = luminance(border), b = luminance(style.getColor(surface));
                    QVERIFY((qMax(a, b) + .05) / (qMin(a, b) + .05) >= 2.9);
                }
                QCOMPARE(button->height(), qRound(28 * Style::uiScaleFactor()));
            }
            const QImage custom = buttons.at(2)->grab().toImage();
            QCOMPARE(custom.pixelColor(custom.width() - qRound(5 * custom.devicePixelRatio()),
                                       custom.height() / 2), selected);
        }
    }
    style.setUiScale(previous);
}

void TestStyle::groupedCapsulesHaveEqualSize()
{
    Style style;
    style.setThemeColor(0, 0);
    QWidget host;
    auto* layout = new QHBoxLayout(&host);
    const QStringList labels{QStringLiteral("+ 添加成员"), QStringLiteral("修改群密码"), QStringLiteral("解锁群名")};
    QList<QPushButton*> buttons;
    for (const auto& label : labels) {
        auto* button = new QPushButton(label, &host);
        button->setProperty("qtoxCapsuleWidthLabels", labels);
        style.applyCapsuleButton(button, true);
        layout->addWidget(button);
        buttons.append(button);
    }
    host.show();
    int normalHeight = 0;
    for (int level : {1, 4, Style::MaximumUiScale, 1}) {
        style.setUiScale(level);
        Style::scaleUiTree(&host);
        QTest::qWait(30);
        if (level == 1) normalHeight = buttons.first()->height();
        else QVERIFY(buttons.first()->height() > normalHeight);
        for (auto* button : buttons) {
            QCOMPARE(button->height(), qRound(24 * Style::uiScaleFactor()));
            QCOMPARE(button->font().pixelSize(), qRound(12 * Style::uiScaleFactor()));
            QCOMPARE(button->height(), buttons.first()->height());
            QCOMPARE(button->width(), buttons.first()->width());
        }
    }
}

void TestStyle::searchPanelStaysOpaqueOverChatBackground()
{
    QTemporaryDir data;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    style.setThemeColor(0, 0);
    style.setUiScale(1);
    QWidget background;
    background.setObjectName("backgroundHost");
    background.setStyleSheet("QWidget { background: transparent; } QWidget#backgroundHost { background: #ff00ff; }");
    background.resize(900, 360);
    SearchForm panel(settings, style, &background);
    panel.setGeometry(background.rect());
    background.show();
    panel.insertEditor(QStringLiteral("搜索内容"));
    panel.findChild<QPushButton*>("searchSettingsButton")->click();
    panel.showSearchResults({{ChatLogIdx(0), QStringLiteral("搜索结果")}});
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        settings.setThemeColor(theme);
        style.setThemeColor(theme, theme);
        style.applyTheme();
        QTest::qWait(30);
        const QImage image = panel.grab().toImage();
        const qreal ratio = image.devicePixelRatio();
        QCOMPARE(image.pixelColor(qRound(3 * ratio), qRound(3 * ratio)).rgba(),
                 style.controlThemeColors()->input.rgba());
        QCOMPARE(panel.getSearchPhrase(), QStringLiteral("搜索内容"));
        for (const auto& name : {QStringLiteral("searchSettingsButton"), QStringLiteral("searchUpButton"), QStringLiteral("searchDownButton"), QStringLiteral("searchHideButton"), QStringLiteral("choiceDateButton")}) {
            auto* button = panel.findChild<QPushButton*>(name);
            QVERIFY(button);
            QVERIFY(!button->icon().isNull());
            const auto enabled = button->icon().pixmap(button->iconSize(), QIcon::Normal).toImage();
            const auto disabled = button->icon().pixmap(button->iconSize(), QIcon::Disabled).toImage();
            QVERIFY(enabled != disabled);
        }
        auto* results = panel.findChild<QListWidget*>("searchResultsList");
        QVERIFY(results && results->isVisible());
        QVERIFY(results->viewport()->grab().toImage().pixelColor(3, 3) != QColor("#ff00ff"));
    }
}

void TestStyle::backgroundPreviewUsesActualThemedToolTip_data()
{
    QTest::addColumn<int>("themeIndex");
    QTest::newRow("default") << 0;
    QTest::newRow("dark") << 1;
    QTest::newRow("lavender") << 2;
}

void TestStyle::backgroundPreviewUsesActualThemedToolTip()
{
    QFETCH(int, themeIndex);
    Style style;
    style.setThemeColor(themeIndex, themeIndex);
    QWidget host;
    host.setStyleSheet("QToolTip { background: #000000; color: #000000; }"
                      "QLabel { background: transparent; color: #000000; }");
    host.resize(640, 620);
    host.show();
    // 单聊、群聊实际使用同一选择组件，逐个触发真实的鼠标悬停事件。
    for (int page = 0; page < 2; ++page) {
        ChatBackgroundSelector selector(style, &host);
        selector.setGeometry(host.rect());
        selector.show();
        QCoreApplication::processEvents();
        QList<QPushButton*> previews;
        for (auto* button : selector.findChildren<QPushButton*>())
            if (button->property("backgroundPreview").toBool()) previews.append(button);
        QVERIFY(previews.size() >= 2);
        for (auto* button : previews.mid(0, 2)) {
            QHelpEvent hover(QEvent::ToolTip, button->rect().center(),
                             button->mapToGlobal(button->rect().center()));
            QCoreApplication::sendEvent(button, &hover);
            QTRY_VERIFY(QToolTip::isVisible());
            QCOMPARE(QToolTip::text(), button->toolTip());
            QWidget* tooltip = nullptr;
            for (auto* candidate : QApplication::topLevelWidgets())
                if (candidate->windowType() == Qt::ToolTip && candidate->isVisible()) tooltip = candidate;
            QVERIFY(tooltip);
            const QImage image = tooltip->grab().toImage();
            const qreal dpr = image.devicePixelRatio();
            QCOMPARE(image.pixelColor(qRound((tooltip->width() - 3) * dpr),
                                      qRound(tooltip->height() * dpr / 2)).rgba(),
                      style.getColor(Style::ColorPalette::GroundBase).rgba());
            const auto background = style.getColor(Style::ColorPalette::GroundBase);
            QVERIFY(Style::isLightColor(background)
                    != Style::isLightColor(tooltip->palette().color(QPalette::ToolTipText)));
            bool visibleText = false;
            for (int y = qRound(4 * dpr); y < image.height() - qRound(4 * dpr); ++y) {
                for (int x = qRound(6 * dpr); x < image.width() - qRound(6 * dpr); ++x) {
                    if (Style::isLightColor(image.pixelColor(x, y)) != Style::isLightColor(background))
                        visibleText = true;
                }
            }
            QVERIFY(visibleText); // 检查实际绘制的字，不能只看调色板中的声明颜色。
        }
        QToolTip::hideText();
        QTest::qWait(350);
    }
}

void TestStyle::settingsPagesOnlyRefreshWhenShown()
{
    class Page final : public GenericForm {
    public:
        explicit Page(Style& style) : GenericForm(QPixmap(), style) {}
        QString getFormName() override { return QStringLiteral("test"); }
        void reloadTheme() override { ++refreshes; }
        int refreshes = 0;
    };
    Style style;
    Page active(style), hidden(style);
    active.show();
    for (int i = 0; i < 5; ++i) style.themeReload();
    QCOMPARE(active.refreshes, 5);
    QCOMPARE(hidden.refreshes, 0);
    hidden.show();
    QCOMPARE(hidden.refreshes, 1);
    hidden.hide();
    style.themeReload();
    hidden.show();
    QCOMPARE(hidden.refreshes, 2);
}

void TestStyle::sidebarBackgroundCoversRealHandleAndFollowsPageVisibility()
{
    Style style;
    for (int width : {1, 6}) {
        QSplitter splitter;
        splitter.setHandleWidth(width);
        splitter.setStyleSheet("QSplitter { background: #ff00ff; }");
        auto* sidebar = new QWidget(&splitter);
        auto* pane = new QWidget(&splitter);
        auto* surface = new QWidget(pane);
        surface->setStyleSheet("background: #225588;");
        EdgeAlignedSeparator::fillSidebarBackground(&splitter, surface,
            QColor("#225588"), QColor("#225588"), style);
        splitter.resize(500, 250);
        splitter.show();
        surface->setGeometry(pane->rect());
        surface->show();
        QCoreApplication::processEvents();
        auto* handle = splitter.handle(1);
        QVERIFY(sidebar && handle);
        auto* bridge = handle->findChild<QFrame*>("sidebarSeamBackground");
        QVERIFY(bridge && bridge->isVisible());
        QCOMPARE(bridge->geometry().right(), handle->width() - 1);
        QVERIFY(bridge->width() > 0);
        const QImage image = bridge->grab().toImage();
        QCOMPARE(image.pixelColor(image.width() - 1, image.height() / 2).rgb(), QColor("#225588").rgb());
        surface->hide();
        QVERIFY(!bridge->isVisible());
        surface->show();
        QVERIFY(bridge->isVisible());
        splitter.resize(600, 320);
        QCoreApplication::processEvents();
        QCOMPARE(bridge->height(), handle->height());
    }
}

void TestStyle::deepBlueBubblesUseGentleReadableColors()
{
    Style style;
    for (const int theme : {7, 8, 10, 21, 22, 23}) {
        style.setThemeColor(theme, theme);
        QCOMPARE(style.getColor(Style::ColorPalette::ChatBubbleIncoming), QColor("#323232"));
        QCOMPARE(style.getColor(Style::ColorPalette::ChatBubbleOutgoing), QColor("#2267f5"));
        QVERIFY(Style::contrastRatio(style.getColor(Style::ColorPalette::ChatBubbleIncoming),
                                     style.getColor(Style::ColorPalette::ChatBubbleIncomingText)) >= 4.5);
        QVERIFY(Style::contrastRatio(style.getColor(Style::ColorPalette::ChatBubbleOutgoing),
                                     style.getColor(Style::ColorPalette::ChatBubbleOutgoingText)) >= 4.5);
    }
    style.setBubbleColorOverride(QColor("#123456"), QColor("#abcdef"));
    QCOMPARE(style.getColor(Style::ColorPalette::ChatBubbleIncoming), QColor("#123456"));
    QCOMPARE(style.getColor(Style::ColorPalette::ChatBubbleOutgoing), QColor("#abcdef"));
}

void TestStyle::transferActionVectorsRenderAtViewScale()
{
    for (const QString& icon : {QStringLiteral("dir.svg"), QStringLiteral("no.svg"),
                                QStringLiteral("pause.svg"), QStringLiteral("yes.svg"),
                                QStringLiteral("arrow_white.svg")}) {
        QGraphicsScene scene;
        auto* button = new SvgIconButton;
        button->setFixedSize(26, 26);
        button->setIconSize(QSize(15, 15));
        button->setStyleSheet(QStringLiteral("QPushButton { background: black; border: none; }"));
        button->setSvgIcon(QStringLiteral(":themes/default/fileTransferInstance/") + icon);
        auto* proxy = scene.addWidget(button);
        proxy->setScale(2);
        scene.setSceneRect(0, 0, 52, 52);
        QImage image(52, 52, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        scene.render(&painter);
        painter.end();
        int whitePixels = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const QColor pixel = image.pixelColor(x, y);
                if (pixel.red() > 235 && pixel.green() > 235 && pixel.blue() > 235) ++whitePixels;
            }
        QVERIFY2(whitePixels > 35, qPrintable(icon));
    }
}

void TestStyle::firstFrameKeepsPreviousWindowUntilPainted()
{
    class PaintProbe : public QWidget {
    public:
        bool painted = false;
        void paintEvent(QPaintEvent* event) override {
            QWidget::paintEvent(event);
            painted = true;
        }
    };
    QWidget login;
    login.show();
    PaintProbe main;
    main.resize(640, 480);
    auto* child = new PaintProbe;
    auto* layout = new QVBoxLayout(&main);
    layout->addWidget(child);
    bool ready = false;
    new FirstFrameReveal(&main, [&] {
        QVERIFY(main.painted);
        QVERIFY(child->painted);
        QVERIFY(login.isVisible());
        QCOMPARE(main.windowOpacity(), 1.0);
        login.hide();
        ready = true;
    });
    QVERIFY(!ready);
    main.show();
    const QSize initialSize = main.size();
    QTRY_VERIFY(ready);
    QVERIFY(!login.isVisible());
    QCOMPARE(main.size(), initialSize);
    QCOMPARE(main.windowOpacity(), 1.0);
}

void TestStyle::composerButtonsStayCircularAcrossThemes()
{
    Style style;
    for (int level : {1, 6}) {
        style.setUiScale(level);
        for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
            style.setThemeColor(theme, theme);
            const QString sheet = style.getStylesheet(QStringLiteral("chatForm/buttons.qss"), theme);
            QVERIFY(!sheet.contains(QStringLiteral("@btnHighlightSoft")));
            for (const QString& name : {QStringLiteral("emoteButton"), QStringLiteral("actionButton"), QStringLiteral("attachButton")}) {
                QWidget host;
                host.setStyleSheet(QStringLiteral("background: rgb(20,30,40);"));
                QPushButton button(&host);
                button.setObjectName(name);
                const int size = qRound(36 * Style::uiScaleFactor());
                button.setFixedSize(size, size);
                button.setStyleSheet(sheet);
                button.move(10, 10);
                host.resize(size + 20, size + 20);
                host.show();
                button.setAttribute(Qt::WA_UnderMouse, true);
                button.update();
                QCoreApplication::processEvents();
                QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QStyleOptionButton option;
                option.initFrom(&button);
                option.state |= QStyle::State_MouseOver | QStyle::State_Enabled;
                QPainter painter(&image);
                button.style()->drawControl(QStyle::CE_PushButton, &option, &painter, &button);
                painter.end();
                QCOMPARE(button.width(), button.height());
                QVERIFY(image.pixelColor(0, 0).alpha() == 0 || image.pixelColor(0, 0) == QColor(20,30,40));
                QVERIFY(image.pixelColor(size / 2, size / 2).alpha() > 0);
                QVERIFY(image.pixelColor(size / 2, size / 2) != image.pixelColor(0, 0));
            }
        }
    }
    style.setUiScale(1);
}

void TestStyle::darkReferenceOutlinesReallyRenderGradients()
{
    Style style;
    for (int level : {1, 6}) {
        style.setUiScale(level);
        style.setThemeColor(1, 1);
        QPushButton button;
        button.resize(qRound(220 * Style::uiScaleFactor()), qRound(44 * Style::uiScaleFactor()));
        button.setStyleSheet(style.darkReferenceStyleSheet(QStringLiteral("button")));
        button.show();
        QCoreApplication::processEvents();
        const auto image = button.grab().toImage();
        const int left = qRound(40 * Style::uiScaleFactor());
        const int right = image.width() - left;
        const QColor leftBorder = image.pixelColor(left, 0);
        const QColor rightBorder = image.pixelColor(right, 0);
        QVERIFY2(leftBorder != rightBorder, "Outline must be a real gradient rather than a flat blue stroke");
        QVERIFY(leftBorder.red() > rightBorder.red());
        QVERIFY(leftBorder.blue() > leftBorder.red());
        QVERIFY(image.pixelColor(left, image.height() / 2) != image.pixelColor(right, image.height() / 2));
        QCOMPARE(style.getColor(Style::ColorPalette::TransferGood), QColor("#2fbf7e"));
        for (const QString& scope : {QStringLiteral("settings"), QStringLiteral("login"), QStringLiteral("dialog"), QStringLiteral("progress")}) {
            const QString sheet = style.darkReferenceStyleSheet(scope);
            QVERIFY(sheet.contains(Style::darkOutlineBrush()));
            QVERIFY(!sheet.contains(QStringLiteral("__OUTLINE__")));
        }
        style.setThemeColor(0, 0);
        QVERIFY(style.darkReferenceStyleSheet(QStringLiteral("settings")).isEmpty());
    }
    style.setUiScale(1);
}

void TestStyle::roseReferenceRendersPinkLilacAndThemedChatTools()
{
    Style style;
    style.setThemeColor(3, 3);
    const auto& colors = Style::roseThemeColors();
    QCOMPARE(style.getColor(Style::ColorPalette::GroundBase), colors.canvas);
    QCOMPARE(style.getColor(Style::ColorPalette::CardBackground), colors.surface);
    QCOMPARE(QGuiApplication::palette().color(QPalette::HighlightedText), colors.text);
    QVERIFY(Style::isLightColor(colors.canvas));
    QVERIFY(!Style::isLightColor(colors.text));
    for (const QString& name : {QStringLiteral("chatForm/sendButton.svg"), QStringLiteral("chatForm/callButton.svg"), QStringLiteral("chatForm/videoButton.svg")}) {
        QFile file(style.getImagePath(name, 3));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().toLower().contains(colors.accent.name().toUtf8()));
    }
    for (int scale : {1, 6}) {
        style.setUiScale(scale);
        QWidget navigation;
        navigation.setObjectName(QStringLiteral("navRail"));
        navigation.setStyleSheet(style.getStylesheet(QStringLiteral("navRail/navRail.qss"), 3));
        navigation.resize(qRound(90 * Style::uiScaleFactor()), qRound(360 * Style::uiScaleFactor()));
        navigation.show();
        QCoreApplication::processEvents();
        const auto panel = navigation.grab().toImage();
        QVERIFY(panel.pixelColor(10, 10) != panel.pixelColor(10, panel.height() - 11));
        QPushButton primary, secondary;
        primary.resize(200, 40);
        secondary.resize(200, 40);
        style.applyCapsuleButton(&primary, false, true);
        style.applyCapsuleButton(&secondary, false, false);
        primary.show(); secondary.show();
        QCoreApplication::processEvents();
        const auto image = primary.grab().toImage();
        const int middle = image.height() / 2;
        QVERIFY(image.pixelColor(30, middle) != image.pixelColor(image.width() - 31, middle));
        QVERIFY(image.pixelColor(image.width() / 2, middle) != secondary.grab().toImage().pixelColor(secondary.width() / 2, secondary.height() / 2));
        const QString capture = qEnvironmentVariable("QTOX_ROSE_THEME_CAPTURE_DIR");
        if (!capture.isEmpty()) {
            QDir().mkpath(capture);
            QVERIFY(navigation.grab().save(capture + QStringLiteral("/rose-navigation-%1.png").arg(scale)));
            QVERIFY(primary.grab().save(capture + QStringLiteral("/rose-primary-%1.png").arg(scale)));
        }
    }
    style.setUiScale(1);
    style.setThemeColor(0, 0);
}

void TestStyle::chatToolsMatchThemeSizeAndFriendPresence()
{
    QTemporaryDir data;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    const auto bounds = [](const QImage& image) {
        QRect area;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y).alpha() > 40) area |= QRect(x, y, 1, 1);
        return area;
    };
    const auto hasInk = [](const QImage& image, const QColor& color) {
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const QColor pixel = image.pixelColor(x, y);
                if (pixel.alpha() > 200 && qAbs(pixel.red() - color.red()) < 8
                    && qAbs(pixel.green() - color.green()) < 8 && qAbs(pixel.blue() - color.blue()) < 8) return true;
            }
        return false;
    };
    for (int level : {1, 6}) {
        style.setUiScale(level);
        for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
            settings.setThemeColor(theme);
            style.setThemeColor(theme, theme);
            const auto accent = style.getColor(Style::ColorPalette::Action);
            QPushButton emote, microphone;
            ChatControlAppearance::applyIcon(&emote, style, settings, QStringLiteral("emoteButton.svg"));
            ChatControlAppearance::applyIcon(&microphone, style, settings, QStringLiteral("voiceButton.svg"));
            QCOMPARE(emote.iconSize(), microphone.iconSize());
            const QImage face = emote.icon().pixmap(emote.iconSize()).toImage();
            const QImage voice = microphone.icon().pixmap(microphone.iconSize()).toImage();
            QVERIFY(qAbs(bounds(face).height() - bounds(voice).height()) <= 1);
            QVERIFY(hasInk(face, accent));
            QVERIFY(hasInk(voice, accent));
            AttachMenuButton attach(settings, style);
            attach.setOnline(false);
            QVERIFY(hasInk(attach.icon().pixmap(attach.iconSize()).toImage(), QColor("#888888")));
            attach.applyStyle();
            QVERIFY(hasInk(attach.icon().pixmap(attach.iconSize()).toImage(), QColor("#888888")));
            attach.setOnline(true);
            QVERIFY(hasInk(attach.icon().pixmap(attach.iconSize()).toImage(), accent));
            QCOMPARE(attach.iconSize(), emote.iconSize());
            ChatFormHeader header(settings, style);
            auto* search = header.findChild<QPushButton*>(QStringLiteral("searchButton"));
            QVERIFY(search);
            for (bool online : {false, true, false, true}) {
                header.updateCallButtons(online, false);
                QVERIFY(hasInk(search->icon().pixmap(search->iconSize()).toImage(), online ? accent : QColor("#888888")));
                header.reloadTheme();
                QVERIFY(hasInk(search->icon().pixmap(search->iconSize()).toImage(), online ? accent : QColor("#888888")));
            }
            header.forceCallButtonsDisabled();
            header.updateCallButtons(false, false);
            QVERIFY(hasInk(search->icon().pixmap(search->iconSize()).toImage(), QColor("#888888")));
            header.updateCallButtons(true, false);
            QVERIFY(hasInk(search->icon().pixmap(search->iconSize()).toImage(), accent));
            header.setMode(ChatFormHeader::Mode::None);
            header.updateCallButtons(false, false);
            QVERIFY(hasInk(search->icon().pixmap(search->iconSize()).toImage(), accent));
            const QColor input = style.controlThemeColors()->input;
            QVERIFY(input != QColor(Qt::white));
        }
    }
    style.setUiScale(1);
    style.setThemeColor(0, 0);
}

void TestStyle::darkOutlineEmphasisAndSearchStylesUseSharedRules()
{
    Style style;
    style.setThemeColor(1,1);
    QImage regular(240, 20, QImage::Format_ARGB32), emphasis(240,20,QImage::Format_ARGB32);
    regular.fill(Qt::transparent); emphasis.fill(Qt::transparent);
    { QPainter painter(&regular); painter.fillRect(regular.rect(), Style::darkOutlinePaintBrush(QRectF(regular.rect()))); }
    { QPainter painter(&emphasis); painter.fillRect(emphasis.rect(), Style::darkOutlinePaintBrush(QRectF(emphasis.rect()), true)); }
    QVERIFY(regular.pixelColor(10,10).lightness() + 50 < emphasis.pixelColor(10,10).lightness());
    QWidget searchContainer;
    QLineEdit search(&searchContainer);
    QToolButton filter(&searchContainer);
    style.applyContactSearchStyle(&search, &filter);
    QVERIFY(search.styleSheet().contains(Style::darkOutlineBrush(true)));
    QVERIFY(filter.styleSheet().contains(Style::darkOutlineBrush(true)));
    style.setUiScale(6);
    style.applyContactSearchStyle(&search, &filter);
    Style::ensureReadableControls(&searchContainer);
    QCOMPARE(search.height(), qRound(26 * Style::uiScaleFactor()));
    style.setUiScale(1);
    style.applyContactSearchStyle(&search, &filter);
    Style::ensureReadableControls(&searchContainer);
    QCOMPARE(search.height(), qRound(26 * Style::uiScaleFactor()));
    QCOMPARE(filter.height(), search.height());
    QWidget invitationHost;
    QPushButton invitation(&invitationHost), groupInvitation(&invitationHost);
    invitation.setText(QStringLiteral("1 个新好友请求"));
    groupInvitation.setText(QStringLiteral("1 个新群聊邀请"));
    invitation.setGeometry(0, 0, 180, 36);
    groupInvitation.setGeometry(0, 40, 180, 36);
    invitationHost.resize(180, 76);
    Style::applyInvitationBannerStyle(&invitation);
    Style::applyInvitationBannerStyle(&groupInvitation);
    QVERIFY(invitation.styleSheet().contains(QStringLiteral("#c93442")));
    QVERIFY(invitation.styleSheet().contains(QStringLiteral("#d63846")));
    QVERIFY(Style::contrastRatio(QColor("#c93442"), Qt::white) >= 4.5);
    QVERIFY(Style::contrastRatio(QColor("#d63846"), Qt::white) >= 4.5);
    invitationHost.show();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme, theme);
        style.ensureButtonShape(&invitation);
        style.ensureButtonShape(&groupInvitation);
        QCoreApplication::processEvents();
        for (auto* banner : {&invitation, &groupInvitation}) {
            const QImage rendered = banner->grab().toImage();
            QVERIFY(!rendered.isNull());
            QCOMPARE(rendered.pixelColor(10, rendered.height() / 2), QColor("#c93442"));
        }
    }
    style.setThemeColor(0, 0);
    for (const QColor bubble : {QColor("#eeeeee"), QColor("#1760ed")}) {
        const QColor card = style.replyCardBackground(bubble);
        QVERIFY(Style::contrastRatio(card, bubble) >= 1.2);
        QVERIFY(Style::contrastRatio(card, Style::replyCardTextColor(card)) >= 4.5);
    }
    style.setThemeColor(1, 1);
    const auto profile = style.themeControlStyleSheet(QStringLiteral("profile"));
    QVERIFY(profile.contains(QStringLiteral("#profileHero { border-color: ") + Style::darkOutlineBrush(true)));
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style.setThemeColor(theme,theme);
        const auto sheet = style.getStylesheet(QStringLiteral("chatForm/buttons.qss"), theme);
        const QStringList icons{QStringLiteral("searchSettingsButton.svg"), QStringLiteral("searchUpButton.svg"),
            QStringLiteral("searchDownButton.svg"), QStringLiteral("searchCalendarButton.svg"), QStringLiteral("searchHideButton.svg")};
        for (const auto& name : icons) {
            const QString path = style.getImagePath(QStringLiteral("chatForm/") + name, theme);
            QVERIFY2(sheet.contains(path), qPrintable(name));
            QFile image(path);
            QVERIFY(image.open(QIODevice::ReadOnly));
            QVERIFY2(image.readAll().toLower().contains(style.getColor(Style::ColorPalette::Action).name().toUtf8()), qPrintable(name));
        }
    }
    style.setThemeColor(0,0);
}

void TestStyle::darkActionSurfacesAndSwitchesShareDeepBlue()
{
    Style style;
    style.setUiScale(1);
    style.setThemeColor(1,1);
    QPushButton confirm, check, exportLog;
    confirm.setObjectName(QStringLiteral("betaConfirm"));
    check.setObjectName(QStringLiteral("checkUpdateButton"));
    exportLog.setObjectName(QStringLiteral("exportLogButton"));
    for (auto* button : {&confirm,&check,&exportLog}) button->setFixedSize(180,24);
    style.applyCapsuleButton(&confirm,true,true);
    for (auto* button : {&check,&exportLog}) {
        const auto selector=QStringLiteral("QPushButton#")+button->objectName();
        button->setStyleSheet(selector+QStringLiteral(" { background: #8BAEEA; border-radius:12px; }")
            +style.actionSurfaceStyleSheet(selector));
    }
    const auto rendered = [](QPushButton& button, int state) {
        button.setEnabled(state != 3);
        QStyleOptionButton option;
        option.initFrom(&button);
        option.state &= ~(QStyle::State_MouseOver | QStyle::State_Sunken | QStyle::State_HasFocus);
        if (state==1) option.state |= QStyle::State_MouseOver;
        if (state==2) option.state |= QStyle::State_Sunken;
        QImage image(button.size(),QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        button.style()->drawControl(QStyle::CE_PushButton,&option,&painter,&button);
        return image;
    };
    QColor normal;
    for (int state : {0,1,2,3}) {
        const auto baseline=rendered(confirm,state);
        for (auto* button : {&check,&exportLog}) {
            const auto image=rendered(*button,state);
            QCOMPARE(image.pixelColor(40,12),baseline.pixelColor(40,12));
            QCOMPARE(image.pixelColor(140,12),baseline.pixelColor(140,12));
        }
        const auto center=baseline.pixelColor(90,12);
        if(state==0) normal=center;
        if(state==1 || state==2) QVERIFY(center!=normal);
        if(state==3) QCOMPARE(center,Style::darkThemeColors().input);
        else QVERIFY(center.lightness()<130);
    }
    QPushButton standard(QStringLiteral("保存"));
    standard.setObjectName(QStringLiteral("standardSave"));
    standard.setFixedSize(180,24);
    standard.setStyleSheet(QStringLiteral("QPushButton#standardSave { background: #8BAEEA; border-radius: 12px; }"));
    standard.show();
    QCoreApplication::processEvents();
    const auto image=rendered(standard,0);
    const auto baseline=rendered(confirm,0);
    // 避开文字，比较普通按钮与共用胶囊按钮的实际渐变表面。
    QCOMPARE(image.pixelColor(30,8),baseline.pixelColor(30,8));
    const int initialLength=standard.styleSheet().size();
    for(int i=0;i<3;++i) {
        standard.resize(181,24); standard.resize(180,24);
        QCoreApplication::processEvents();
        QCOMPARE(standard.styleSheet().size(),initialLength);
    }
    ToggleSwitch toggle;
    const auto& colors=Style::darkThemeColors();
    toggle.setThemeColors(colors.canvas,colors.text,colors.accent);
    toggle.resize(80,28); toggle.setChecked(true); toggle.show();
    QCoreApplication::processEvents();
    const auto track=toggle.grab().toImage();
    const auto left=track.pixelColor(50,8);
    const auto right=track.pixelColor(57,8);
    QVERIFY(left!=right);
    QVERIFY(left.lightness()<130 && right.lightness()<130);
    const QString capture=qEnvironmentVariable("QTOX_DEEP_BLUE_CONTROL_CAPTURE_DIR");
    if(!capture.isEmpty()) {
        QDir().mkpath(capture);
        confirm.setEnabled(true); check.setEnabled(true); exportLog.setEnabled(true);
        confirm.setText(QStringLiteral("确定")); check.setText(QStringLiteral("检查更新")); exportLog.setText(QStringLiteral("导出日志"));
        confirm.show(); check.show(); exportLog.show();
        QCoreApplication::processEvents();
        QVERIFY(confirm.grab().save(capture+QStringLiteral("/confirm.png")));
        QVERIFY(check.grab().save(capture+QStringLiteral("/check.png")));
        QVERIFY(exportLog.grab().save(capture+QStringLiteral("/export.png")));
        QVERIFY(toggle.grab().save(capture+QStringLiteral("/toggle.png")));
    }
    style.setThemeColor(0,0);
    QVERIFY(style.actionSurfaceStyleSheet(QStringLiteral("QPushButton")).isEmpty());
}

void TestStyle::starNightThemeIsCompleteAndAdditive()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    Style style;
    for (int theme : {7, 8, 10, 11, 12, 13, 15, 16, 17}) {
        settings.setThemeColor(theme);
        QCOMPARE(settings.getThemeColor(),theme);
        style.setThemeColor(theme,theme);
        const auto& colors=*style.controlThemeColors();
        if (theme == 7) QCOMPARE(&colors, &Style::starNightThemeColors());
        if (theme == 8) QCOMPARE(&colors, &Style::phantomVioletThemeColors());
        QCOMPARE(style.controlThemeColors(),&colors);
        QVERIFY(style.isTintedTheme());
        QVERIFY(!Style::isLightColor(colors.canvas));
        QVERIFY(Style::isLightColor(colors.text));
        QCOMPARE(style.getColor(Style::ColorPalette::GroundBase),colors.canvas);
        QCOMPARE(style.getColor(Style::ColorPalette::CardBackground),colors.surface);
        QCOMPARE(style.getColor(Style::ColorPalette::CardBorder),colors.border);
        QCOMPARE(style.getColor(Style::ColorPalette::Action),colors.accent);
        QCOMPARE(QGuiApplication::palette().color(QPalette::HighlightedText),colors.text);
        QCOMPARE(Style::getThemePath(theme),Style::getThemePath(1));
        QFile resource(QStringLiteral(":/themes/dark/star-night.qss"));
        QVERIFY(resource.open(QIODevice::ReadOnly));
        const auto on=Style::toggleColors(colors.canvas,colors.accent,true,true);
        QCOMPARE(on.track,colors.accent);
        QCOMPARE(Style::toggleColors(colors.canvas,colors.accent,false,true).track,colors.border);
        for(int scale : {1,6}) {
            style.setUiScale(scale);
            LoginScreen login(settings.getPaths(),style,theme);
            login.show();
            QCoreApplication::processEvents();
            auto* left=login.findChild<QWidget*>(QStringLiteral("leftPanel"));
            auto* right=login.findChild<QWidget*>(QStringLiteral("rightPanel"));
            auto* input=login.findChild<QLineEdit*>(QStringLiteral("newUsername"));
            QVERIFY(left && right && input);
            QVERIFY(!Style::isLightColor(left->grab().toImage().pixelColor(3,3)));
            QCOMPARE(right->grab().toImage().pixelColor(3,3),colors.canvas);
            QCOMPARE(input->palette().color(QPalette::Base),colors.input);
            QPushButton action(QStringLiteral("确定"));
            style.applyCapsuleButton(&action,true,true);
            action.show();
            QCoreApplication::processEvents();
            const auto image=action.grab().toImage();
            QCOMPARE(Style::isLightColor(image.pixelColor(5,image.height()/2)), theme == 12 || theme == 13 || theme == 17);
            const QString capture=qEnvironmentVariable("QTOX_STAR_NIGHT_CAPTURE_DIR");
            if(!capture.isEmpty()) {
                QDir().mkpath(capture);
                QVERIFY(login.grab().save(capture+QStringLiteral("/night-%1-login-%2.png").arg(theme).arg(scale)));
                QVERIFY(action.grab().save(capture+QStringLiteral("/night-%1-action-%2.png").arg(theme).arg(scale)));
            }
        }
    }
    style.setUiScale(1);
    style.setThemeColor(0,0);
}

QTEST_MAIN(TestStyle)
#include "style_test.moc"
