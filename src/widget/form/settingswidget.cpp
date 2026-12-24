/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "settingswidget.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobilesettings.h"
#endif
#ifdef Q_OS_ANDROID
#include "src/widget/mobilepalette.h"
#include <QTimer>
#include <QComboBox>
#include <QTabBar>
#endif

#include "audio/audio.h"
#include "src/core/core.h"
#include "src/core/coreav.h"
#include "src/net/updatecheck.h"
#include "src/persistence/settings.h"
#include "src/video/camerasource.h"
#include "src/widget/contentlayout.h"
#include "src/widget/form/settings/aboutform.h"
#include "src/widget/form/settings/advancedform.h"
#include "src/widget/form/settings/avform.h"
#include "src/widget/form/settings/generalform.h"
#include "src/widget/form/settings/privacyform.h"
#include "src/widget/form/settings/userinterfaceform.h"
#include "src/widget/form/settings/verticalonlyscroller.h"
#include "src/widget/translator.h"
#include "src/widget/widget.h"

#include <QHash>
#include <QElapsedTimer>
#include "src/persistence/errorlogpath.h"
#include <QLabel>
#include <QRegularExpression>
#include <QTabWidget>
#include <QWindow>

#include <memory>

SettingsWidget::SettingsWidget(UpdateCheck& updateCheck, IAudioControl& audio, Core* core,
                               SmileyPack& smileyPack, CameraSource& cameraSource, Settings& settings,
                               Style& style, IMessageBoxManager& messageBoxManager,
                               Profile& profile, Widget* parent)
    : QWidget(parent, Qt::Window)
    , style{style}
    , settings{settings}
{
#ifdef Q_OS_ANDROID
    setProperty("qtoxMobileSurface", true);
#endif
    CoreAV* coreAV = core->getAv();
    IAudioSettings* audioSettings = &settings;
    IVideoSettings* videoSettings = &settings;

    setAttribute(Qt::WA_DeleteOnClose);

    bodyLayout = std::make_unique<QVBoxLayout>();

    settingsWidgets = std::make_unique<SettingsTabWidget>(this);
    settingsWidgets->setTabPosition(QTabWidget::North);
    bodyLayout->addWidget(settingsWidgets.get());

    // 设置页面按首次访问构建；关于页保留更新信号接收，不丢失后台检测结果。
    pageFactories[0] = [this, &settings, &style, parent]() -> std::unique_ptr<GenericForm> {
        auto form = std::make_unique<GeneralForm>(settings, style, this);
        connect(form.get(), &GeneralForm::updateIcons, parent, &Widget::updateIcons);
        return form;
    };
    pageFactories[1] = [this, &smileyPack, &settings, &style]() -> std::unique_ptr<GenericForm> {
        return std::make_unique<UserInterfaceForm>(smileyPack, settings, style, this);
    };
    pageFactories[2] = [this, core, &settings, &style, &profile, parent]() -> std::unique_ptr<GenericForm> {
        auto form = std::make_unique<PrivacyForm>(core, settings, style, profile);
        connect(form.get(), &PrivacyForm::clearAllReceipts, parent, &Widget::clearAllReceipts);
        return form;
    };
    pageFactories[3] = [&audio, coreAV, &cameraSource, audioSettings, videoSettings, &style, &settings]() -> std::unique_ptr<GenericForm> {
        auto form=std::make_unique<AVForm>(audio, coreAV, cameraSource, audioSettings, videoSettings, style);
        form->addVoiceChangerCard(settings);
        return form;
    };
    pageFactories[4] = [this, &settings, &style, &messageBoxManager, core, parent]() -> std::unique_ptr<GenericForm> {
        auto form = std::make_unique<AdvancedForm>(settings, style, messageBoxManager, core);
        advancedForm = form.get();
        advancedForm->updateRelayStatus(relayStatus);
        connect(advancedForm, &AdvancedForm::relayListRequested, parent, &Widget::onRelayClicked);
        return form;
    };
    auto about = std::make_unique<AboutForm>(updateCheck, core->getSelfId().toString(),
                                           settings.getPaths().getErrorLogDirPath(), style);
    connect(about.get(), &AboutForm::updateDownloadStarted, this, &SettingsWidget::updateDownloadStarted);
    connect(about.get(), &AboutForm::updateDownloadFinished, this, &SettingsWidget::updateDownloadFinished);
    connect(&updateCheck, &UpdateCheck::updateAvailable, this, [this, &updateCheck] {
        if (!updateCheck.isRollbackPending() && !updateCheck.isPendingUpdateSkipped()) {
            onUpdateAvailable();
        }
    });
    const auto clearUpdate = [this] {
        settingsWidgets->tabBar()->setProperty("update-available", false);
#ifdef Q_OS_ANDROID
        if (mobileCategory) { const int index = mobileCategory->count()-1; mobileCategory->setItemData(index, QVariant(), Qt::ForegroundRole); mobileCategory->setItemData(index, QVariant(), Qt::UserRole+101); mobileCategory->setProperty("qtoxAboutPending", false); mobileCategory->style()->unpolish(mobileCategory); mobileCategory->style()->polish(mobileCategory); }
#endif
        settingsWidgets->tabBar()->style()->unpolish(settingsWidgets->tabBar());
        settingsWidgets->tabBar()->style()->polish(settingsWidgets->tabBar());
        settingsWidgets->tabBar()->update();
    };
    connect(&updateCheck, &UpdateCheck::upToDate, this, clearUpdate);
    connect(&updateCheck, &UpdateCheck::updateChannelChanged, this, clearUpdate);
    cfgForms.back() = std::move(about);
#ifdef Q_OS_ANDROID
    MobileSettings::adapt(cfgForms.back().get());
#endif
    for (size_t i = 0; i < cfgForms.size(); ++i) {
        auto* page = new QWidget(settingsWidgets.get());
        auto* layout = new QVBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        if (cfgForms[i]) layout->addWidget(cfgForms[i].get());
        settingsWidgets->addTab(page, QString());
    }
    retranslateUi();
    connect(settingsWidgets.get(), &QTabWidget::currentChanged, this, [this](int index) {
        if (settingsWidgets->isVisible()) ensurePage(index);
#ifdef Q_OS_ANDROID
        QTimer::singleShot(0, this, [this, index] {
            if (index == settingsWidgets->currentIndex() && index >= 0
                && index < static_cast<int>(cfgForms.size()) && cfgForms[index])
                MobileSettings::applyInputMetrics(cfgForms[index].get(), MobilePalette::palette(this->style));
        });
#endif
    });

#ifdef Q_OS_ANDROID
    // 手机按类别进入单页，不再横向挤放六个桌面标签。
    mobileCategory=new QComboBox(this);auto* category=mobileCategory.data();category->setObjectName(QStringLiteral("mobileSettingsCategory"));category->setFixedHeight(40);category->setFrame(false);category->setProperty("qtoxManagedGeometryStyle",true);
    for(int i=0;i<settingsWidgets->count();++i)category->addItem(settingsWidgets->tabText(i));
    bodyLayout->insertWidget(0,category);settingsWidgets->tabBar()->hide();
    connect(category,&QComboBox::currentIndexChanged,settingsWidgets.get(),&QTabWidget::setCurrentIndex);
    connect(category, &QComboBox::currentIndexChanged, this, [this, category](int index) { category->setProperty("qtoxAboutPending", index == category->count()-1 && settingsWidgets->tabBar()->property("update-available").toBool()); category->style()->unpolish(category); category->style()->polish(category); });
    connect(settingsWidgets.get(),&QTabWidget::currentChanged,category,&QComboBox::setCurrentIndex);
#endif

    // 设置内容移入主窗口后，按实际标签页的可见状态刷新主题。
    style.connectThemeReload(settingsWidgets.get(), [this] { reloadTheme(); });
    reloadTheme();

    Translator::registerHandler([this] { retranslateUi(); }, this);
}

SettingsWidget::~SettingsWidget()
{
    Translator::unregister(this);
#ifdef Q_OS_ANDROID
    delete mobileCategory.data();
#endif
}

void SettingsWidget::setBodyHeadStyle(QString style)
{
    settingsWidgets->setStyle(QStyleFactory::create(style));
}

bool SettingsWidget::startPendingUpdateDownload()
{
    // AboutForm 构造后被 move 进 cfgForms 末位（showAbout() 正是用 count()-1
    // 定位它），这里保持同一取法，不另存裸指针。
    if (cfgForms.empty()) {
        return false;
    }
    auto* about = dynamic_cast<AboutForm*>(cfgForms.back().get());
    return about != nullptr && about->startPendingUpdateDownload();
}

void SettingsWidget::showAbout()
{
    settingsWidgets->setCurrentIndex(settingsWidgets->count() - 1);
}

void SettingsWidget::ensurePage(int index)
{
    if (index < 0 || index >= static_cast<int>(cfgForms.size()) || cfgForms[index]) return;
    if (!pageFactories[index]) return;
    QElapsedTimer elapsed;
    elapsed.start();
    cfgForms[index] = pageFactories[index]();
#ifdef Q_OS_ANDROID
    MobileSettings::adapt(cfgForms[index].get());
    MobileSettings::applyInputMetrics(cfgForms[index].get(),MobilePalette::palette(style));
#endif
    pageFactories[index] = {};
    settingsWidgets->widget(index)->layout()->addWidget(cfgForms[index].get());
    settingsWidgets->setTabText(index, cfgForms[index]->getFormName());
    qtoxDiagnosticEvent(QStringLiteral("界面性能"), QStringLiteral("首次构建设置页"),
        QStringLiteral("页面=%1，耗时=%2毫秒").arg(cfgForms[index]->getFormName()).arg(elapsed.elapsed()));
}

void SettingsWidget::showAdvanced()
{
    ensurePage(4);
    settingsWidgets->setCurrentIndex(4);
}

bool SettingsWidget::isShown() const
{
    if (settingsWidgets->isVisible()) {
        settingsWidgets->window()->windowHandle()->alert(0);
        return true;
    }

    return false;
}

void SettingsWidget::show(ContentLayout* contentLayout)
{
    ensurePage(settingsWidgets->currentIndex());
#ifdef Q_OS_ANDROID
    if (mobileCategory) {
        contentLayout->mainContent->layout()->addWidget(mobileCategory.data());
        mobileCategory->show();
    }
#endif
    auto* layout = contentLayout->mainContent->layout();
    if (layout->indexOf(settingsWidgets.get()) < 0)
        layout->addWidget(settingsWidgets.get());
    settingsWidgets->show();
}

void SettingsWidget::onUpdateAvailable()
{
    settingsWidgets->tabBar()->setProperty("update-available", true);
#ifdef Q_OS_ANDROID
    if (mobileCategory) { const int index = mobileCategory->count()-1; mobileCategory->setItemData(index, QColor("#d51f32"), Qt::ForegroundRole); mobileCategory->setItemData(index, QColor("#d51f32"), Qt::UserRole+101); mobileCategory->setProperty("qtoxAboutPending", mobileCategory->currentIndex() == index); mobileCategory->style()->unpolish(mobileCategory); mobileCategory->style()->polish(mobileCategory); }
#endif
    settingsWidgets->tabBar()->style()->unpolish(settingsWidgets->tabBar());
    settingsWidgets->tabBar()->style()->polish(settingsWidgets->tabBar());
}

void SettingsWidget::updateRelayStatus(int type)
{
    relayStatus = type;
    if (advancedForm != nullptr) {
        advancedForm->updateRelayStatus(type);
    }
}

void SettingsWidget::retranslateUi()
{
    const std::array<QString, 6> names{tr("通用"), tr("用户界面"), tr("隐私"), tr("音视频"), tr("网络"), tr("关于")};
    for (size_t i = 0; i < cfgForms.size(); ++i)
        settingsWidgets->setTabText(i, cfgForms[i] ? cfgForms[i]->getFormName() : names.at(i));
}

void SettingsWidget::reloadTheme()
{
    const QColor bgColor = style.getColor(Style::ColorPalette::GroundBase);
    const QColor textColor = style.getColor(Style::ColorPalette::MainText);
    const bool light = Style::isLightColor(bgColor);
    const QColor hoverBg = Style::themedInputBackground(bgColor);
    const QString scrollHandle = light ? QStringLiteral("#66404040") : QStringLiteral("#4dc8c8c8");
    const QString scrollHover = light ? QStringLiteral("#a0404040") : QStringLiteral("#80c8c8c8");
    const QString scrollPressed = light ? QStringLiteral("#cc404040") : QStringLiteral("#b3c8c8c8");

    const QColor cardColor = style.getColor(Style::ColorPalette::CardBackground);
    const QString cardBg = cardColor.name();
    const QColor ctrlBg = cardColor.isValid() && light
        ? cardColor.lighter(115) : bgColor;
    const QString ctrlBgName = ctrlBg.name();

    const int accentHue = (bgColor.saturation() > 10) ? bgColor.hue() : 210;
    QColor accentBorder;
    if (light) {
        accentBorder = QColor::fromHsl(accentHue, qMin(180, bgColor.saturation() + 60),
                                       qMin(130, bgColor.lightness() - 20));
    } else {
        accentBorder = QColor::fromHsl(accentHue, qMin(220, bgColor.saturation() * 2 + 80), 130);
    }

    if (style.isDarkTheme() || style.isTintedTheme()) accentBorder = style.controlThemeColors()->accent;
    const QString borderColor = accentBorder.name();
    const QString selBg = light ? bgColor.lighter(115).name() : bgColor.lighter(130).name();
    const QString unselBg = light ? bgColor.darker(108).name() : bgColor.lighter(115).name();
    const QString unselText = light ? "#666666" : "#aaaaaa";
    const QString cardBd = style.getColor(Style::ColorPalette::CardBorder).name();
    const QString titleColor = textColor.name();
    const QColor btnHL = style.getColor(Style::ColorPalette::GroundBase);
    const QColor btnCalc = light ? btnHL.darker(160) : btnHL.lighter(200);
    const QString btnBg = btnCalc.name();
    const QString btnHover = light ? bgColor.darker(130).name() : bgColor.lighter(175).name();
    const QString btnPressed = light ? bgColor.darker(160).name() : bgColor.lighter(125).name();

    const qreal s = Style::uiScaleFactor();
    settingsWidgets->setIconSize(QSize(qRound(16 * s), qRound(16 * s)));
    auto sz = [&s](int v) { return QString::number(qRound(v * s)); };
    auto px = [&s](int v) { return QString::number(qRound(v * s)) + "px"; };

    // 下拉弹窗高度由公用组件按实际选项计算，此处只提供主题样式。
    QString qss = QStringLiteral(
        "QTabWidget { background: %1; }"
        "QTabWidget::pane { border: none; padding: 0px; background: %1; }"
        "QTabBar::tab {"
        "  background: __TABBG__; color: __TABTXT__;"
        "  padding: __TABPAD__; margin: 0px;"
        "  border: 1px solid __BORDER__; border-bottom: none;"
        "  border-top-left-radius: 6px; border-top-right-radius: 6px;"
        "  min-width: __TABMINW__;"
        "  font-size: __FONTSZ__;"
        "}"
        "QTabBar::tab:hover { background: __HOVERBG__; color: __TXT__; }"
        "QTabBar::tab:selected { background: %1; color: __TXT__; border-bottom: 2px solid __ACTIVE__; }"
        "QGroupBox {"
        "  background: __CARD__; font-size: __FONTSZ__;"
        "  border: 1px solid __CARDBD__;"
        "  border-radius: 10px;"
        "}"
        "QGroupBox::title {"
        "  font-weight: bold;"
        "  color: __TITLE__; font-size: __FONTSZ__;"
        "}"
        "QAbstractSpinBox {"
        "  background: __CTRLBG__; color: __TXT__; border: 1px solid __BORDER__; border-radius: 8px;"
        "  padding: __CTRLPAD__; min-height: __CTRLH__; font-size: __FONTSZ__;"
        "}"
        "QAbstractSpinBox:hover { border-color: __ACTION__; background-color: __HOVERBG__; }"
        "QAbstractSpinBox:focus { border-color: __ACTION__; }"
        "QAbstractSpinBox:disabled { background: __TABBG__; color: __UNSEL__; border-color: __BORDER__; }"
        "QAbstractSpinBox::up-button, QAbstractSpinBox::down-button {"
        "  border: none; background: transparent; width: __SPINW__;"
        "}"
        "QAbstractSpinBox::up-arrow, QSpinBox::up-arrow, QDoubleSpinBox::up-arrow, QDateTimeEdit::up-arrow { image: url(\"__ARROWUP__\"); width: __ARROWSZ__; height: __ARROWSZ__; }"
        "QAbstractSpinBox::down-arrow, QSpinBox::down-arrow, QDoubleSpinBox::down-arrow, QDateTimeEdit::down-arrow { image: url(\"__ARROWDOWN__\"); width: __ARROWSZ__; height: __ARROWSZ__; }"
        "QLineEdit {"
        "  background: __CTRLBG__; color: __TXT__; border: 1px solid __BORDER__; border-radius: 8px;"
        "  padding: __CTRLPAD__; font-size: __FONTSZ__;"
        "}"
        "QLineEdit:hover, QLineEdit:focus { border-color: __ACTION__; background: __HOVERBG__; }"
        "QLineEdit:disabled { color: __UNSEL__; background: __TABBG__; border-color: __BORDER__; }"
        "QPushButton {"
        "  background: __BTNBG__; color: __TXT__;"
        "  border: 1px solid __BORDER__;"
        "  border-radius: __BTNRAD__; padding: __BTNPAD__; min-height: __BTNH__;"
        "  font-size: __FONTSZ__;"
        "}"
        "QPushButton:hover { background: __HOVERBG__; }"
        "QPushButton:pressed { background: __PRESSED__; }"
        "QPushButton:disabled { color: __UNSEL__; background: __TABBG__; }"
        "QPushButton:flat { background: transparent; border: none; padding: 0; min-height: 0; }"
        "QLabel { color: __TXT__; background: transparent; font-size: __FONTSZ__; }"
        "QCheckBox { color: __TXT__; spacing: 4px; font-size: __FONTSZ__; }"
        "QCheckBox::indicator { width: __CHKSZ__; height: __CHKSZ__; border-radius: 3px; border: 2px solid __BORDER__; }"
        "QCheckBox::indicator:checked { background: __ACTION__; border-color: __ACTION__; }"
        "QCheckBox:disabled { color: __UNSEL__; }"
        "QRadioButton { color: __TXT__; spacing: 4px; font-size: __FONTSZ__; }"
        "QRadioButton::indicator { width: __RADIOSZ__; height: __RADIOSZ__; border-radius: 7px; border: 2px solid __BORDER__; }"
        "QRadioButton::indicator:checked { background: __ACTION__; border-color: __ACTION__; }"
        "QComboBox { background: __CTRLBG__; color: __TXT__; border: 1px solid __BORDER__; border-radius: 8px; padding: __CTRLPAD__; font-size: __FONTSZ__; }"
        "QComboBox:hover { border-color: __ACTION__; }"
        "QComboBox::drop-down { border: none; width: __SPINW__; }"
        "QComboBox::down-arrow { image: url(\"__ARROWDOWN__\"); width: __ARROWSZ__; height: __ARROWSZ__; }"
        "QComboBox QAbstractItemView { padding: 0px; margin: 0px; border: 1px solid __BORDER__; background: __CARD__; color: __TXT__; font-size: __FONTSZ__; }"
        "QProgressBar { border-radius: 6px; background: __TABBG__; min-height: __PROGH__; max-height: __PROGH__; color: __TXT__; }"
        "QProgressBar::chunk { border-radius: 6px; background: __ACTION__; }"
        "QScrollArea { border: none; }"
        "QScrollBar:vertical { width: 4px; background: transparent; margin: 0; }"
        "QScrollBar::handle:vertical { background: __SCROLLHANDLE__; min-height: 30px; border-radius: 2px; margin: 0; }"
        "QScrollBar::handle:vertical:hover { background: __SCROLLHOVER__; }"
        "QScrollBar::handle:vertical:pressed { background: __SCROLLPRESSED__; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; background: transparent; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
        "QToolTip { background: __TIPBG__; color: __TIPTXT__; border: 1px solid __BORDER__; border-radius: 6px; padding: __TIPPAD__; font-size: __FONTSZ__; }"
    ).arg(bgColor.name());

    // 【性能优化】占位符一次性单遍替换：原来是 40 多次 QString::replace
    // 链式调用（每换一次主题/缩放都要重跑一遍，全是整串扫描+分配）。
    // 换成"一次正则扫描 + 哈希查表"，结果完全一致但快一个数量级
    {
        static const QRegularExpression tokenRe{QStringLiteral("__[A-Z0-9]+__")};
        const QHash<QString, QString> values{
            {QStringLiteral("__TABBG__"), unselBg},
            {QStringLiteral("__TABTXT__"), unselText},
            {QStringLiteral("__TABPAD__"), px(6) + " " + px(6)},
            {QStringLiteral("__BORDER__"), borderColor},
            {QStringLiteral("__TABMINW__"), px(34)},
            {QStringLiteral("__FONTSZ__"), px(13)},
            {QStringLiteral("__HOVERBG__"), hoverBg.name()},
            {QStringLiteral("__TXT__"), textColor.name()},
            {QStringLiteral("__ACTIVE__"), style.getColor(Style::ColorPalette::StatusActive).name()},
            {QStringLiteral("__CARD__"), cardBg},
            {QStringLiteral("__CARDBD__"), cardBd},
            {QStringLiteral("__TITLE__"), titleColor},
            {QStringLiteral("__CTRLBG__"), ctrlBgName},
            {QStringLiteral("__CTRLPAD__"), px(4) + " " + px(8)},
            {QStringLiteral("__CTRLH__"), px(22)},
            {QStringLiteral("__SPINW__"), px(22)},
            {QStringLiteral("__ARROWSZ__"), px(12)},
            {QStringLiteral("__BTNBG__"), btnBg},
            {QStringLiteral("__BTNRAD__"), px(16)},
            {QStringLiteral("__BTNPAD__"), px(4) + " " + px(16)},
            {QStringLiteral("__BTNH__"), px(26)},
            {QStringLiteral("__PRESSED__"), btnPressed},
            {QStringLiteral("__CHKSZ__"), px(16)},
            {QStringLiteral("__RADIOSZ__"), px(14)},
            {QStringLiteral("__PROGH__"), px(12)},
            {QStringLiteral("__SCROLLW__"), px(14)},
            {QStringLiteral("__SCROLLHANDLE__"), scrollHandle},
            {QStringLiteral("__SCROLLHOVER__"), scrollHover},
            {QStringLiteral("__SCROLLPRESSED__"), scrollPressed},
            {QStringLiteral("__TIPBG__"), light ? QColor(30, 30, 30).name() : QColor(230, 230, 230).name()},
            {QStringLiteral("__TIPTXT__"), light ? QColor(230, 230, 230).name() : QColor(30, 30, 30).name()},
            {QStringLiteral("__TIPPAD__"), px(5) + " " + px(8)},
            {QStringLiteral("__UNSEL__"), unselText},
            {QStringLiteral("__ACTION__"), style.getColor(Style::ColorPalette::Action).name()},
            {QStringLiteral("__HOVER__"), btnHover},
            {QStringLiteral("__ARROWUP__"), style.getImagePath("ui/spinUpArrow.svg", settings)},
            {QStringLiteral("__ARROWDOWN__"), style.getImagePath("ui/spinDownArrow.svg", settings)},
        };

        const QStringView view(qss);
        QString resolved;
        resolved.reserve(qss.size() + 2048);
        int last = 0;
        QRegularExpressionMatchIterator it = tokenRe.globalMatch(qss);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            resolved += view.mid(last, match.capturedStart() - last);
            resolved += values.value(match.captured(0), match.captured(0));
            last = match.capturedEnd();
        }
        resolved += view.mid(last);
        qss = resolved;
    }

    qss += Style::groupBoxGeometryStyleSheet();
    qss += style.themeControlStyleSheet(QStringLiteral("settings"));
    qss += QStringLiteral("QTabBar[update-available=\"true\"]::tab:last, QTabBar[update-available=\"true\"]::tab:last:selected { color: #d51f32; font-weight: bold; }");
    if (settingsWidgets->styleSheet() != qss) settingsWidgets->setStyleSheet(qss);
    Style::ensureReadableControls(settingsWidgets.get());
    style.applyToggleColors(settingsWidgets.get());
#ifdef Q_OS_ANDROID
    for(const auto& page:cfgForms)if(page)MobileSettings::applyInputMetrics(page.get(),MobilePalette::palette(style));
    if(auto* category=mobileCategory.data()){
        const auto colors=MobilePalette::palette(style);category->setPalette(colors);
        category->setFrame(false);
        category->setStyleSheet(QStringLiteral("QComboBox#mobileSettingsCategory{background:%1;color:%2;border:1px solid %3;border-radius:18px;padding:0 36px 0 12px;font-size:16px;min-height:0;}QComboBox#mobileSettingsCategory::drop-down{border:0;background:transparent;width:28px;}QComboBox#mobileSettingsCategory[qtoxAboutPending=\"true\"]{color:#d51f32;font-weight:bold;}").arg(colors.color(QPalette::Base).name(),colors.color(QPalette::Text).name(),colors.color(QPalette::Mid).name()));
        category->ensurePolished();category->setFixedHeight(40);MobileSettings::ensureRoundedClip(category,18);
    }
#endif

}
