#include "src/widget/notificationsounds.h"
#include "src/persistence/paths.h"
#include "src/widget/form/settings/toggleswitch.h"
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "userinterfaceform.h"

#include "ui_userinterfacesettings.h"

#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/persistence/smileypack.h"
#include "src/widget/form/settingswidget.h"
#include "src/widget/style.h"
#include "src/widget/tool/chatbackgroundselector.h"
#include "src/widget/tool/recursivesignalblocker.h"
#include "src/widget/translator.h"
#include "src/widget/widget.h"

#include <QDebug>
#include <QAbstractItemView>
#include <QColorDialog>
#include <QComboBox>
#include <QEvent>
#include <QFile>
#include <QFrame>
#include <QGroupBox>
#include <QGuiApplication>
#include <QSignalBlocker>
#include <QDir>
#include <QFileDialog>
#include <QFont>
#include <QFontInfo>
#include <QFontMetrics>
#include <QFormLayout>
#include <QListView>
#include <QMessageBox>
#include <QStyledItemDelegate>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScreen>
#include <QStyleFactory>
#include <QTime>
#include <QVector>
#include <QVBoxLayout>

/**
 * @class UserInterfaceForm
 *
 * This form contains all settings which change the UI appearance or behaviour.
 * It also contains the smiley configuration.
 */

// 禁用控件鼠标滚轮事件的过滤器（防止误触改变设置值）
class WheelBlocker : public QObject {
    Q_OBJECT
public:
    explicit WheelBlocker(QObject* parent) : QObject(parent) {}
protected:
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (event->type() == QEvent::Wheel) {
            return true;
        }
        return QObject::eventFilter(obj, event);
    }
};

#include "userinterfaceform.moc"

/**
 * @brief Constructor of UserInterfaceForm.
 * @param myParent Setting widget which will contain this form as tab.
 *
 * Restores all controls from the settings.
 */
UserInterfaceForm::UserInterfaceForm(SmileyPack& smileyPack_, Settings& settings_, Style& style_,
                                     SettingsWidget* myParent)
    : GenericForm(QPixmap(":/img/settings/general.png"), style_)
    , smileyPack{smileyPack_}
    , settings{settings_}
    , style{style_}
{
    parent = myParent;

    bodyUI = new Ui::UserInterfaceSettings;
    bodyUI->setupUi(this);
    style.applyCapsuleButton(bodyUI->uiScaleResetButton, true, true);

    // 【自定义】隐藏已弃用/失效的设置项：
    // - 多窗口模式（及从属于它的"不合并窗口"）不再提供
    // - "使用标识头像代替空白头像"已失效（兜底已硬编码为首字母头像），不再提供
    bodyUI->cbSeparateWindow->hide();
    bodyUI->cbDontGroupWindows->hide();
    bodyUI->cbShowIdenticons->hide();

    // block all child signals during initialization
    const RecursiveSignalBlocker signalBlocker(this);

    const int index = static_cast<int>(settings.getStylePreference());
    bodyUI->textStyleComboBox->setCurrentIndex(index);
    bodyUI->chatDisplayStyleBox->setCurrentIndex(static_cast<int>(settings.getChatDisplayStyle()));
    bodyUI->useBubbleMessagesBox->setChecked(settings.getChatLayoutStyle()
                                             == Settings::ChatLayoutStyle::Bubble);

    bodyUI->notify->setChecked(settings.getNotify());
    bodyUI->unreadFriendsOnTop->setChecked(settings.getUnreadFriendsOnTop());
    connect(bodyUI->unreadFriendsOnTop, &QAbstractButton::toggled,
            &settings, &Settings::setUnreadFriendsOnTop);
    bodyUI->incomingCallSound->setChecked(settings.getIncomingCallSound());
    bodyUI->showWindow->setChecked(settings.getShowWindow());
    bodyUI->showWindow->setEnabled(settings.getNotify());
    bodyUI->chatLogMaxTxt->setValue(settings.getChatMaxWindowSize());
    bodyUI->chatLogChunkTxt->setValue(settings.getChatWindowChunkSize());
    bodyUI->cbHidePostNullSuffix->setChecked(settings.getHidePostNullSuffix());
    bodyUI->chatMessageFontSize->setValue(settings.getChatMessageFontSize());
    connect(bodyUI->chatMessageFontSize, &QSpinBox::valueChanged,
            &settings, &Settings::setChatMessageFontSize);
    connect(&settings, &Settings::chatMessageFontSizeChanged, this, [this](int size) {
        const QSignalBlocker blocker(bodyUI->chatMessageFontSize);
        bodyUI->chatMessageFontSize->setValue(size);
    });



    bodyUI->cbConferencePosition->setChecked(settings.getConferencePosition());
    bodyUI->cbCompactLayout->setChecked(settings.getCompactLayout());
    bodyUI->cbSeparateWindow->setChecked(settings.getSeparateWindow());
    bodyUI->cbDontGroupWindows->setChecked(settings.getDontGroupWindows());
    bodyUI->cbDontGroupWindows->setEnabled(settings.getSeparateWindow());
    bodyUI->cbShowIdenticons->setChecked(settings.getShowIdenticons());

    bodyUI->useEmoticons->setChecked(settings.getUseEmoticons());
    for (auto entry : SmileyPack::listSmileyPacks())
        bodyUI->smileyPackBrowser->addItem(entry.first, entry.second);

    smileLabels = {bodyUI->smile1, bodyUI->smile2, bodyUI->smile3, bodyUI->smile4, bodyUI->smile5};

    const int currentPack = bodyUI->smileyPackBrowser->findData(settings.getSmileyPack());
    bodyUI->smileyPackBrowser->setCurrentIndex(currentPack);
    reloadSmileys();
    bodyUI->smileyPackBrowser->setEnabled(bodyUI->useEmoticons->isChecked());

    bodyUI->emoticonSize->setValue(settings.getEmojiFontPointSize());

    bodyUI->uiScaleSlider->setRange(Style::AutomaticUiScale, Style::MaximumUiScale);
    bodyUI->uiScaleSlider->setValue(settings.getUiScale());
    QStringList scaleLabels{tr("自动")};
    for (int level = 0; level <= Style::MaximumUiScale; ++level)
        scaleLabels << QString::number(qRound(Style::requestedUiScaleFactor(level) * 100)) + "%";
    bodyUI->uiScaleSlider->setTickLabels(scaleLabels);
    connect(bodyUI->uiScaleResetButton, &QPushButton::clicked, this, [this] {
        bodyUI->uiScaleSlider->setValue(Style::AutomaticUiScale);
    });
    updateUiScaleTooltip();
    bodyUI->uiScaleSlider->installEventFilter(new WheelBlocker(bodyUI->uiScaleSlider));
    // 深色主题下「界面大小」滑杆改用设置页开关同款蓝（浅色主题保持 .ui 里的原绿）
    applyUiScaleSliderColor();

    // 【自定义】Ctrl+滚轮缩放时同步滑块位置（阻塞信号避免循环触发）
    connect(&settings, &Settings::uiScaleChanged, this, [this](int value) {
        const QSignalBlocker blocker(bodyUI->uiScaleSlider);
        bodyUI->uiScaleSlider->setValue(value);
        updateUiScaleTooltip();
    });

    connect(&style, &Style::themeReload, this, &UserInterfaceForm::updateUiScaleTooltip);
    setupBubbleColorControls();
    bodyUI->cbContactCategoryTabs->setChecked(settings.getContactCategoryTabsHidden());
    connect(bodyUI->cbContactCategoryTabs, &ToggleSwitch::toggled, &settings,
            &Settings::setContactCategoryTabsHidden);
    connect(&settings, &Settings::contactCategoryTabsHiddenChanged, bodyUI->cbContactCategoryTabs,
            [this](bool hidden) {
                const QSignalBlocker blocker(bodyUI->cbContactCategoryTabs);
                bodyUI->cbContactCategoryTabs->setChecked(hidden);
            });
    setupGlobalChatBackgroundControls();
    // 六种事件共用选择和导入规则；关闭开关时沿用原有声音。
    const QString soundDir = settings.getPaths().getSettingsDirPath();
    auto* soundSwitch = new ToggleSwitch(tr("自定义通知声音"), bodyUI->newMessageGroup);
    soundSwitch->setChecked(NotificationSounds::enabled(soundDir));
    bodyUI->verticalLayout_10->addWidget(soundSwitch);
    auto* soundControls = new QWidget(bodyUI->newMessageGroup);
    auto* soundLayout = new QFormLayout(soundControls);
    soundLayout->setContentsMargins(0, 0, 0, 0);
    for (int i = 0; i < NotificationSounds::Count; ++i) {
        const auto event = static_cast<NotificationSounds::Event>(i);
        auto* row = new QWidget(soundControls);
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* choice = new QComboBox(row);
        choice->addItems({tr("默认声音"), tr("内置声音"), tr("本地声音")});
        choice->setCurrentIndex(NotificationSounds::mode(soundDir, event));
        auto* choose = new QPushButton(tr("选择文件"), row);
        layout->addWidget(choice, 1);
        layout->addWidget(choose);
        soundLayout->addRow(NotificationSounds::eventTitle(event), row);
        const auto importSound = [this, choice, soundDir, event] {
            const QString file = QFileDialog::getOpenFileName(this, tr("选择通知声音"), QDir::homePath(),
                tr("声音文件 (*.wav *.mp3 *.m4a *.aac *.ogg *.flac *.aiff *.caf);;所有文件 (*)"));
            if (file.isEmpty()) return false;
            QString error;
            if (!NotificationSounds::importFile(soundDir, event, file, &error)) {
                QMessageBox::warning(this, tr("无法使用声音"), error);
                return false;
            }
            const QSignalBlocker blocker(choice);
            choice->setCurrentIndex(2);
            return true;
        };
        connect(choice, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [choice, soundDir, event, importSound](int selectedIndex) {
            if (selectedIndex == 2 && !NotificationSounds::hasLocalSound(soundDir, event)) {
                if (!importSound()) {
                    const QSignalBlocker blocker(choice);
                    choice->setCurrentIndex(NotificationSounds::mode(soundDir, event));
                }
                return;
            }
            NotificationSounds::setMode(soundDir, event, selectedIndex);
        });
        connect(choose, &QPushButton::clicked, this, [importSound] { importSound(); });
    }
    bodyUI->verticalLayout_10->addWidget(soundControls);
    soundControls->setVisible(soundSwitch->isChecked());
    connect(soundSwitch, &ToggleSwitch::toggled, this, [soundDir, soundControls](bool checked) {
        NotificationSounds::setEnabled(soundDir, checked);
        soundControls->setVisible(checked);
    });

    eventsInit();
    Translator::registerHandler([this] { retranslateUi(); }, this);
}

void UserInterfaceForm::setupGlobalChatBackgroundControls()
{
    auto* group = new QGroupBox(tr("聊天背景"), bodyUI->scrollAreaWidgetContents);
    auto* layout = new QVBoxLayout(group);
    layout->setContentsMargins(9, 9, 9, 9);
    layout->setSpacing(8);

    globalChatBackgroundScope = new QComboBox(group);
    globalChatBackgroundScope->addItem(tr("全部好友"), 0);
    globalChatBackgroundScope->addItem(tr("全部群组"), 1);
    globalChatBackgroundSelector = new ChatBackgroundSelector(style, group);
    layout->addWidget(globalChatBackgroundScope);
    layout->addWidget(globalChatBackgroundSelector);

    // Insert before the bottom stretch so the card remains part of the settings scroll area.
    bodyUI->verticalLayout_4->insertWidget(bodyUI->verticalLayout_4->count() - 1, group);
    connect(globalChatBackgroundScope, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int) { refreshGlobalChatBackgroundSelection(); });
    connect(globalChatBackgroundSelector, &ChatBackgroundSelector::backgroundChanged, this,
            [this](const QString& path) {
                if (globalChatBackgroundScope->currentData().toInt() == 0) {
                    settings.setGlobalFriendChatBackground(path);
                } else {
                    settings.setGlobalGroupChatBackground(path);
                }
            });
    refreshGlobalChatBackgroundSelection();
}

void UserInterfaceForm::refreshGlobalChatBackgroundSelection()
{
    if (globalChatBackgroundSelector == nullptr || globalChatBackgroundScope == nullptr) {
        return;
    }
    const bool friends = globalChatBackgroundScope->currentData().toInt() == 0;
    globalChatBackgroundSelector->setBackground(
        friends ? settings.getGlobalFriendChatBackground() : settings.getGlobalGroupChatBackground());
}

UserInterfaceForm::~UserInterfaceForm()
{
    Translator::unregister(this);
    delete bodyUI;
}

// 不等待拖动停止：下一帧应用最新档位，连续输入只合并本帧的中间值。
void UserInterfaceForm::scheduleScaleApply(int value)
{
    m_pendingScaleValue = value;
    if (!m_scaleApplyTimer) {
        m_scaleApplyTimer = new QTimer(this);
        m_scaleApplyTimer->setSingleShot(true);
        m_scaleApplyTimer->setInterval(0);
        connect(m_scaleApplyTimer, &QTimer::timeout, this, [this] {
            const int value = m_pendingScaleValue;
            m_pendingScaleValue = -2;
            if (value >= Style::AutomaticUiScale) style.setUiScale(value);
        });
    }
    if (!m_scaleApplyTimer->isActive()) m_scaleApplyTimer->start();
}

void UserInterfaceForm::on_emoticonSize_editingFinished()
{
    settings.setEmojiFontPointSize(bodyUI->emoticonSize->value());
}

void UserInterfaceForm::on_uiScaleSlider_valueChanged(int value)
{
    settings.setUiScale(value);
    updateUiScaleTooltip();
    scheduleScaleApply(value);
}

void UserInterfaceForm::on_useEmoticons_stateChanged()
{
    settings.setUseEmoticons(bodyUI->useEmoticons->isChecked());
    bodyUI->smileyPackBrowser->setEnabled(bodyUI->useEmoticons->isChecked());
}

void UserInterfaceForm::on_textStyleComboBox_currentTextChanged()
{
    const auto styleType = static_cast<Settings::StyleType>(bodyUI->textStyleComboBox->currentIndex());
    settings.setStylePreference(styleType);
}

void UserInterfaceForm::on_chatDisplayStyleBox_currentIndexChanged(int index)
{
    settings.setChatDisplayStyle(static_cast<Settings::ChatDisplayStyle>(index));
}

void UserInterfaceForm::on_useBubbleMessagesBox_toggled(bool checked)
{
    settings.setChatLayoutStyle(checked ? Settings::ChatLayoutStyle::Bubble
                                        : Settings::ChatLayoutStyle::Simple);
}

// 【自定义】气泡背景色/文字颜色：在 bubbleFormLayout 中插入颜色选择按钮
void UserInterfaceForm::setupBubbleColorControls()
{
    auto* bubbleFormLayout = bodyUI->bubbleFormLayout;
    Q_ASSERT(bubbleFormLayout != nullptr);

    bubbleIncomingColorLabel = new QLabel(this);
    bubbleOutgoingColorLabel = new QLabel(this);
    bubbleIncomingTextColorLabel = new QLabel(this);
    bubbleOutgoingTextColorLabel = new QLabel(this);

    bubbleIncomingColorBtn = new QPushButton(this);
    bubbleOutgoingColorBtn = new QPushButton(this);
    bubbleIncomingTextColorBtn = new QPushButton(this);
    bubbleOutgoingTextColorBtn = new QPushButton(this);

    bubbleIncomingColorBtn->setCursor(Qt::PointingHandCursor);
    bubbleOutgoingColorBtn->setCursor(Qt::PointingHandCursor);
    bubbleIncomingTextColorBtn->setCursor(Qt::PointingHandCursor);
    bubbleOutgoingTextColorBtn->setCursor(Qt::PointingHandCursor);
    bubbleIncomingColorBtn->setToolTip(tr("点击选择收到的消息气泡的背景颜色。"));
    bubbleOutgoingColorBtn->setToolTip(tr("点击选择自己消息气泡的背景颜色。"));
    bubbleIncomingTextColorBtn->setToolTip(tr("点击选择收到的消息的文字颜色。"));
    bubbleOutgoingTextColorBtn->setToolTip(tr("点击选择自己消息的文字颜色。"));

    bubbleResetBtn = new QPushButton(this);
    bubbleResetBtn->setCursor(Qt::PointingHandCursor);
    bubbleResetBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    bubbleResetBtn->setToolTip(tr("将所有气泡相关颜色恢复为主题默认。"));
    for (auto* button : {bubbleIncomingColorBtn, bubbleOutgoingColorBtn, bubbleIncomingTextColorBtn,
                         bubbleOutgoingTextColorBtn, bubbleResetBtn})
        button->setProperty("qtoxCapsuleOutline", true);

    // row 0 = useBubbleMessagesBox（.ui 中已有），从 row 1 开始插入
    bubbleFormLayout->insertRow(1, bubbleIncomingColorLabel, bubbleIncomingColorBtn);
    bubbleFormLayout->insertRow(2, bubbleOutgoingColorLabel, bubbleOutgoingColorBtn);
    bubbleFormLayout->insertRow(3, bubbleIncomingTextColorLabel, bubbleIncomingTextColorBtn);
    bubbleFormLayout->insertRow(4, bubbleOutgoingTextColorLabel, bubbleOutgoingTextColorBtn);
    bubbleFormLayout->insertRow(5, Q_NULLPTR, bubbleResetBtn);

    connect(bubbleIncomingColorBtn, &QPushButton::clicked, this,
            &UserInterfaceForm::on_bubbleIncomingColorBtn_clicked);
    connect(bubbleOutgoingColorBtn, &QPushButton::clicked, this,
            &UserInterfaceForm::on_bubbleOutgoingColorBtn_clicked);
    connect(bubbleIncomingTextColorBtn, &QPushButton::clicked, this,
            &UserInterfaceForm::on_bubbleIncomingTextColorBtn_clicked);
    connect(bubbleOutgoingTextColorBtn, &QPushButton::clicked, this,
            &UserInterfaceForm::on_bubbleOutgoingTextColorBtn_clicked);
    connect(bubbleResetBtn, &QPushButton::clicked, this,
            &UserInterfaceForm::on_bubbleResetBtn_clicked);

    connect(&settings, &Settings::bubbleIncomingColorChanged, this,
            [this](const QColor&) { updateBubbleColorButtons(); });
    connect(&settings, &Settings::bubbleOutgoingColorChanged, this,
            [this](const QColor&) { updateBubbleColorButtons(); });
    connect(&settings, &Settings::bubbleIncomingTextColorChanged, this,
            [this](const QColor&) { updateBubbleColorButtons(); });
    connect(&settings, &Settings::bubbleOutgoingTextColorChanged, this,
            [this](const QColor&) { updateBubbleColorButtons(); });

    updateBubbleColorButtons();
}

void UserInterfaceForm::updateBubbleColorButtons()
{
    bubbleIncomingColorLabel->setText(tr("气泡颜色（收到）："));
    bubbleOutgoingColorLabel->setText(tr("气泡颜色（发出）："));
    bubbleIncomingTextColorLabel->setText(tr("文字颜色（收到）："));
    bubbleOutgoingTextColorLabel->setText(tr("文字颜色（发出）："));
    bubbleResetBtn->setText(tr("恢复气泡颜色为主题默认"));

    const auto refreshButton = [&](QPushButton* btn, const QColor& color) {
        btn->setText(color.isValid() ? color.name() : tr("默认"));
        btn->setProperty("qtoxCapsuleColor", color);
        style.applyCapsuleButton(btn, false, false);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    };

    refreshButton(bubbleIncomingColorBtn, settings.getBubbleIncomingColor());
    refreshButton(bubbleOutgoingColorBtn, settings.getBubbleOutgoingColor());
    refreshButton(bubbleIncomingTextColorBtn, settings.getBubbleIncomingTextColor());
    refreshButton(bubbleOutgoingTextColorBtn, settings.getBubbleOutgoingTextColor());
    style.applyCapsuleButton(bubbleResetBtn, false, false);
    bubbleResetBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void UserInterfaceForm::reloadTheme()
{
    applySpinBoxTheming(style);
    updateBubbleColorButtons();
    applyUiScaleSliderColor();
}

/**
 * @brief 「界面大小」滑杆配色：深色主题用设置页开关按钮同款蓝，浅色主题保持 .ui 里的原绿色
 *
 * .ui 中该滑杆样式是写死的绿色渐变（所有主题通用），因此这里在运行期按主题重建：
 * 深色 → 蓝（与设置页 ToggleSwitch 开启态同色），浅色 → 原绿色（一个值都不变）。
 */
void UserInterfaceForm::applyUiScaleSliderColor()
{
    if (bodyUI == nullptr || bodyUI->uiScaleSlider == nullptr) {
        return;
    }

    bodyUI->uiScaleSlider->setMinimumHeight(bodyUI->uiScaleSlider->sizeHint().height());

    // 浅色主题沿用 .ui 里的原绿色（深色主题才换蓝）
    QColor c1(0x3d, 0xa3, 0x5a);
    QColor c2(0x5c, 0xb8, 0x6c);
    QColor c3(0x2e, 0x80, 0x46);
    QColor c4(0x3d, 0xa3, 0x5a);
    if (style.isTintedTheme()) {
        const auto& colors = *style.controlThemeColors();
        c1 = colors.accent;
        c2 = colors.accentHover;
        c3 = colors.accentPressed;
        c4 = colors.accentSoft;
    } else if (!Style::isLightColor(style.getColor(Style::ColorPalette::GroundBase))) {
        c1 = style.darkSchemeAccent();
        c2 = c1.lighter(118);
        c3 = c1.darker(130);
        c4 = c1;
    }

    bodyUI->uiScaleSlider->setStyleSheet(Style::scaleStyleSheet(QStringLiteral(
        "QSlider::groove:horizontal {"
        "    border: none;"
        "    height: 6px;"
        "    background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %1, stop:1 %2);"
        "    border-radius: 3px;"
        "}"
        "QSlider::handle:horizontal {"
        "    background: #FFFFFF;"
        "    border: 2px solid %1;"
        "    width: 16px;"
        "    height: 16px;"
        "    margin: -6px 0;"
        "    border-radius: 8px;"
        "}"
        "QSlider::sub-page:horizontal {"
        "    background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %3, stop:1 %1);"
        "    border-radius: 3px;"
        "}"
        "QSlider::add-page:horizontal {"
        "    background: rgba(%4, 80);"
        "    border-radius: 3px;"
        "}"
        "QSlider::tick marks down:horizontal { margin-top: 2px; }"
    ).arg(c1.name(), c2.name(), c3.name(),
         QStringLiteral("%1,%2,%3").arg(c1.red()).arg(c1.green()).arg(c1.blue())), Style::uiScaleFactor()));
}

void UserInterfaceForm::on_bubbleIncomingColorBtn_clicked()
{
    const QColor current = settings.getBubbleIncomingColor();
    const QColor themeDefault = style.getBaseColor(Style::ColorPalette::ChatBubbleIncoming);
    const QColor color = QColorDialog::getColor(current.isValid() ? current : themeDefault, this,
                                                tr("选择收到的消息的气泡颜色"));
    if (color.isValid()) {
        settings.setBubbleIncomingColor(color);
    }
}

void UserInterfaceForm::on_bubbleOutgoingColorBtn_clicked()
{
    const QColor current = settings.getBubbleOutgoingColor();
    const QColor themeDefault = style.getBaseColor(Style::ColorPalette::ChatBubbleOutgoing);
    const QColor color = QColorDialog::getColor(current.isValid() ? current : themeDefault, this,
                                                tr("选择发出的消息的气泡颜色"));
    if (color.isValid()) {
        settings.setBubbleOutgoingColor(color);
    }
}

void UserInterfaceForm::on_bubbleIncomingTextColorBtn_clicked()
{
    const QColor current = settings.getBubbleIncomingTextColor();
    const QColor themeDefault = style.getBaseColor(Style::ColorPalette::ChatBubbleIncomingText);
    const QColor color = QColorDialog::getColor(current.isValid() ? current : themeDefault, this,
                                                tr("选择收到的消息的文字颜色"));
    if (color.isValid()) {
        settings.setBubbleIncomingTextColor(color);
    }
}

void UserInterfaceForm::on_bubbleOutgoingTextColorBtn_clicked()
{
    const QColor current = settings.getBubbleOutgoingTextColor();
    const QColor themeDefault = style.getBaseColor(Style::ColorPalette::ChatBubbleOutgoingText);
    const QColor color = QColorDialog::getColor(current.isValid() ? current : themeDefault, this,
                                                tr("选择发出的消息的文字颜色"));
    if (color.isValid()) {
        settings.setBubbleOutgoingTextColor(color);
    }
}

void UserInterfaceForm::on_bubbleResetBtn_clicked()
{
    settings.setBubbleIncomingColor(QColor());
    settings.setBubbleOutgoingColor(QColor());
    settings.setBubbleIncomingTextColor(QColor());
    settings.setBubbleOutgoingTextColor(QColor());
}

void UserInterfaceForm::on_smileyPackBrowser_currentIndexChanged(int index)
{
    const QString filename = bodyUI->smileyPackBrowser->itemData(index).toString();
    settings.setSmileyPack(filename);
    reloadSmileys();
}

/**
 * @brief Reload smileys and size information.
 */
void UserInterfaceForm::reloadSmileys()
{
    const QList<QStringList> emoticons = smileyPack.getEmoticons();

    // sometimes there are no emoticons available, don't crash in this case
    if (emoticons.isEmpty()) {
        qDebug() << "reloadSmileys: No emoticons found";
        return;
    }

    QStringList smileys;
    for (const auto& emoticon : emoticons) {
        smileys.push_back(emoticon.first());
    }

    emoticonsIcons.clear();
    const QSize size(18, 18);
    for (int i = 0; i < smileLabels.size(); ++i) {
        const std::shared_ptr<QIcon> icon = smileyPack.getAsIcon(smileys[i]);
        emoticonsIcons.append(icon);
        smileLabels[i]->setPixmap(icon->pixmap(size));
        smileLabels[i]->setToolTip(smileys[i]);
    }

    // set maximum size of emoji
    auto geometry = QGuiApplication::primaryScreen()->geometry();
    // 8 is the count of row and column in emoji's in widget
    const int sideSize = 8;
    const int maxSide = qMin(geometry.height() / sideSize, geometry.width() / sideSize);
    const QSize maxSize(maxSide, maxSide);

    const QSize actualSize = emoticonsIcons.first()->actualSize(maxSize);
    bodyUI->emoticonSize->setMaximum(actualSize.width());
}

void UserInterfaceForm::on_notify_stateChanged()
{
    settings.setNotify(bodyUI->notify->isChecked());
    bodyUI->showWindow->setEnabled(settings.getNotify());
    settings.saveGlobal();
}

void UserInterfaceForm::on_incomingCallSound_stateChanged()
{
    settings.setIncomingCallSound(bodyUI->incomingCallSound->isChecked());
    settings.saveGlobal();
}

void UserInterfaceForm::on_showWindow_stateChanged()
{
    settings.setShowWindow(bodyUI->showWindow->isChecked());
    settings.saveGlobal();
}













void UserInterfaceForm::on_cbCompactLayout_stateChanged()
{
    settings.setCompactLayout(bodyUI->cbCompactLayout->isChecked());
}

void UserInterfaceForm::on_cbSeparateWindow_stateChanged()
{
    const bool checked = bodyUI->cbSeparateWindow->isChecked();
    bodyUI->cbDontGroupWindows->setEnabled(checked);
    settings.setSeparateWindow(checked);
}

void UserInterfaceForm::on_cbDontGroupWindows_stateChanged()
{
    settings.setDontGroupWindows(bodyUI->cbDontGroupWindows->isChecked());
}

void UserInterfaceForm::on_cbConferencePosition_stateChanged()
{
    settings.setConferencePosition(bodyUI->cbConferencePosition->isChecked());
}

void UserInterfaceForm::on_cbShowIdenticons_stateChanged()
{
    settings.setShowIdenticons(bodyUI->cbShowIdenticons->isChecked());
}

/**
 * @brief Retranslate all elements in the form.
 */
void UserInterfaceForm::retranslateUi()
{
    // Block signals during translation to prevent settings change
    const RecursiveSignalBlocker signalBlocker{this};

    bodyUI->retranslateUi(this);
    updateUiScaleTooltip();

    // Restore text style index once translation is complete
    bodyUI->textStyleComboBox->setCurrentIndex(static_cast<int>(settings.getStylePreference()));
    bodyUI->chatDisplayStyleBox->setCurrentIndex(static_cast<int>(settings.getChatDisplayStyle()));
    bodyUI->useBubbleMessagesBox->setChecked(settings.getChatLayoutStyle()
                                             == Settings::ChatLayoutStyle::Bubble);

    // 【自定义】气泡背景色：切换语言后刷新按钮/标签文案
    if (bubbleIncomingColorLabel != nullptr) {
        updateBubbleColorButtons();
    }
}



void UserInterfaceForm::on_cbHidePostNullSuffix_stateChanged()
{
    settings.setHidePostNullSuffix(bodyUI->cbHidePostNullSuffix->isChecked());
}

void UserInterfaceForm::on_chatLogChunkTxt_valueChanged(int value)
{
    settings.setChatWindowChunkSize(value);
}



void UserInterfaceForm::on_chatLogMaxTxt_valueChanged(int value)
{
    // Chunk size should not be very close to the maximum size.
    bodyUI->chatLogChunkTxt->setMaximum(value - 20);
    settings.setChatMaxWindowSize(value);
}

void UserInterfaceForm::updateUiScaleTooltip()
{
    const int level = settings.getUiScale();
    const int actual = qRound(Style::uiScaleFactor() * 100);
    const QString description = level == Style::AutomaticUiScale
        ? tr("自动适配，当前 %1%").arg(actual)
        : tr("界面大小：%1%").arg(actual);
    bodyUI->uiScaleSlider->setToolTip(description);
    bodyUI->uiScaleSlider->setAccessibleDescription(description);
}
