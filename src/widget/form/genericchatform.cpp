#include <limits>
#include "src/persistence/errorlogpath.h"
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "genericchatform.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobileholdbutton.h"
#include "src/widget/mobile/mobilenavigationbutton.h"
#include "src/widget/mobile/mobileemojipicker.h"
#include "src/widget/mobilepalette.h"
#include <QGuiApplication>
#include <QInputMethod>
#endif
#include "src/widget/voicerecorder.h"
#include <QToolTip>
#include "src/widget/tool/chatcontrolappearance.h"
#include "src/widget/tool/composerheightcontroller.h"
#include "src/widget/tool/pinnedmessagestore.h"
#include "src/widget/tool/chatbackgroundlayer.h"
#include "src/widget/tool/popupwindowshape.h"
#include "src/widget/tool/roundedinputsurface.h"
#include "src/widget/roundedframe.h"

#include "src/widget/menu/contextmenu.h"

#include "src/widget/forward/forwarddialog.h"
#include "src/widget/forward/forwardentry.h"
#include "src/widget/forward/forwardtargets.h"

#include "src/chatlog/chatwidget.h"
#include "src/chatlog/content/filetransferwidget.h"
#include "src/chatlog/content/timestamp.h"
#include "src/core/receiptnum.h"
#include "src/conferencelist.h"
#include "src/core/core.h"
#include "src/core/corefile.h"
#include "src/friendlist.h"
#include "src/model/conference.h"
#include "src/model/friend.h"
#include "src/model/networkqualitymonitor.h"
#include "src/model/status.h"
#include "src/net/friendcontrolprotocol.h"
#include "src/persistence/settings.h"
#include "src/persistence/smileypack.h"
#include "src/persistence/messageeditmanager.h"
#include "src/model/voicemessagerecall.h"
#include "src/persistence/messageattachmentcleanup.h"
#include "src/persistence/history.h"
#include "src/widget/chatformheader.h"
#include "src/widget/contentdialog.h"
#include "src/widget/contentlayout.h"
#include "src/widget/emoticonswidget.h"
#include "src/widget/flowlayout.h"
#include "src/widget/form/chatform.h"
#include "src/widget/form/loadhistorydialog.h"
#include "src/widget/searchform.h"
#include "src/widget/style.h"
#include "src/widget/tool/attachmenubutton.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "util/errorlog.h"
#include "src/widget/tool/chattextedit.h"
#include "src/widget/tool/flyoutoverlaywidget.h"
#include "src/widget/translator.h"
#include "src/widget/widget.h"
#include "src/model/chatmanager.h"
#include "src/model/conferencemessagedispatcher.h"
#include "src/persistence/favoritesmanager.h"
#include "src/platform/crashdiagnostics.h"
#include "util/ziparchive.h"
#include "util/display.h"

#include "src/chatlog/textformatter.h"

#include <QClipboard>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QFutureWatcher>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QImageWriter>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QAction>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollArea>
#ifdef Q_OS_ANDROID
#include <QScroller>
#endif
#include <QStackedWidget>
#include <QSplitter>
#include <QSplitterHandle>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QSettings>
#include <QStyle>
#include <QStringBuilder>
#include <QScrollBar>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGlobal>
#include <functional>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#endif

#ifdef SPELL_CHECKING
#include <sonnet/spellcheckdecorator.h>
#endif

/**
 * @class GenericChatForm
 * @brief Parent class for all chat forms. It's provide the minimum required UI
 * elements and methods to work with chat messages.
 */

namespace {
#define CRASH_LOG(msg) qtoxDiagnosticTrace("chat", "%s", msg)
// FILE_FLYOUT_SIZE 已弃用
const short FOOT_BUTTONS_SPACING = 2;
#ifdef Q_OS_ANDROID
const short MESSAGE_EDIT_HEIGHT = 48;
#else
const short MESSAGE_EDIT_HEIGHT = 38;
#endif
// 锚点尺寸：下三角, 略扁(24x16)。三角形比正方块更像"这里可以展开"的下拉提示。

const short RECORDING_BAR_HEIGHT = 32;
const short MAIN_FOOT_LAYOUT_SPACING = 5;
const QString FONT_STYLE[]{"normal", "italic", "oblique"};

/**
 * @brief Creates CSS style string for needed class with specified font
 * @param font Font that needs to be represented for a class
 * @param name Class name
 * @return Style string
 */
QString fontToCss(const QFont& font, const QString& name)
{
    const QString result{"%1{"
                         "font-family: \"%2\"; "
                         "font-size: %3; "
                         "font-style: \"%4\"; "
                         "font-weight: normal;}"};
    const QString size = font.pixelSize() > 0
        ? QString::number(font.pixelSize()) + QStringLiteral("px")
        : QString::number(font.pointSizeF()) + QStringLiteral("pt");
    return result.arg(name).arg(font.family()).arg(size).arg(FONT_STYLE[font.style()]);
}
} // namespace


/**
 * @brief Searches for name (possibly alias) of someone with specified public key among all of your
 * friends or conferences you are participated
 * @param pk Searched public key
 * @return Name or alias of someone with such public key, or public key string representation if no
 * one was found
 */
QString GenericChatForm::resolveToxPk(const ToxPk& pk)
{
    if (pk == core.getSelfPublicKey()) {
        return core.getUsername();
    }

    Friend* f = friendList.findFriend(pk);
    if (f != nullptr) {
        return f->getDisplayedName();
    }

    for (Conference* it : conferenceList.getAllConferences()) {
        QString res = it->resolveToxPk(pk);
        if (!res.isEmpty()) {
            return res;
        }
    }

    return pk.toString();
}

namespace {
const QString STYLE_PATH = QStringLiteral("chatForm/buttons.qss");
}

namespace {

template <class T, class Fun>
QPushButton* createButton(const QString& name, T* self, Fun onClickSlot, Settings& settings, Style& style)
{
    auto* btn = new QPushButton();
    btn->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    btn->setObjectName(name);
    btn->setStyleSheet(style.getStylesheet(STYLE_PATH, settings));
    QObject::connect(btn, &QPushButton::clicked, self, onClickSlot);
    return btn;
}

} // namespace

GenericChatForm::GenericChatForm(const Core& core_, const Chat* chat_, IChatLog& chatLog_,
                                 IMessageDispatcher& messageDispatcher_, DocumentCache& documentCache,
                                 SmileyPack& smileyPack_, Settings& settings_, Style& style_,
                                 IMessageBoxManager& messageBoxmanager_, FriendList& friendList_,
                                 ConferenceList& conferenceList_, Profile& profile_, QWidget* parent_)
    : QWidget(parent_, Qt::Window)
    , core{core_}
    , audioInputFlag(false)
    , audioOutputFlag(false)
    , chatLog(chatLog_)
    , chat(chat_)
    , messageDispatcher(messageDispatcher_)
    , smileyPack{smileyPack_}
    , settings{settings_}
    , style{style_}
    , messageBoxManager{messageBoxmanager_}
    , profile{profile_}
    , friendList{friendList_}
    , conferenceList{conferenceList_}
    , isRecording(false)
{
    CRASH_DIAG_LOG("GenericChatForm ctor START");
    CRASH_LOG("GenericChatForm ctor START");
    curRow = 0;
    CRASH_DIAG_LOG("GenericChatForm ctor: before setAcceptDrops");
    // 【自定义】聊天窗体整体接受外部文件拖拽（拖到消息区/空白区都可发送文件）
    setAcceptDrops(true);
    headWidget = new ChatFormHeader(settings, style);
    searchForm = new SearchForm(settings, style);
    CRASH_DIAG_LOG("GenericChatForm ctor: before new ChatWidget");
    chatWidget = new ChatWidget(chatLog_, core, core.getCoreFile(), documentCache, smileyPack,
                                settings, style, messageBoxManager, this);
    CRASH_DIAG_LOG("GenericChatForm ctor: after new ChatWidget");
    // 头像模式：提供发送者头像加载（真实头像，无则 identicon 兜底），并随设置变化重渲染
    // 【自定义修改】群聊里按群内显示名加载头像，避免非好友成员名字为空导致"?"
    chatWidget->setAvatarProvider([this](const ToxPk& pk) {
        const QString displayName = chat->getDisplayedName(pk);
        return profile.loadAvatar(pk, displayName);
    });
    // 头像更新只换图元中的图片，单聊和群聊共用，不清空消息或拉动滚动条。
    connect(&profile, &Profile::friendAvatarChanged, chatWidget, &ChatWidget::refreshAvatars);
    connect(&profile, &Profile::friendAvatarRemoved, chatWidget, &ChatWidget::refreshAvatars);
    connect(&settings, &Settings::chatDisplayStyleChanged, chatWidget, &ChatWidget::reloadMessages);
    connect(&settings, &Settings::chatLayoutStyleChanged, chatWidget, &ChatWidget::reloadMessages);
    searchForm->hide();

    // settings
    connect(&settings, &Settings::emojiFontPointSizeChanged, chatWidget, &ChatWidget::forceRelayout);

    msgEdit = new ChatTextEdit(this);
    // 【自定义】绑定主题样式：输入框右键菜单跟随主题取色
    msgEdit->setChatStyle(style);
    // 【自定义】发送键模式：Ctrl+Enter 发送 / Enter 发送
    msgEdit->setCtrlEnterToSend(settings.getCtrlEnterToSend());
    connect(&settings, &Settings::ctrlEnterToSendChanged, this, [this](bool enabled) {
        msgEdit->setCtrlEnterToSend(enabled);
    });
    // 【输入优化】禁用 Sonnet 拼写检查：每次按键全篇扫词典是打字卡顿头号元凶，
    // 对中文输入几乎无效；如需启用请手动取消下方注释。
    // #ifdef SPELL_CHECKING
    //     if (settings.getSpellCheckingEnabled()) {
    //         decorator = new Sonnet::SpellCheckDecorator(msgEdit);
    //     }
    // #endif

    // 合并按钮：默认显示麦克风，有文本时切换为发送图标
    actionButton = createButton("actionButton", this, &GenericChatForm::onActionButtonClicked, settings, style);
    actionButton->setText(QString());
    actionButton->setToolTip(tr("麦克风"));
    actionButton->setCheckable(true);
    // 初始设置为 mic 模式
    actionButton->setProperty("micMode", true);
    actionButton->setStyleSheet(style.getStylesheet(STYLE_PATH, settings));
    actionButton->setFixedSize(36, 36);
    actionButton->setIconSize(QSize(26, 26));                              // 与文件按钮一样大小

#ifdef Q_OS_ANDROID
    actionButton->setCheckable(false);
    actionButton->setFocusPolicy(Qt::NoFocus);
    actionButton->setProperty("micMode",false);
#endif

    emoteButton =
        createButton("emoteButton", this, &GenericChatForm::onEmoteButtonClicked, settings, style);
    emoteButton->setFixedSize(36, 36);
    emoteButton->setIconSize(QSize(26, 26));
    emoteButton->setCursor(Qt::PointingHandCursor);

    // 【公用组件】附件按钮：点击在按钮上方弹菜单（截图 / 附件▸发送文件·发送文件夹），
    // 截图原按钮收纳进此菜单，具体动作由单聊/群聊各自接管
    attachMenuButton = new AttachMenuButton(settings, style, this);
    connect(attachMenuButton, &AttachMenuButton::screenshotRequested, this,
            &GenericChatForm::onScreenshotClicked);
    connect(attachMenuButton, &AttachMenuButton::attachFilesRequested, this,
            &GenericChatForm::onAttachFilesClicked);
    connect(attachMenuButton, &AttachMenuButton::attachFolderRequested, this,
            &GenericChatForm::onAttachFolderClicked);

    // 录音浮层 UI（默认隐藏）
    recordingWidget = new QWidget(this);
    recordingWidget->setObjectName("recordingWidget");
    // 【修复】不锁死固定单行高度：录音面板随输入区拉伸，与输入框占位保持一致
    recordingWidget->setMinimumHeight(RECORDING_BAR_HEIGHT);
    auto* recordingLayout = new QHBoxLayout(recordingWidget);
    recordingLayout->setContentsMargins(8, 0, 8, 0);
    recordingLayout->setSpacing(4);

    recordingTimeLabel = new QLabel(recordingWidget);
    recordingTimeLabel->setObjectName("recordingTimeLabel");
    recordingTimeLabel->setText("00:00");

    recordingPauseButton = new QPushButton(recordingWidget);
    recordingPauseButton->setObjectName("recordingPauseButton");
    recordingPauseButton->setFixedSize(32, 32);
    recordingPauseButton->setToolTip(tr("暂停"));

    recordingDiscardButton = new QPushButton(recordingWidget);
    recordingDiscardButton->setObjectName("recordingDiscardButton");
    recordingDiscardButton->setFixedSize(32, 32);
    recordingDiscardButton->setToolTip(tr("取消录音"));

    recordingLayout->addStretch(1);   // 左侧弹性少，把整体微微推左
    recordingLayout->addWidget(recordingTimeLabel);
    recordingLayout->addSpacing(32);  // 时间标签和右侧按钮拉开间距
    recordingLayout->addWidget(recordingPauseButton);
    recordingLayout->addWidget(recordingDiscardButton);
    recordingLayout->addStretch(2);   // 右侧弹性多，让整体偏左三分之一位置

    recordingWidget->setStyleSheet(style.getStylesheet(STYLE_PATH, settings));
    recordingWidget->hide();

    // 录音计时器（每秒更新已用时间）
    recordingTimer = new QTimer(this);
    recordingTimer->setInterval(1000);
    connect(recordingTimer, &QTimer::timeout, this, [this]() {
        qint64 elapsed = recordingElapsed.elapsed() / 1000;
        int mins = static_cast<int>(elapsed / 60);
        int secs = static_cast<int>(elapsed % 60);
        recordingTimeLabel->setText(QString::asprintf("%02d:%02d", mins, secs));
    });

    // 文件浮层已弃用，截图按钮已移出到左侧直接显示
    fileFlyout = nullptr;

    // 输入框高度不固定：底部锚定在窗口底部，拖动分隔条时只有顶部向上生长
    msgEdit->setMinimumHeight(MESSAGE_EDIT_HEIGHT);
    msgEdit->setFrameStyle(QFrame::NoFrame);

    bodySplitter = new QSplitter(Qt::Vertical, this);
    CRASH_LOG("bodySplitter created");
    auto* contentWidget = new QWidget(this);
    auto* footWidget = new QWidget(this);
    bodySplitter->addWidget(contentWidget);
    bodySplitter->addWidget(footWidget);
    bgContentWidget = contentWidget;
    bgFootWidget = footWidget;
    CRASH_LOG("contentWidget/footWidget added");

    auto* mainLayout = new QVBoxLayout();
    mainLayout->addWidget(bodySplitter);
    mainLayout->setContentsMargins(0, 0, 0, 0);

    setLayout(mainLayout);
    CRASH_LOG("mainLayout set");

    // 新布局：输入框容器（表情按钮 | 编辑区/录音 | 发送+附件菜单），全部包裹在一个大框内
    inputContainer = new QWidget(this);
    inputContainer->setObjectName("inputContainer");
    inputContainer->setMinimumHeight(MESSAGE_EDIT_HEIGHT);
    auto* inputContainerLayout = new QHBoxLayout(inputContainer);
    inputContainerLayout->setContentsMargins(8, 0, 8, 0);
    inputContainerLayout->setSpacing(0);

    // 表情按钮：固定高度容器贴底，按钮在容器内居中 → 输入框撑高时按钮不动
    auto* emoteBtnBox = new QWidget;
    emoteBtnBox->setObjectName(QStringLiteral("composerLeftTools"));
    emoteBtnBox->setFixedHeight(MESSAGE_EDIT_HEIGHT);
#ifdef Q_OS_ANDROID
    emoteBtnBox->setFixedHeight(52);
    auto* emoteBtnLayout = new QHBoxLayout(emoteBtnBox);
    emoteBtnLayout->setSpacing(0);
#else
    auto* emoteBtnLayout = new QVBoxLayout(emoteBtnBox);
#endif
    emoteBtnLayout->setContentsMargins(0, 0, 0, 0);
    emoteBtnLayout->addWidget(emoteButton, 0, Qt::AlignVCenter);
#ifdef Q_OS_ANDROID
    inputContainerLayout->addWidget(emoteBtnBox, 0, Qt::AlignVCenter);
#else
    inputContainerLayout->addWidget(emoteBtnBox, 0, Qt::AlignBottom);
#endif

    // inputStack 存放 msgEdit 和 recordingWidget
    inputStack = new QStackedWidget(this);
    inputStack->setObjectName("inputStack");
    inputStack->addWidget(msgEdit);       // index 0
    inputStack->addWidget(recordingWidget); // index 1
    inputStack->setCurrentIndex(0);
    inputStack->setMinimumHeight(MESSAGE_EDIT_HEIGHT);
    inputStack->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    inputContainerLayout->addWidget(inputStack, 1);
#ifdef Q_OS_ANDROID
    mobileVoiceToggle=new MobileIconButton(inputContainer);
    static_cast<MobileIconButton*>(mobileVoiceToggle)->symbol=MobileIconButton::Microphone;
    mobileVoiceToggle->setAccessibleName(tr("切换语音输入"));
    mobileVoiceToggle->setFixedSize(44,44);
    for(auto* button:{emoteButton,actionButton,static_cast<QPushButton*>(attachMenuButton)}){button->setFocusPolicy(Qt::NoFocus);button->setFixedSize(44,44);button->setIconSize(QSize(28,28));}
    emoteBtnLayout->insertWidget(0,mobileVoiceToggle,0,Qt::AlignVCenter);
    auto* hold=new MobileHoldButton(inputStack);mobileHoldControl=hold;
    inputStack->addWidget(hold);
    hold->begin=[this]{qInfo()<<"[MobileVoice] hold begin";QTimer::singleShot(40,this,[this]{if(mobileHoldControl && mobileHoldControl->isDown())onActionPressed();});};
    hold->finish=[this](bool send){qInfo()<<"[MobileVoice] hold release send="<<send;mobileVoiceSendOnRelease=send;QTimer::singleShot(0,this,[this]{onActionReleased();});};
    connect(mobileVoiceToggle,&QPushButton::clicked,this,[this]{
        QTimer::singleShot(40,this,[this]{qInfo()<<"[MobileVoice] toggle";
        mobileVoiceMode=!mobileVoiceMode;
        inputStack->setCurrentWidget(mobileVoiceMode?mobileHoldControl:static_cast<QWidget*>(msgEdit));
        auto* toggle=static_cast<MobileIconButton*>(mobileVoiceToggle);toggle->symbol=mobileVoiceMode?MobileIconButton::Keyboard:MobileIconButton::Microphone;toggle->update();
        actionButton->setVisible(!mobileVoiceMode);
        if(mobileVoiceMode)QGuiApplication::inputMethod()->hide();else msgEdit->requestInputFocus(true);
        });
    });
#endif


    // 发送+附件按钮：固定高度容器贴底，按钮在容器内居中 → 输入框撑高时按钮不动
    auto* rightBtnBox = new QWidget;
    rightBtnBox->setObjectName(QStringLiteral("composerRightTools"));
    rightBtnBox->setFixedHeight(MESSAGE_EDIT_HEIGHT);
#ifdef Q_OS_ANDROID
    rightBtnBox->setFixedHeight(52);
#endif
    auto* rightBtnLayout = new QHBoxLayout(rightBtnBox);
    rightBtnLayout->setContentsMargins(0, 0, 0, 0);
    rightBtnLayout->addWidget(actionButton, 0, Qt::AlignVCenter);
    // 麦克风与附件按钮间距：按钮本体 32px、图标 20px，两侧各留 6px 内边距，
    // 这里只留 2px，图标间净距约 14px（0.7 倍图标宽），不松不挤。
    rightBtnLayout->addSpacing(2);
    rightBtnLayout->addWidget(attachMenuButton, 0, Qt::AlignVCenter);
#ifdef Q_OS_ANDROID
    attachMenuButton->hide();
#endif
    rightBtnLayout->addSpacing(6);

#ifdef Q_OS_ANDROID
    inputContainerLayout->addWidget(rightBtnBox, 0, Qt::AlignVCenter);
#else
    inputContainerLayout->addWidget(rightBtnBox, 0, Qt::AlignBottom);
#endif

    auto* mainFootLayout = new QHBoxLayout();
    mainFootLayout->addWidget(inputContainer);                          // 整个输入框容器

    // 独立公用组件统一绘制消息区、容器边距和侧栏分隔条。
    chatBgOverlay = new ChatBackgroundLayer(this);

    contentLayout = new QVBoxLayout(contentWidget);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->addWidget(searchForm);
    pinnedMessages = std::make_unique<PinnedMessageStore>(settings.getPaths().getSettingsDirPath(),
        core.getSelfPublicKey().toString(), chat->getPersistentId().toString());
    pinnedMessageBar = new QPushButton(contentWidget);
    pinnedMessageBar->setObjectName(QStringLiteral("pinnedMessageBar"));
    pinnedMessageBar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    pinnedMessageBar->setMinimumWidth(0);
    pinnedMessageBar->setContextMenuPolicy(Qt::CustomContextMenu);
    pinnedMessageBar->setToolTip(tr("点击定位消息，右键可取消置顶。"));
    pinnedMessageBar->hide();
    contentLayout->addWidget(pinnedMessageBar);
    connect(pinnedMessageBar, &QPushButton::clicked, this, &GenericChatForm::jumpToPinnedMessage);
    connect(pinnedMessageBar, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (!pinnedMessages) return;
        const auto entries = pinnedMessages->loadAll();
        if (entries.isEmpty()) return;
        QMenu menu(this);
        auto* clear = menu.addAction(entries.size() > 1 ? tr("取消当前置顶") : tr("取消置顶"));
        connect(clear, &QAction::triggered, this, &GenericChatForm::clearPinnedMessage);
        if (entries.size() > 1) {
            auto* clearAll = menu.addAction(tr("取消全部置顶"));
            connect(clearAll, &QAction::triggered, this, &GenericChatForm::clearAllPinnedMessages);
        }
        style.applyThemeToMenu(&menu);
        menu.exec(pinnedMessageBar->mapToGlobal(pos));
    });
    contentLayout->addWidget(chatWidget);
    refreshPinnedMessage();
    connect(&chatLog, &IChatLog::itemUpdated, this, [this](ChatLogIdx idx) {
        if (idx == pinnedVisibleIdx) refreshPinnedMessage();
    });
    connect(&chatLog, &IChatLog::itemRemoved, this, [this](ChatLogIdx idx) {
        if (idx == pinnedVisibleIdx) refreshPinnedMessage();
    });
    connect(&chatLog, &IChatLog::itemsEvicted, this, [this](ChatLogIdx, size_t) {
        if (pinnedVisibleIdx != kNoChatTarget) refreshPinnedMessage();
    });
    connect(chatWidget, &ChatWidget::renderFinished, this, [this] {
        if (pinnedMessageBar->isVisible()) refreshPinnedMessage();
    });
    CRASH_LOG("contentLayout set (chatWidget added)");

    /* 粘贴文件预览面板：显示每个待发送文件的缩略图/图标 + 文件名 */
    pasteFilesScroll = new QScrollArea(this);
    pasteFilesScroll->setAcceptDrops(false);
    if (pasteFilesScroll->viewport()) {
        pasteFilesScroll->viewport()->setAcceptDrops(false);
    }
    pasteFilesScroll->setFrameShape(QFrame::NoFrame);
    pasteFilesScroll->setWidgetResizable(true);
    pasteFilesScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
#ifdef Q_OS_ANDROID
    QScroller::grabGesture(pasteFilesScroll->viewport(), QScroller::TouchGesture);
#endif
    pasteFilesScroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));
    pasteFilesPreview = new QWidget(pasteFilesScroll);
    pasteFilesPreview->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    pasteFilesLayout = new FlowLayout(pasteFilesPreview, 4, 6, 4);
    pasteFilesScroll->setWidget(pasteFilesPreview);
    pasteFilesScroll->viewport()->installEventFilter(this);
    pasteFilesScroll->hide();
    contentLayout->addWidget(pasteFilesScroll);

    // 回复与链接预览共用圆角卡片绘制，避免透明聊天背景覆盖预览底色。
    replyPreviewBar = new RoundedFrame(this);
    replyPreviewBar->setObjectName("replyPreviewBar");
    replyPreviewBar->setMinimumWidth(0);
    replyPreviewBar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    replyPreviewBar->setFixedHeight(40);
    if (footWidget) {
        footWidget->setMinimumWidth(0);
    }
    auto* replyLayout = new QHBoxLayout(replyPreviewBar);
    replyLayout->setContentsMargins(10, 4, 6, 4);
    replyLayout->setSpacing(6);
    replyPreviewLabel = new QLabel(replyPreviewBar);
    replyPreviewLabel->setWordWrap(true);
    replyPreviewLabel->setMinimumWidth(0);
    replyPreviewLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    replyCancelBtn = new QPushButton(QStringLiteral("✕"), replyPreviewBar);
    replyCancelBtn->setProperty("qtoxManagedGeometryStyle", true);
    replyCancelBtn->setFixedSize(22, 22);
    replyCancelBtn->setCursor(Qt::PointingHandCursor);
    replyLayout->addWidget(replyPreviewLabel, 1);
    replyLayout->addWidget(replyCancelBtn);
    applyReplyPreviewTheme();
    replyPreviewBar->hide();
    connect(replyCancelBtn, &QPushButton::clicked, this, &GenericChatForm::cancelReply);

    // 底栏布局：回复栏在上，输入区在下（输入区拉伸填满底栏）
    auto* footVLayout = new QVBoxLayout(footWidget);
#ifdef Q_OS_ANDROID
    footVLayout->setContentsMargins(6, 0, 6, 6);
#else
    footVLayout->setContentsMargins(0, 0, 6, 6);
#endif
    footVLayout->setSpacing(0);
    footVLayout->addWidget(replyPreviewBar);
    footVLayout->addLayout(mainFootLayout, 1);
    CRASH_LOG("footLayout done");
    bodySplitter->setSizes({500, MESSAGE_EDIT_HEIGHT});
    bodySplitter->setChildrenCollapsible(false);
    bodySplitter->setStretchFactor(0, 1);
    bodySplitter->setStretchFactor(1, 0);
    bodySplitter->setHandleWidth(0);
    composerHeight = new ComposerHeightController(this, bodySplitter, inputContainer,
        msgEdit, replyPreviewBar, style, settings.getPaths().getAppDataDirPath(),
        core.getSelfPublicKey(), chat->getPersistentId());

    // 监听文本变化以切换按钮模式
    connect(msgEdit, &QTextEdit::textChanged, this, &GenericChatForm::updateActionButtonMode);

    // 【自定义修改】引用/回复合并为单个菜单项：显示回复预览栏（不回填输入框）
    // 原 quoteAction/replyAction 保留对象以兼容代码，但不加入菜单
    quoteAction = new QAction(this);
    connect(quoteAction, &QAction::triggered, this, &GenericChatForm::quoteSelectedText);

    replyAction = new QAction(this);
    connect(replyAction, &QAction::triggered, this, &GenericChatForm::onReplyMessageClicked);

    // 【自定义修改】回复：显示回复预览栏
    quoteReplyAction = contextMenu.addAction(style.menuIcon(QStringLiteral("mail-reply-sender"),
                                                             QIcon(QStringLiteral(":/themes/default/chatForm/menuRecall.svg"))), QString(), this,
                                      &GenericChatForm::onReplyMessageClicked);
    addAction(quoteReplyAction);
    pinMessageAction = contextMenu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuPin.svg")),
                                             tr("置顶消息"), this, &GenericChatForm::togglePinnedMessage);
    pinMessageAction->setVisible(false);

    // 复制规则由聊天组件统一处理，两个菜单共用同一份选区优先逻辑。
    copyMessageAction = contextMenu.addAction(style.menuIcon(QStringLiteral("edit-copy"),
                                                              QIcon(QStringLiteral(":/themes/default/chatForm/menuEdit.svg"))), QString(), this,
                                       &GenericChatForm::onCopyMessageClicked);
    addAction(copyMessageAction);

    // 【自定义】复制链接：消息中包含链接时显示，复制第一个链接地址
    copyLinkAction = contextMenu.addAction(style.menuIcon(QStringLiteral("edit-copy"),
                                                            QIcon(QStringLiteral(":/themes/default/chatForm/menuEdit.svg"))), QString(), this,
                                    &GenericChatForm::copyLink);
    copyLinkAction->setVisible(false);
    addAction(copyLinkAction);

    // 【自定义修改】撤回消息：仅对自己的消息可见
    recallMessageAction = contextMenu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuRecall.svg")), QString(), this,
                                         &GenericChatForm::onRecallMessageClicked);
    recallMessageAction->setVisible(false);
    addAction(recallMessageAction);

    // 编辑消息：回填到输入框重新发送（仅对自己的消息）
    editMessageAction = contextMenu.addAction(style.menuIcon(QStringLiteral("document-properties"),
                                                               QIcon(QStringLiteral(":/themes/default/chatForm/menuEdit.svg"))), QString(), this,
                                       &GenericChatForm::onEditMessageClicked);
    addAction(editMessageAction);

    // 【自定义修改】转发消息：合并原"转发"与"批量转发"为一个菜单项
    // 进入后先勾选多条消息，再勾选多个目标联系人/群一次性转发；
    // 文件/图片气泡点击后分派到 onForwardFileClicked 直接转发该文件
    forwardMessageAction = contextMenu.addAction(style.menuIcon(QStringLiteral("mail-forward"),
                                                                  QIcon(QStringLiteral(":/themes/default/chatForm/menuDownload.svg"))), QString(), this,
                                          &GenericChatForm::onForwardMessageTriggered);
    addAction(forwardMessageAction);

    // 【自定义修改】收藏消息已从菜单移除（保留对象以兼容引用，始终隐藏）
    FavoritesManager::init(settings.getPaths().getSettingsDirPath());
    favoriteMessageAction = new QAction(this);
    favoriteMessageAction->setVisible(false);
    connect(favoriteMessageAction, &QAction::triggered, this,
            &GenericChatForm::onFavoriteMessageClicked);

    // 【自定义修改】批量转发已合并进"转发"菜单项，不再单独加入菜单

    // 【自定义】选择消息（Signal 风格）：进入多选 → 勾选多条 → 批量转发
    selectMessagesAction =
        contextMenu.addAction(        style.menuIcon(QStringLiteral("edit-select-all"),
                       QIcon(QStringLiteral(":/themes/default/chatForm/menuGroupPlus.svg"))), tr("选择消息"), this,
                       &GenericChatForm::onSelectMessagesTriggered);
    forwardSelectedAction =
        contextMenu.addAction(style.menuIcon(QStringLiteral("mail-forward"),
                                              QIcon(QStringLiteral(":/themes/default/chatForm/menuDownload.svg"))), QString(), this,
                       &GenericChatForm::onForwardSelectedTriggered);
    forwardSelectedAction->setVisible(false);
    connect(chatWidget, &ChatWidget::messageSelectionChanged, this,
            &GenericChatForm::updateMessageSelectionUi);

    contextMenu.addSeparator();

#ifdef Q_OS_ANDROID
    chatWidget->getSelectAllAction()->setIcon(QIcon(QStringLiteral(":/img/icons/mobile-menu/select.svg")));
#endif
    contextMenu.addAction(chatWidget->getSelectAllAction());
    contextMenu.addSeparator();

    clearAction = contextMenu.addAction(style.menuIcon(QStringLiteral("edit-clear"),
                                                        QIcon(QStringLiteral(":/themes/default/chatForm/menuTrash.svg"))), QString(), this,
                                 qOverload<>(&GenericChatForm::clearChatArea));
    addAction(clearAction);

    contextMenu.addSeparator();

    loadHistoryAction = contextMenu.addAction(style.menuIcon(QStringLiteral("document-open"),
                                                              QIcon(QStringLiteral(":/themes/default/fileTransferInstance/browse.svg"))), QString(), this,
                                       &GenericChatForm::onLoadHistory);
    exportChatAction = contextMenu.addAction(style.menuIcon(QStringLiteral("document-save"),
                                                              QIcon(QStringLiteral(":/themes/default/chatForm/menuDownload.svg"))), QString(), this,
                                      &GenericChatForm::onExportChat);

    connect(chatWidget, &ChatWidget::customContextMenuRequested, this,
            &GenericChatForm::onChatContextMenuRequested);
    connect(chatWidget, &ChatWidget::dotsMenuRequested, this,
            &GenericChatForm::onDotsMenuRequested);
    connect(chatWidget, &ChatWidget::bubbleQuickActionRequested, this,
            [this](const QPoint& position, int action) {
        const QPoint global = chatWidget->mapToGlobal(position);
        const auto line = chatWidget->getChatLineFromGlobalPos(global);
        if (!line) return;
        const ChatLogIdx idx = chatWidget->getIdxFromLine(line);
        if (idx == kNoChatTarget) return;
        const auto& item = chatLog.at(idx);
        if (item.getContentType() != ChatLogItem::ContentType::message
            || item.getContentAsMessage().message.isRecalled) return;
        if (action == 1) {
            replyTargetIdx = idx;
            onReplyMessageClicked();
        }
    });

    // 【自定义】Ctrl+C优先复制选中的气泡消息：在输入框获得焦点时也优先复制选中消息
    msgEdit->installEventFilter(this);

    connect(searchForm, &SearchForm::searchInBegin, chatWidget, &ChatWidget::startSearch);
    connect(searchForm, &SearchForm::searchUp, chatWidget, &ChatWidget::onSearchUp);
    connect(searchForm, &SearchForm::searchDown, chatWidget, &ChatWidget::onSearchDown);
    connect(searchForm, &SearchForm::visibleChanged, chatWidget, &ChatWidget::removeSearchPhrase);
    connect(chatWidget, &ChatWidget::messageNotFoundShow, searchForm, &SearchForm::showMessageNotFound);

    // 搜索补全：收集当前会话中所有匹配消息，显示结果列表；点击结果跳转到对应消息
    connect(searchForm, &SearchForm::searchInBegin, this,
            [this](const QString& phrase, const ParameterSearch& parameter) {
                QList<SearchEntry> entries;
                if (!phrase.isEmpty()) {
                    SearchPos pos{chatLog.getFirstIdx(), 0};
                    const ChatLogIdx end = chatLog.getNextIdx();
                    while (pos.logIdx < end && entries.size() < 500) {
                        const SearchResult result = chatLog.searchForward(pos, phrase, parameter);
                        if (!result.found) {
                            break;
                        }
                        const ChatLogItem& item = chatLog.at(result.pos.logIdx);
                        if (item.getContentType() == ChatLogItem::ContentType::message) {
                            entries.append({result.pos.logIdx,
                                            item.getContentAsMessage().message.content});
                        }
                        if (result.pos.logIdx >= end) {
                            break;
                        }
                        pos.logIdx = ChatLogIdx(result.pos.logIdx + 1);
                    }
                }
                searchForm->showSearchResults(entries);
            });
    connect(searchForm, &SearchForm::searchToIdx, this,
            [this](ChatLogIdx idx) { chatWidget->jumpToIdx(idx); });

    connect(msgEdit, &ChatTextEdit::enterPressed, this, &GenericChatForm::onSendTriggered);

    style.connectThemeReload(this, [this] { reloadTheme(); });
    connect(&settings, &Settings::chatMessageFontSizeChanged, this, &GenericChatForm::updateMessageFont);
    connect(&settings, &Settings::chatBackgroundChanged, this, &GenericChatForm::applyChatBackground);

    reloadTheme();
    CRASH_LOG("reloadTheme done");
    CRASH_DIAG_LOG("GenericChatForm ctor: before applyChatBackground");
    applyChatBackground();
    CRASH_DIAG_LOG("GenericChatForm ctor: after applyChatBackground");
    CRASH_LOG("applyChatBackground done");

    // fileFlyout 已弃用，不再安装事件过滤器

    retranslateUi();
    Translator::registerHandler([this] { retranslateUi(); }, this);

    // update header on name/title change
    connect(chat, &Chat::displayedNameChanged, this, &GenericChatForm::setName);

    updateActionButtonMode();
    CRASH_LOG("GenericChatForm ctor END");
    CRASH_DIAG_LOG("GenericChatForm ctor: END");
}

GenericChatForm::~GenericChatForm()
{
    if (m_ownedVoiceRecorder && m_ownedVoiceRecorder->sessionId()==m_ownedVoiceSession)
        m_ownedVoiceRecorder->cancel();

    Translator::unregister(this);
#ifdef SPELL_CHECKING
    delete decorator;
#endif
    delete searchForm;
}

void GenericChatForm::adjustFileMenuPosition()
{
    // 文件浮层已弃用
}

void GenericChatForm::showFileMenu()
{
    // 文件浮层已弃用
}

void GenericChatForm::hideFileMenu()
{
    // 文件浮层已弃用
}

QDateTime GenericChatForm::getLatestTime() const
{
    if (chatLog.getFirstIdx() == chatLog.getNextIdx())
        return {};

    const auto shouldUseTimestamp = [this](ChatLogIdx idx) {
        if (chatLog.at(idx).getContentType() != ChatLogItem::ContentType::systemMessage) {
            return true;
        }

        const auto& message = chatLog.at(idx).getContentAsSystemMessage();
        switch (message.messageType) {
        case SystemMessageType::incomingCall:
        case SystemMessageType::outgoingCall:
        case SystemMessageType::callEnd:
        case SystemMessageType::unexpectedCallEnd:
            return true;
        case SystemMessageType::cleared:
        case SystemMessageType::titleChanged:
        case SystemMessageType::peerStateChange:
        case SystemMessageType::peerNameChanged:
        case SystemMessageType::userLeftConference:
        case SystemMessageType::userJoinedConference:
        case SystemMessageType::fileSendFailed:
        case SystemMessageType::messageSendFailed:
        case SystemMessageType::selfJoinedConference:
        case SystemMessageType::selfLeftConference:
        case SystemMessageType::userWentOffline:
        case SystemMessageType::voiceRecordStarted:
        case SystemMessageType::voiceRecordFinished:
        case SystemMessageType::voiceConversionFailed:
        case SystemMessageType::voiceRecordFailed:
        case SystemMessageType::voiceRecordCancelled:
            return false;
        }

        qWarning("Unexpected system message type %d", static_cast<int>(message.messageType));
        return false;
    };

    ChatLogIdx idx = chatLog.getNextIdx();
    while (idx > chatLog.getFirstIdx()) {
        idx = idx - 1;
        if (shouldUseTimestamp(idx)) {
            return chatLog.at(idx).getTimestamp();
        }
    }

    return {};
}

void GenericChatForm::updateMessageFont()
{
    const auto font = settings.getChatMessageFont();
    msgEdit->setStyleSheet(style.getStylesheet("msgEdit/msgEdit.qss", settings)
                           + fontToCss(font, "QTextEdit"));
    msgEdit->setMessageFont(font);
}

void GenericChatForm::reloadTheme()
{
    CRASH_LOG("reloadTheme START");

    // 【修复换主题丢背景】主题切换会重算整份样式表，并重置各控件的调色板与
    // 背景绘制状态；自定义聊天背景图必须在此重新应用一次，否则换主题后
    // 背景就消失了。用户设定的背景图不应受主题影响。
    applyChatBackground();

    updateMessageFont();

    emoteButton->setStyleSheet(style.getStylesheet(STYLE_PATH, settings));
    actionButton->setStyleSheet(style.getStylesheet(STYLE_PATH, settings));
    attachMenuButton->applyStyle();
    updateActionButtonIcon();
    recordingWidget->setStyleSheet(style.getStylesheet(STYLE_PATH, settings));

    const qreal composerScale = Style::uiScaleFactor();
    for (const auto* name : {"composerLeftTools", "composerRightTools"}) {
        if (auto* box = inputContainer->findChild<QWidget*>(QString::fromLatin1(name))) {
            box->setFixedHeight(qRound(MESSAGE_EDIT_HEIGHT * composerScale));
            box->setProperty("qtoxManagedGeometryStyle", true);
        }
    }
    inputContainer->setMinimumHeight(qRound(MESSAGE_EDIT_HEIGHT * composerScale));
    // 输入框容器：圆角边框包裹表情/编辑/发送截图
    const auto* colors = style.controlThemeColors();
    const QColor ground = style.getColor(Style::ColorPalette::GroundBase);
    const QColor borderColor = colors ? colors->border : Style::themedBorder(ground);
    const QColor bgColor = colors ? colors->input : Style::themedInputBackground(ground);
    RoundedInputSurface::apply(inputContainer, bgColor, borderColor);
#ifdef Q_OS_ANDROID
    if(mobileVoiceToggle){const bool online=actionButton->property("online").toString()!=QStringLiteral("false");static_cast<MobileIconButton*>(mobileVoiceToggle)->setVoiceAvailability(online,style.controlAccent(QColor("#3cc963")));}
    if(mobileVoiceToggle)mobileVoiceToggle->setStyleSheet(QStringLiteral("QPushButton{padding:0;border:0;background:transparent;color:%1;font-size:14px;}").arg(style.getColor(Style::ColorPalette::MainText).name()));
    if(mobileHoldControl)mobileHoldControl->setStyleSheet(QStringLiteral("QPushButton{padding:0 4px;border:0;border-radius:12px;background:%1;color:%2;font-size:14px;}").arg(bgColor.name(),style.getColor(Style::ColorPalette::MainText).name()));
#endif


    // 【自定义】聊天区纵向滚动条：仅在叠加了自定义背景图时提高对比度。
    // 背景图深浅不可预知，原先跟随主题的滑块色在某些图片上几乎看不见，
    // 用户无法判断哪里能拖动。这里按滑块与背景的明暗关系挑一个保证可见的颜色：
    // 滑块亮则加深、暗则提亮，并在 hover / 按下时进一步强化。
    // 无背景图时完全沿用主题原有配色，不做任何改动。
    if (chatWidget != nullptr && !chatWidget->getBackgroundPixmap().isNull()) {
        const QColor handle = style.getColor(Style::ColorPalette::ThemeLight);
        const QColor hover = style.getColor(Style::ColorPalette::HighlightHover);
        // 背景图整体偏亮/偏暗时，把滑块往相反方向推，保证足够对比
        const bool bgIsLight = style.getColor(Style::ColorPalette::GroundBase).lightness() > 128;
        auto pick = [bgIsLight](const QColor& c, int lightenStep, int darkenStep) {
            return bgIsLight ? c.darker(darkenStep) : c.lighter(lightenStep);
        };
        const QColor handleVisible = pick(handle, 160, 160);
        const QColor hoverVisible = pick(hover, 210, 190);
        const QColor activeVisible = pick(handle, 245, 225);
        const QString scrollSheet = QStringLiteral(
            "QScrollBar:vertical { background: transparent; width: 4px; margin: 0px; }"
            "QScrollBar::handle:vertical { background: %1; border-radius: 2px; min-height: 24px; }"
            "QScrollBar::handle:vertical:hover { background: %2; }"
            "QScrollBar::handle:vertical:pressed { background: %3; }"
            "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }"
            "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }")
                                        .arg(handleVisible.name(), hoverVisible.name(), activeVisible.name());
        if (auto* bar = chatWidget->verticalScrollBar()) {
            bar->setStyleSheet(scrollSheet);
            // 宽度与主题默认一致（4px），只是换成高对比配色，不改粗细
            bar->update();
        }
    } else if (chatWidget != nullptr) {
        // 无背景图：清掉可能残留的滚动条覆盖样式，回到主题默认
        if (auto* bar = chatWidget->verticalScrollBar()) {
            bar->setStyleSheet(QString());
            bar->update();
        }
    }

    // 【自定义修改】回复预览栏跟随主题（构造与换主题共用同一份实现）
    applyReplyPreviewTheme();
    Style::ensureReadableControls(this);
}

void GenericChatForm::applyReplyPreviewTheme()
{
    if (replyPreviewLabel == nullptr || replyPreviewBar == nullptr) {
        return;
    }
    const qreal scale = Style::uiScaleFactor();
    replyPreviewBar->setFixedHeight(qRound(40 * scale));
    if (replyCancelBtn) replyCancelBtn->setFixedSize(qRound(22 * scale), qRound(22 * scale));
    style.applyPreviewCardTheme(replyPreviewBar);
}

void GenericChatForm::applyChatBackground()
{
    CRASH_LOG("applyChatBackground START");
    // 重入保护：下面会给自身和容器链设样式表、改窗口属性，这些操作会触发
    // 样式/布局事件；若事件处理里再次触发应用背景（主题重载、信号重入等），
    // 就会无限递归直到栈溢出，进程直接崩溃且没有任何提示。
    if (applyingChatBackground) {
        return;
    }
    applyingChatBackground = true;
    struct Guard {
        bool& flag;
        ~Guard() { flag = false; }
    } guard{applyingChatBackground};

    QString path = settings.getChatBackground();
    if (const Friend* frnd = dynamic_cast<const Friend*>(chat)) {
        const QString globalFriend = settings.getGlobalFriendChatBackground();
        if (!globalFriend.isEmpty()) {
            path = globalFriend;
        }
        const QString perFriend = settings.getFriendChatBackground(frnd->getPublicKey());
        if (!perFriend.isEmpty()) {
            path = perFriend;
        }
    } else if (const Conference* conf = dynamic_cast<const Conference*>(chat)) {
        const QString globalGroup = settings.getGlobalGroupChatBackground();
        if (!globalGroup.isEmpty()) {
            path = globalGroup;
        }
        const QString perGroup = settings.getGroupChatBackground(conf->getPersistentId());
        if (!perGroup.isEmpty()) {
            path = perGroup;
        }
    }
    chatWidget->setBackgroundImage(path);

    // 【修复背景上下留白】消息区下方并不只有 ChatWidget：
    // 输入框上沿所在的 footWidget 在 ChatWidget 之外、不参与它的 drawBackground，
    // 于是各自露出底色，形成下方一片空白。
    // 这里把背景交给 ChatWidget 的父级统一绘制：ChatWidget 转为让位（只画消息），
    // 由 contentWidget/footWidget 背后那层把图铺满整块聊天区。
    chatWidget->setBackgroundDeferToParent(true);
    updateChatBackgroundOverlay();

    // 【修复深色主题背景被盖住】背景覆盖层位于最底，其上每一层容器若带不透明
    // 底色就会把背景整块遮住：浅色主题下底色与背景接近、不易察觉，深色主题下
    // 是一片纯黑，背景就完全看不见。
    // 这里把覆盖层之上的整条容器链（自身 / bodySplitter / contentWidget / footWidget）
    // 显式设为透明，让背景透上来。输入框有独立不透明底色，不受影响。
    for (auto* w : {static_cast<QWidget*>(this), static_cast<QWidget*>(bodySplitter),
                    bgContentWidget, bgFootWidget}) {
        if (w == nullptr) {
            continue;
        }
        w->setAutoFillBackground(false);
        w->setAttribute(Qt::WA_NoSystemBackground, true);
        w->setAttribute(Qt::WA_TranslucentBackground, true);
        w->setStyleSheet(QStringLiteral("QWidget { background: transparent; }"));
    }


    // 【修复输入框上沿留白】消息区与输入框之间是 QSplitter 的分隔条把手
    // （宽 8px），它自带底色且不受上面那批容器透明设置影响，于是横在那里
    // 露出一条与背景不连续的空白。这里一并设为透明，让背景从消息区
    // 连续铺到输入框边框。
    if (bodySplitter != nullptr && bodySplitter->count() > 1 && bodySplitter->handle(1) != nullptr) {
        bodySplitter->handle(1)->setAutoFillBackground(false);
        bodySplitter->handle(1)->setAttribute(Qt::WA_NoSystemBackground, true);
        bodySplitter->handle(1)->setAttribute(Qt::WA_TranslucentBackground, true);
        bodySplitter->handle(1)->setStyleSheet(QStringLiteral("QSplitterHandle { background: transparent; }"));
    }

    if (composerHeight) composerHeight->refresh();

}

/**
 * @brief 重绘聊天背景覆盖层：把背景图铺满整块聊天区
 *
 * 覆盖层铺满 GenericChatForm 整个矩形并置于最底层，ChatWidget 让位后背景由它承接，
 * 上到时间表头、下到输入框底部、左右外圈都不再露出底色。
 */
void GenericChatForm::updateChatBackgroundOverlay()
{
    if (chatBgOverlay == nullptr) {
        return;
    }
    const QPixmap& pixmap = chatWidget->getBackgroundPixmap();
    // 主题切换会重置控件的调色板与背景画刷状态，这里强制让 ChatWidget 重新
    // 应用一次背景设置（路径未变时 setBackgroundImage 会提前返回，故单独刷新），
    // 避免换主题后背景失效。
    chatWidget->setBackgroundDeferToParent(true);
    chatWidget->refreshBackground();
    chatBgOverlay->setPixmap(pixmap);
}

void GenericChatForm::setName(const QString& newName)
{
    headWidget->setName(newName);
}

void GenericChatForm::show(ContentLayout* contentLayout_)
{
    CRASH_DIAG_LOG("GenericChatForm::show ENTER");
    CRASH_LOG("show ENTER");

    // 防御保护：空指针检查
    if (!contentLayout_) {
        qWarning() << "[SwitchChat] show called with null contentLayout!";
        CRASH_DIAG_LOG("show ABORT: null contentLayout");
        return;
    }
    if (!contentLayout_->mainHead || !contentLayout_->mainContent) {
        qWarning() << "[SwitchChat] show called with null mainHead/mainContent!";
        CRASH_DIAG_LOG("show ABORT: null mainHead or mainContent");
        return;
    }

    // 【自定义埋点】切换聊天耗时检测
    QElapsedTimer showTimer;
    showTimer.start();

    auto* headLayout = qobject_cast<QVBoxLayout*>(contentLayout_->mainHead->layout());
    const bool headMounted = headLayout != nullptr && headLayout->indexOf(headWidget) != -1;
    if (!headMounted) {
        if (headLayout) {
            headLayout->addWidget(headWidget);
        }
    }
    headWidget->show();

    // 【自定义】stretch=1：chatForm 填满 mainContent，高度固定为窗口可用高度，
    // 输入框增高/拖动分隔条时底部始终锚定，不随 sizeHint 变化而移动
    auto* contentVBox = qobject_cast<QVBoxLayout*>(contentLayout_->mainContent->layout());
    if (!contentVBox) {
        qWarning() << "[SwitchChat] show: contentVBox is null!";
        CRASH_DIAG_LOG("show WARN: null contentVBox");
        return;
    }
    const bool selfMounted = contentVBox->indexOf(this) != -1;
    if (!selfMounted) {
        contentVBox->addWidget(this, 1);
        QWidget::show();
    } else {
        // 已常驻布局：仅恢复显示并置顶，避免每次切换好友重复插入触发全量重排
        QWidget::show();
        raise();
    }

    // 【自定义修复】每次切换聊天强制定位到底部最新消息
    if (chatWidget != nullptr) {
        chatWidget->scrollToBottom();
    }

    // 【自定义埋点】切换好友/群聊耗时；>100ms 视为卡顿，打 qWarning 红线
    const qint64 showMs = showTimer.elapsed();
    if (showMs > 100) {
        qWarning().nospace() << "[SwitchChat] show took " << showMs << "ms (THRESHOLD 100ms)";
    } else {
        qDebug().nospace() << "[SwitchChat] show took " << showMs << "ms";
    }
    CRASH_DIAG_LOG("GenericChatForm::show EXIT");
}

/**
 * @brief 让栈上临时创建的菜单在任何主题下都清晰可读
 *
 * QMenu 弹出时是独立顶层窗口，既不继承应用调色板，也不是任何控件的子控件
 * （栈对象），因而拿不到主题配色，深色/浅色系下都会出现底字同色、整片漆黑。
 *
 * 做法：不依赖主题令牌（@mainText / @groundBase 在部分主题下会算成与背景
 * 同色），而是直接给菜单自身设置调色板 + 样式表，并按背景明暗反推文字色：
 * 背景深则用近白字，背景浅则用近黑字。这保证了底色与字色永远不同色。
 */
void GenericChatForm::applyThemeToMenu(QMenu* contextMenu) const
{
    // 具体配色逻辑集中在 Style::applyThemeToMenu，各处菜单共用同一套规则。
    style.applyThemeToMenu(contextMenu);
}

void GenericChatForm::showEvent(QShowEvent* event)
{
    CRASH_LOG("showEvent START");
    std::ignore = event;
    msgEdit->requestInputFocus(true);
    headWidget->showCallConfirm();
    if (composerHeight) composerHeight->refresh();
    CRASH_LOG("showEvent END");
}

bool GenericChatForm::event(QEvent* e)
{
    if (e->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(e);
        if ((ke->modifiers() == Qt::NoModifier || ke->modifiers() == Qt::ShiftModifier)
            && !ke->text().isEmpty()) {
            if (searchForm->isHidden()) {
                msgEdit->sendKeyEvent(ke);
                msgEdit->requestInputFocus();
            } else {
                searchForm->insertEditor(ke->text());
                searchForm->setFocusEditor();
            }
        }
    }
    return QWidget::event(e);
}

void GenericChatForm::onChatContextMenuRequested(QPoint pos)
{
    auto* sender = static_cast<QWidget*>(QObject::sender());
    pos = sender->mapToGlobal(pos);

    // 【自定义修改】鼠标右键菜单：还原被裁剪的项目，显示完整菜单。
    // 通用项（跳转今天/搜索/清空/加载历史/导出）与复制/全选始终可见
    copyLinkAction->setVisible(false);
    clearAction->setVisible(true);
    loadHistoryAction->setVisible(true);
    exportChatAction->setVisible(true);
    recallMessageAction->setVisible(false);
    editMessageAction->setVisible(false);
    quoteReplyAction->setVisible(false);
    pinMessageAction->setVisible(false);
    copyMessageAction->setVisible(false);
    forwardMessageAction->setVisible(false);
    favoriteMessageAction->setVisible(false);
    selectMessagesAction->setVisible(false);
    forwardSelectedAction->setVisible(false);
    for (QAction* a : chatWidget->actions()) {
        a->setVisible(true);
    }

    const ChatLine::Ptr chatLine = chatWidget->getChatLineFromGlobalPos(pos);
    if (chatLine != nullptr) {
        ChatMessage* msg = dynamic_cast<ChatMessage*>(chatLine.get());
        if (msg != nullptr) {
            ChatLogIdx idx = chatWidget->getIdxFromLine(chatLine);
            if (idx != kNoChatTarget) {
                const ChatLogItem& item = chatLog.at(idx);
                const ToxPk selfPk = core.getSelfPublicKey();
                // 检查是否为自己发送的消息
                if (item.getSender() == selfPk) {
                    // 【自定义修改】仅文本消息显示撤回/编辑；文件/图片等 fileTransfer 项不显示
                    if (item.getContentType() == ChatLogItem::ContentType::message) {
                        recallTargetIdx = idx;
                        recallMessageAction->setVisible(true);
                        editTargetIdx = idx;
                        editMessageAction->setVisible(true);
                    }
                    if (item.getContentType() == ChatLogItem::ContentType::fileTransfer
                        && VoiceMessageRecall::isVoice(item.getContentAsFile().file)) {
                        recallTargetIdx = idx;
                        recallMessageAction->setVisible(true);
                    }
                }
                // 引用/回复、复制、转发、收藏对所有非撤回消息可见
                if (item.getContentType() == ChatLogItem::ContentType::message
                    && !item.getContentAsMessage().message.isRecalled) {
                    replyTargetIdx = idx;
                    pinMessageAction->setVisible(true);
                    pinMessageAction->setText(isMessagePinned(idx) ? tr("取消置顶") : tr("置顶消息"));
                    // 【自定义】引用/回复合并项始终可见（有选中文字→引用文字，无→整条转引用块）
                    quoteReplyAction->setVisible(true);
                    copyMessageText = chatWidget->messageTextForCopy(idx);
                    copyMessageAction->setVisible(true);
                    // 【Bug 修复·选错消息】文本消息在此刻就把内容快照下来，
                    // 之后菜单开着多久、分页怎么重排都不影响转发的内容。
                    forwardTargetEntry = Forward::EntryBuilder::fromChatLog(chatLog, idx, tr("未知"));
                    forwardMessageAction->setVisible(true);
                    favoriteTargetIdx = idx;
                    const QString msgId = computeMessageId(item);
                    const QString key = chat->getPersistentId().toString();
                    favoriteMessageAction->setVisible(true);
                    favoriteMessageAction->setText(
                        FavoritesManager::getInstance().isFavorite(msgId, key) ? tr("取消收藏")
                                                                                : tr("加入收藏"));
                    // 【自定义】检测消息中是否包含链接，有则显示"复制链接"
                    const QString rawContent = item.getContentAsMessage().message.content;
                    const QStringList urls = TextFormatter::extractURIs(rawContent);
                    if (!urls.isEmpty()) {
                        copyLinkAction->setVisible(true);
                        copyLinkAction->setText(urls.size() == 1 ? tr("复制链接")
                                                                   : tr("复制链接 (%1个)").arg(urls.size()));
                        copyLinkAction->setData(urls.first());
                    }
                }
                // 【自定义】文件/图片气泡：仅提供"转发"（重新发送该文件到其他联系人/群）
                if (item.getContentType() == ChatLogItem::ContentType::fileTransfer) {
                    // 文件/图片转发需要读取文件条目本身，仍用索引（在动作触发时立刻取）
                    replyTargetIdx = idx;
                    pinMessageAction->setVisible(true);
                    pinMessageAction->setText(isMessagePinned(idx) ? tr("取消置顶") : tr("置顶文件"));
                    forwardTargetIdx = idx;
                    forwardTargetEntry = Forward::Entry();
                    forwardMessageAction->setVisible(true);
                }
            }
        }
    }
    // 有选中文字但右键在空白处：仍显示引用/回复（引用选中文字）
    if (!quoteReplyAction->isVisible() && !chatWidget->getSelectedText().isEmpty()) {
        quoteReplyAction->setVisible(true);
    }

    // 【自定义】刷新选择消息菜单项：仅高级气泡模式开放"选择消息/转发选中"，
    // 普通模式不发此入口，沿用官方原有的全选/框选。
    updateMessageSelectionUi();
    const bool bubbleSelect = (settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble);
    if (bubbleSelect) {
#ifndef Q_OS_ANDROID
        selectMessagesAction->setVisible(true);
#endif
        if (chatWidget->isSelectingMessages() && !chatWidget->selectedMessages().isEmpty()) {
            forwardSelectedAction->setVisible(true);
        }
    }

    // 【修复消息区右键菜单不跟随主题】该菜单是无 QObject 父对象的成员 QMenu
    // （见 genericchatform.h 的 QMenu contextMenu;），既不在 Widget 子控件树中让
    // applyMenuPalette() 遍历到，也没有任何样式表命中它，因此此前完全没有配色，
    // 会落到系统默认底色（白或黑）。这里在弹出前显式应用与全应用其他菜单
    // 同一套主题配色（Style::applyThemeToMenu）。
    style.applyThemeToMenu(&contextMenu);
    contextMenu.exec(pos);
    clearMenuTargets();
}

/* 【自定义】气泡三点按钮的精简菜单：只显示消息操作项，与鼠标右键菜单分开 */
void GenericChatForm::onDotsMenuRequested(QPoint pos)
{
    auto* sender = static_cast<QWidget*>(QObject::sender());
    pos = sender->mapToGlobal(pos);

    copyLinkAction->setVisible(false);
    clearAction->setVisible(false);
    loadHistoryAction->setVisible(false);
    exportChatAction->setVisible(false);
    for (QAction* a : chatWidget->actions()) {
        a->setVisible(false);
    }
    recallMessageAction->setVisible(false);
    editMessageAction->setVisible(false);
    quoteReplyAction->setVisible(false);
    pinMessageAction->setVisible(false);
    copyMessageAction->setVisible(false);
    forwardMessageAction->setVisible(false);
    favoriteMessageAction->setVisible(false);
    selectMessagesAction->setVisible(false);
    forwardSelectedAction->setVisible(false);

    const ChatLine::Ptr chatLine = chatWidget->getChatLineFromGlobalPos(pos);
    if (chatLine != nullptr) {
        ChatMessage* msg = dynamic_cast<ChatMessage*>(chatLine.get());
        if (msg != nullptr) {
            ChatLogIdx idx = chatWidget->getIdxFromLine(chatLine);
            if (idx != kNoChatTarget) {
                const ChatLogItem& item = chatLog.at(idx);
                const ToxPk selfPk = core.getSelfPublicKey();
                if (item.getSender() == selfPk) {
                    // 【自定义修改】仅文本消息显示撤回/编辑；文件/图片等 fileTransfer 项不显示
                    if (item.getContentType() == ChatLogItem::ContentType::message) {
                        recallTargetIdx = idx;
                        recallMessageAction->setVisible(true);
                        editTargetIdx = idx;
                        editMessageAction->setVisible(true);
                    }
                    if (item.getContentType() == ChatLogItem::ContentType::fileTransfer
                        && VoiceMessageRecall::isVoice(item.getContentAsFile().file)) {
                        recallTargetIdx = idx;
                        recallMessageAction->setVisible(true);
                    }
                }
                if (item.getContentType() == ChatLogItem::ContentType::message
                    && !item.getContentAsMessage().message.isRecalled) {
                    replyTargetIdx = idx;
                    pinMessageAction->setVisible(true);
                    pinMessageAction->setText(isMessagePinned(idx) ? tr("取消置顶") : tr("置顶消息"));
                    quoteReplyAction->setVisible(true);
                    copyMessageText = chatWidget->messageTextForCopy(idx);
                    copyMessageAction->setVisible(true);
                    // 【Bug 修复·选错消息】文本消息在此刻就把内容快照下来，
                    // 之后菜单开着多久、分页怎么重排都不影响转发的内容。
                    forwardTargetEntry = Forward::EntryBuilder::fromChatLog(chatLog, idx, tr("未知"));
                    forwardMessageAction->setVisible(true);
                    favoriteTargetIdx = idx;
                    const QString msgId = computeMessageId(item);
                    const QString key = chat->getPersistentId().toString();
                    favoriteMessageAction->setVisible(true);
                    favoriteMessageAction->setText(
                        FavoritesManager::getInstance().isFavorite(msgId, key) ? tr("取消收藏")
                                                                                : tr("加入收藏"));
                    // 【自定义】三点菜单同样检测链接
                    const QString rawContent2 = item.getContentAsMessage().message.content;
                    const QStringList urls2 = TextFormatter::extractURIs(rawContent2);
                    if (!urls2.isEmpty()) {
                        copyLinkAction->setVisible(true);
                        copyLinkAction->setText(urls2.size() == 1 ? tr("复制链接")
                                                                    : tr("复制链接 (%1个)").arg(urls2.size()));
                        copyLinkAction->setData(urls2.first());
                    }
                }
                if (item.getContentType() == ChatLogItem::ContentType::fileTransfer) {
                    // 文件/图片转发需要读取文件条目本身，仍用索引（在动作触发时立刻取）
                    replyTargetIdx = idx;
                    pinMessageAction->setVisible(true);
                    pinMessageAction->setText(isMessagePinned(idx) ? tr("取消置顶") : tr("置顶文件"));
                    forwardTargetIdx = idx;
                    forwardTargetEntry = Forward::Entry();
                    forwardMessageAction->setVisible(true);
                }
            }
        }
    }
    if (!quoteReplyAction->isVisible() && !chatWidget->getSelectedText().isEmpty()) {
        quoteReplyAction->setVisible(true);
    }

    // 【自定义】气泡三点菜单同样提供"选择消息/转发选中"（仅高级气泡模式）
    updateMessageSelectionUi();
    const bool bubbleSelectM = (settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble);
    if (bubbleSelectM) {
#ifndef Q_OS_ANDROID
        selectMessagesAction->setVisible(true);
#endif
        if (chatWidget->isSelectingMessages() && !chatWidget->selectedMessages().isEmpty()) {
            forwardSelectedAction->setVisible(true);
        }
    }

    // 与 onChatContextMenuRequested 用的是同一个成员 menu，同样需要在弹出前应用主题
    style.applyThemeToMenu(&contextMenu);
    contextMenu.exec(pos);
    clearMenuTargets();
}

/* 菜单关闭后清理一次性目标状态（编辑/回复进行中除外，它们需要跨菜单存活到发送） */
void GenericChatForm::clearMenuTargets()
{
    recallTargetIdx = kNoChatTarget;
    copyMessageText.clear();
    forwardTargetIdx = kNoChatTarget;
    forwardTargetEntry = Forward::Entry();
    favoriteTargetIdx = kNoChatTarget;
    if (!editInProgress) {
        editTargetIdx = kNoChatTarget;
    }
    if (!replyActive) {
        replyTargetIdx = kNoChatTarget;
    }
}

/* 撤回选中消息：在本地标记为已撤回，并通知子类处理网络发送 */
void GenericChatForm::onRecallMessageClicked()
{
    if (recallTargetIdx == kNoChatTarget) return;
    const ChatLogIdx idx = recallTargetIdx;
    recallTargetIdx = kNoChatTarget;
    const auto& item = chatLog.at(idx);
    if (item.getSender() != core.getSelfPublicKey()) return;
    const QString messageId = item.getContentType() == ChatLogItem::ContentType::fileTransfer
        ? VoiceMessageRecall::id(item.getContentAsFile().file)
        : item.getContentType() == ChatLogItem::ContentType::message ? getItemMessageId(item) : QString{};
    if (messageId.isEmpty()) return;
    removeRecalledItem(idx, messageId);
    emit recallMessageRequested(messageId);
}

void GenericChatForm::removeRecalledItem(ChatLogIdx idx, const QString& messageId)
{
    const auto& item = chatLog.at(idx);
    if (item.getContentType() == ChatLogItem::ContentType::fileTransfer) {
        const ToxFile file = item.getContentAsFile().file;
        if (!VoiceMessageRecall::isVoice(file)) return;
        const ToxPk sender = item.getSender();
        VoiceMessageRecall::remember(sender, messageId);
        if (file.status != ToxFile::FINISHED && file.status != ToxFile::CANCELED) {
            core.getCoreFile()->cancelFileTransfer(file);
        }
        chatLog.removeMessage(idx);
        if (auto history = profile.getHistory())
            history->removeVoiceMessage(chat->getPersistentId(), sender, messageId);
        if (file.file) file.file->close();
        if (auto history = profile.getHistory(); history && history->isAttachmentReferenced(file.filePath)) return;
        MessageAttachmentCleanup::removeFiles({file.filePath},
            MessageAttachmentCleanup::voiceRoots(settings),
            MessageAttachmentCleanup::customDirectories(settings, chat->getPersistentId()));
        return;
    }
    if (item.getContentType() != ChatLogItem::ContentType::message) return;
    const auto timestamp = item.getContentAsMessage().message.timestamp;
    const auto persistId = FriendControlProtocol::senderContentDigest(item.getSender().toString(),
        item.getContentAsMessage().message.content);
    MessageEditManager::getInstance().recordRecall(persistId, timestamp);
    MessageEditManager::getInstance().recordRecall(messageId, timestamp);
    chatLog.removeMessage(idx);
}

QString GenericChatForm::computePinId(const ChatLogItem& item) const
{
    if (item.getContentType() == ChatLogItem::ContentType::message) {
        return getItemMessageId(item);
    }
    if (item.getContentType() == ChatLogItem::ContentType::fileTransfer) {
        const QString fileName = QFileInfo(item.getContentAsFile().file.fileName).fileName();
        if (!fileName.isEmpty()) {
            return FriendControlProtocol::contentDigest(QStringLiteral("FILE:") + fileName);
        }
    }
    return QString();
}

QString GenericChatForm::extractPinPreview(const ChatLogItem& item) const
{
    if (item.getContentType() == ChatLogItem::ContentType::message) {
        return item.getContentAsMessage().message.content.simplified();
    }
    if (item.getContentType() == ChatLogItem::ContentType::fileTransfer) {
        return QFileInfo(item.getContentAsFile().file.fileName).fileName();
    }
    return QString();
}

ChatLogIdx GenericChatForm::findPinnedMessage(const PinnedMessageStore::Entry& pinned) const
{
    if (!pinned.valid()) return kNoChatTarget;
    // 先检查已渲染范围，再扩展到当前内存已加载的 chatLog 范围（不触发 SQLite 全库加载）。
    const ChatLogIdx first = chatLog.getFirstIdx();
    const ChatLogIdx next = chatLog.getNextIdx();
    if (first >= next) return kNoChatTarget;
    ChatLogIdx fallbackMatch = kNoChatTarget;
    for (ChatLogIdx idx = first; idx < next; idx = ChatLogIdx(idx.get() + 1)) {
        const auto& item = chatLog.at(idx);
        const auto type = item.getContentType();
        if (type != ChatLogItem::ContentType::message
            && type != ChatLogItem::ContentType::fileTransfer) {
            continue;
        }
        if (type == ChatLogItem::ContentType::message
            && item.getContentAsMessage().message.isRecalled) {
            continue;
        }
        if (computePinId(item) != pinned.fingerprint) {
            continue;
        }
        if (item.getSender().toString() == pinned.sender
            && (pinned.timeMs <= 0 || item.getTimestamp().toMSecsSinceEpoch() == pinned.timeMs)) {
            return idx;
        }
        if (fallbackMatch == kNoChatTarget) {
            fallbackMatch = idx;
        }
    }
    return fallbackMatch;
}

bool GenericChatForm::isMessagePinned(ChatLogIdx idx) const
{
    if (!pinnedMessages || idx == kNoChatTarget) return false;
    const auto& item = chatLog.at(idx);
    const QString pinId = computePinId(item);
    if (pinId.isEmpty()) return false;
    const auto entries = pinnedMessages->loadAll();
    for (const auto& entry : entries) {
        if (entry.fingerprint == pinId) {
            return true;
        }
    }
    return false;
}

void GenericChatForm::refreshPinnedMessage()
{
    if (!pinnedMessageBar || !pinnedMessages) return;
    const auto entries = pinnedMessages->loadAll();
    pinnedMessageBar->setVisible(!entries.isEmpty());
    pinnedVisibleIdx = kNoChatTarget;
    if (entries.isEmpty()) {
        pinnedCycleIndex = 0;
        return;
    }
    if (pinnedCycleIndex < 0 || pinnedCycleIndex >= entries.size()) {
        pinnedCycleIndex = 0;
    }
    const auto& pinned = entries.at(pinnedCycleIndex);
    const auto idx = findPinnedMessage(pinned);
    pinnedVisibleIdx = idx;
    QString preview = idx != kNoChatTarget ? extractPinPreview(chatLog.at(idx)) : pinned.preview;
    if (preview.isEmpty()) {
        preview = tr("点击查看");
    }
    pinnedMessageBar->setToolTip(
        tr("置顶内容：%1\n点击定位消息，右键可取消置顶。").arg(preview));
    const QString prefix = entries.size() > 1
        ? tr("置顶 (%1/%2)：").arg(pinnedCycleIndex + 1).arg(entries.size())
        : tr("置顶：");
    const QString fullText = prefix + preview;
    const int availWidth = pinnedMessageBar->width() - 24;
    if (availWidth > 60) {
        pinnedMessageBar->setText(
            pinnedMessageBar->fontMetrics().elidedText(fullText, Qt::ElideRight, availWidth));
    } else {
        pinnedMessageBar->setText(fullText);
    }
}

void GenericChatForm::clearPinnedMessage()
{
    if (!pinnedMessages) return;
    const auto entries = pinnedMessages->loadAll();
    if (entries.isEmpty()) {
        refreshPinnedMessage();
        return;
    }
    const int idx = qBound(0, pinnedCycleIndex, entries.size() - 1);
    const auto target = entries.at(idx);
    if (!pinnedMessages->remove(target)) {
        refreshPinnedMessage();
        QMessageBox::warning(this, tr("取消置顶失败"), tr("无法保存设置，请检查磁盘空间及权限。"));
        return;
    }
    emit unpinMessageRequested(target.fingerprint);
    refreshPinnedMessage();
}

void GenericChatForm::clearAllPinnedMessages()
{
    if (!pinnedMessages) return;
    const auto entries = pinnedMessages->loadAll();
    if (!pinnedMessages->clearAll()) {
        refreshPinnedMessage();
        QMessageBox::warning(this, tr("取消置顶失败"), tr("无法保存设置，请检查磁盘空间及权限。"));
        return;
    }
    for (const auto& entry : entries) {
        emit unpinMessageRequested(entry.fingerprint);
    }
    pinnedCycleIndex = 0;
    refreshPinnedMessage();
}

void GenericChatForm::togglePinnedMessage()
{
    if (!pinnedMessages || replyTargetIdx == kNoChatTarget) return;
    const auto& item = chatLog.at(replyTargetIdx);
    if (item.getContentType() == ChatLogItem::ContentType::message
        && item.getContentAsMessage().message.isRecalled) {
        return;
    }
    const QString pinId = computePinId(item);
    const QString preview = extractPinPreview(item);
    const PinnedMessageStore::Entry entry{pinId, item.getSender().toString(),
                                          item.getTimestamp().toMSecsSinceEpoch(), preview};
    if (!entry.valid()) return;
    if (isMessagePinned(replyTargetIdx)) {
        if (!pinnedMessages->removeByFingerprint(pinId)) {
            QMessageBox::warning(this, tr("取消置顶失败"), tr("无法保存设置，请检查磁盘空间及权限。"));
            return;
        }
        emit unpinMessageRequested(pinId);
    } else {
        if (!pinnedMessages->add(entry)) {
            QMessageBox::warning(this, tr("置顶失败"), tr("无法保存设置，请检查磁盘空间及权限。"));
            return;
        }
        pinnedCycleIndex = pinnedMessages->loadAll().indexOf(entry);
        emit pinMessageRequested(pinId, preview);
    }
    refreshPinnedMessage();
}

void GenericChatForm::handleIncomingPin(const QString& messageId, const ToxPk& senderPk,
                                        const QString& preview)
{
    if (!pinnedMessages || messageId.isEmpty()) {
        return;
    }
    PinnedMessageStore::Entry entry{messageId, senderPk.toString(), 0, preview};
    const ChatLogIdx idx = findPinnedMessage(entry);
    if (idx != kNoChatTarget) {
        const auto& item = chatLog.at(idx);
        entry.sender = item.getSender().toString();
        entry.timeMs = item.getTimestamp().toMSecsSinceEpoch();
        const QString localPreview = extractPinPreview(item);
        if (!localPreview.isEmpty()) {
            entry.preview = localPreview;
        }
    }
    if (!entry.valid()) {
        entry.sender = chat->getPersistentId().toString();
    }
    if (pinnedMessages->add(entry)) {
        const auto all = pinnedMessages->loadAll();
        const int pos = all.indexOf(entry);
        if (pos >= 0) {
            pinnedCycleIndex = pos;
        }
        refreshPinnedMessage();
    }
}

void GenericChatForm::handleIncomingUnpin(const QString& messageId)
{
    if (!pinnedMessages || messageId.isEmpty()) {
        return;
    }
    pinnedMessages->removeByFingerprint(messageId);
    refreshPinnedMessage();
}

void GenericChatForm::jumpToPinnedMessage()
{
    if (!pinnedMessages) return;
    const auto entries = pinnedMessages->loadAll();
    if (entries.isEmpty()) {
        refreshPinnedMessage();
        return;
    }
    if (pinnedCycleIndex < 0 || pinnedCycleIndex >= entries.size()) {
        pinnedCycleIndex = 0;
    }
    const ChatLogIdx idx = findPinnedMessage(entries.at(pinnedCycleIndex));
    if (idx == kNoChatTarget) {
        QMessageBox::information(this, tr("消息暂未加载"), tr("该置顶消息当前不在已加载的消息范围中，或已被清除。右键顶部提示可取消置顶。"));
        if (entries.size() > 1) {
            pinnedCycleIndex = (pinnedCycleIndex + 1) % entries.size();
        }
        refreshPinnedMessage();
        return;
    }
    chatWidget->jumpToIdx(idx);
    if (entries.size() > 1) {
        pinnedCycleIndex = (pinnedCycleIndex + 1) % entries.size();
    }
    refreshPinnedMessage();
}

/* 回复选中消息：显示回复预览栏 */
void GenericChatForm::onReplyMessageClicked()

{
    if (replyTargetIdx == kNoChatTarget) return;
    const ChatLogItem& item = chatLog.at(replyTargetIdx);
    if (item.getContentType() != ChatLogItem::ContentType::message) return;
    const ChatLogMessage& msg = item.getContentAsMessage();
    if (msg.message.isRecalled) return;
    const QString senderName = resolveToxPk(item.getSender());
    const QString preview = msg.message.content.left(50);
    replyPreviewLabel->setText(tr("回复 %1：%2").arg(senderName, preview));
    // 先暂停底栏重绘并同步刷新分割高度，避免回复栏出现时输入框先被压缩再弹回导致忽闪。
    QWidget* foot = replyPreviewBar ? replyPreviewBar->parentWidget() : nullptr;
    if (foot) foot->setUpdatesEnabled(false);
    replyPreviewBar->show();
    if (composerHeight) composerHeight->refresh();
    if (foot) foot->setUpdatesEnabled(true);
    msgEdit->requestInputFocus();
    // 标记回复进行中，菜单关闭时不会误清理目标索引，直到发送或取消
    replyActive = true;
}

/* 取消回复：隐藏回复栏，清除目标，重新评估输入框高度 */
void GenericChatForm::cancelReply()
{
    qDebug().nospace() << "[InputHeight] cancelReply: oldFoot=" << bodySplitter->sizes().value(1)
                       << " replyBarWasVisible=" << replyPreviewBar->isVisible();
    replyTargetIdx = kNoChatTarget;
    replyActive = false;
    QWidget* foot = replyPreviewBar ? replyPreviewBar->parentWidget() : nullptr;
    if (foot) foot->setUpdatesEnabled(false);
    replyPreviewBar->hide();
    if (composerHeight) composerHeight->refresh();
    if (foot) foot->setUpdatesEnabled(true);
    msgEdit->forceResizeToContent();
}

/* 编辑消息：回填到输入框，等待用户修改后发送 */
void GenericChatForm::onEditMessageClicked()
{
    if (editTargetIdx == kNoChatTarget) return;
    const ChatLogItem& item = chatLog.at(editTargetIdx);
    if (item.getContentType() != ChatLogItem::ContentType::message) return;
    const ChatLogMessage& msg = item.getContentAsMessage();
    if (msg.message.isRecalled) return;

    // 回填消息文本到输入框（去掉残留HTML标记）
    QString plainContent = msg.message.content;
    static const QRegularExpression htmlTag(QStringLiteral("<[^>]*>"));
    plainContent.remove(htmlTag);
    msgEdit->setPlainText(plainContent.trimmed());
    msgEdit->requestInputFocus();
    // editTargetIdx 保持不变，onSendTriggered 会检测到并发送编辑指令；
    // 标记编辑进行中，菜单关闭时不会误清理目标索引
    editInProgress = true;
}

/* 转发对话框：点击外部关闭的全局事件过滤器 */
class ForwardOutsideClickFilter : public QObject {
public:
    explicit ForwardOutsideClickFilter(QDialog* dlg_, QObject* parent = nullptr)
        : QObject(parent), m_dlg(dlg_) {}
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (!m_dlg || !m_dlg->isVisible()) return false;
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                QWidget* w = qobject_cast<QWidget*>(obj);
                if (w && !m_dlg->isAncestorOf(w) && w != m_dlg) {
                    m_dlg->reject();
                    return false;
                }
            }
        }
        return false;
    }
private:
    QDialog* m_dlg = nullptr;
};

/* 无边框窗口拖拽过滤器 */
class ForwardDragFilter : public QObject {
public:
    explicit ForwardDragFilter(QDialog* dlg_, QObject* parent = nullptr)
        : QObject(parent), m_dlg(dlg_) {}
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (!m_dlg) return false;
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                m_dragging = true;
                m_dragStart = me->globalPosition().toPoint() - m_dlg->pos();
                return false;
            }
        }
        if (event->type() == QEvent::MouseMove && m_dragging) {
            auto* me = static_cast<QMouseEvent*>(event);
            m_dlg->move(me->globalPosition().toPoint() - m_dragStart);
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease) {
            m_dragging = false;
            return false;
        }
        return false;
    }
private:
    QDialog* m_dlg = nullptr;
    bool m_dragging = false;
    QPoint m_dragStart;
};

/* 生成圆形头像 */
static QPixmap makeCircleAvatar(const QPixmap& src, int size)
{
    QPixmap avatar = src;
    if (avatar.isNull()) return avatar;
    int as = qMin(avatar.width(), avatar.height());
    avatar = avatar.copy((avatar.width() - as) / 2, (avatar.height() - as) / 2, as, as);
    QPixmap circle(size, size);
    circle.fill(Qt::transparent);
    {
        QPainter p(&circle);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addEllipse(0, 0, size, size);
        p.setClipPath(clip);
        p.drawPixmap(0, 0, size, size, avatar);
    }
    return circle;
}

/* 转发消息：Signal 风格两步式弹窗（选人 → 预览+备注+发送） */
/* 【自定义】转发菜单分派：文本消息→转发对话框（选用户→下一步→编辑+表情→发送）；文件/图片→转发文件对话框 */
void GenericChatForm::onForwardMessageTriggered()
{
    // 文本消息走内容快照（点中的当下就取好，不依赖聊天记录当前状态）
    if (forwardTargetEntry.isValid()) {
        onForwardMessageClicked();
        return;
    }

    // 文件/图片转发需要读取文件条目本身，用索引
    if (forwardTargetIdx != kNoChatTarget) {
        onForwardFileClicked();
    }
}

/* 【自定义】转发文件/图片：选择目标联系人/群后直接重新发送该文件 */
/* 【自定义】"选择消息"菜单项：进入/退出选择模式（Signal 风格多选） */
void GenericChatForm::onSelectMessagesTriggered()
{
    if (chatWidget->isSelectingMessages()) {
        chatWidget->setSelectingMessages(false);
    } else {
        chatWidget->setSelectingMessages(true);
    }
    updateMessageSelectionUi();
}

/* 【自定义】选择消息数量变化时刷新两个菜单项的文案与可见性（仅高级气泡模式启用） */
void GenericChatForm::updateMessageSelectionUi()
{
    const bool bubble = (settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble);
    if (!bubble) {
        // 普通模式不开放多选转发，保持官方旧版行为
        selectMessagesAction->setVisible(false);
        forwardSelectedAction->setVisible(false);
        return;
    }
    const int n = chatWidget->selectedMessages().size();
    if (chatWidget->isSelectingMessages()) {
        selectMessagesAction->setText(n > 0 ? tr("取消选择 (%1)").arg(n) : tr("取消选择"));
        forwardSelectedAction->setVisible(n > 0);
        forwardSelectedAction->setText(n > 0 ? tr("转发选中消息 (%1)").arg(n) : QString());
    } else {
        selectMessagesAction->setText(tr("选择消息"));
        forwardSelectedAction->setVisible(false);
    }
}

/* 【转发】把勾选的多条消息一次性转发（可多选目标，逐条发送）
 *
 * 与单条转发共用同一个转发组件，这里只负责把选中的多条提取成条目快照。
 */
void GenericChatForm::onForwardSelectedTriggered()
{
    const Forward::EntryList entries = Forward::EntryBuilder::fromChatLogSelection(
        chatLog, chatWidget->selectedMessages(), tr("未知"), Forward::kMaxForwardEntries);

    chatWidget->setSelectingMessages(false);  // 转发后退出选择模式

    if (!entries.isEmpty()) {
        Forward::Dialog::Context ctx{core, settings, style, smileyPack, friendList,
                                      conferenceList, profile, this};
        Forward::Dialog::exec(ctx, entries);
    }

    updateMessageSelectionUi();
}

void GenericChatForm::onForwardFileClicked()
{
    if (forwardTargetIdx == kNoChatTarget) {
        return;
    }
    const ChatLogItem& item = chatLog.at(forwardTargetIdx);
    if (item.getContentType() != ChatLogItem::ContentType::fileTransfer) {
        return;
    }
    const ToxFile file = item.getContentAsFile().file;
    QString filePath = file.filePath;
    // 【自定义修改】原文件丢失/被移动时，让用户重新选择该文件后再转发，而不是直接报错
    if (filePath.isEmpty() || !QFile::exists(filePath)) {
        const QString startDir = filePath.isEmpty()
            ? QDir::homePath()
            : QFileInfo(filePath).dir().path();
        const QString picked = QFileDialog::getOpenFileName(
            this, tr("转发文件"), startDir, QStringLiteral("All files (*)"));
        if (picked.isEmpty()) {
            ErrorLog::record("forward_file", "source file missing, user cancelled re-pick", 3,
                             QStringLiteral("path=%1").arg(filePath));
            return;
        }
        filePath = picked;
    }

    const auto bgColor = style.getColor(Style::ColorPalette::GroundBase);
    const bool light = Style::isLightColor(bgColor);
    const QString scrollHandle = light ? QStringLiteral("#66404040") : QStringLiteral("#4dc8c8c8");
    const QString scrollHover = light ? QStringLiteral("#a0404040") : QStringLiteral("#80c8c8c8");
    const auto borderColor = Style::themedBorder(bgColor);
    const auto textColor = style.getColor(Style::ColorPalette::MainText);
    const auto statusColor = style.getColor(Style::ColorPalette::MainText).darker(130);

    const QString commonSheet = QStringLiteral(
        "QDialog { background: %1; border: 1px solid %2; border-radius: 10px; }"
        "QLabel#sectionTitle { font-size: 10px; font-weight: bold; color: %3; padding: 4px 12px 2px; }"
        "QPushButton.contactBtn { text-align: left; padding: 4px 10px; border-radius: 0px;"
        "  background: transparent; border: none; color: %4; font-size: 12px; }"
        "QPushButton.contactBtn:hover { background: %2; }"
        "QScrollArea { background: transparent; border: none; }"
        "QScrollBar:vertical { background: transparent; width: 4px; border-radius: 2px; }"
        "QScrollBar::handle:vertical { background: %5; border-radius: 2px; min-height: 16px; }"
        "QScrollBar::handle:vertical:hover { background: %6; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
    ).arg(bgColor.name(), borderColor.name(), statusColor.name(), textColor.name(),
          scrollHandle, scrollHover);

    QDialog dlg(this);
    dlg.setWindowTitle(tr("转发文件"));
    dlg.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::CustomizeWindowHint);
    dlg.setFixedSize(300, 380);
    dlg.setModal(true);
    dlg.setStyleSheet(commonSheet);
    PopupWindowShape::apply(&dlg, style);

    auto* mainLayout = new QVBoxLayout(&dlg);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    auto* titleBar = new QWidget;
    titleBar->setFixedHeight(34);
    titleBar->setStyleSheet("background: transparent;");
    titleBar->setCursor(Qt::SizeAllCursor);
    auto* dragFilter = new ForwardDragFilter(&dlg, titleBar);
    titleBar->installEventFilter(dragFilter);
    auto* titleLayout = new QHBoxLayout(titleBar);
    titleLayout->setContentsMargins(10, 0, 6, 0);
    auto* titleLabel = new QLabel(tr("转发文件"));
    titleLabel->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600; color: %1;").arg(textColor.name()));
    titleLayout->addWidget(titleLabel);
    titleLayout->addStretch();
    auto* closeBtn = new QPushButton("\u00D7");
    closeBtn->setFixedSize(24, 24);
    closeBtn->setCursor(Qt::PointingHandCursor);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    titleLayout->addWidget(closeBtn);
    mainLayout->addWidget(titleBar);

    auto* fileNameLabel = new QLabel(QStringLiteral("%1 \u00B7 %2")
                                         .arg(file.fileName,
                                              getHumanReadableSize(file.progress.getFileSize())));
    fileNameLabel->setStyleSheet(QStringLiteral(
        "QLabel { background: transparent; color: %1; font-size: 11px; font-weight: bold;"
        "  padding: 6px 12px; border-bottom: 1px solid %2; }"
    ).arg(textColor.name(), borderColor.name()));
    fileNameLabel->setWordWrap(true);
    mainLayout->addWidget(fileNameLabel);

    auto* scrollArea = new QScrollArea;
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setAutoFillBackground(false);
    scrollArea->viewport()->setAutoFillBackground(false);

    auto* listWidget = new QWidget;
    listWidget->setStyleSheet("background: transparent;");
    auto* listLayout = new QVBoxLayout(listWidget);
    listLayout->setContentsMargins(0, 2, 0, 4);
    listLayout->setSpacing(0);

    auto makeRow = [&](QWidget* icon, const QString& name, std::function<void()> send) {
        auto* btn = new QPushButton;
        btn->setObjectName("contactBtn");
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFixedHeight(38);
        auto* btnLayout = new QHBoxLayout(btn);
        btnLayout->setContentsMargins(4, 4, 4, 4);
        btnLayout->setSpacing(8);
        icon->setFixedSize(26, 26);
        btnLayout->addWidget(icon);
        auto* nameLabel = new QLabel(name);
        nameLabel->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 500; color: %1;").arg(textColor.name()));
        btnLayout->addWidget(nameLabel, 1);
        connect(btn, &QPushButton::clicked, &dlg, send);
        listLayout->addWidget(btn);
    };

    auto* friendsTitle = new QLabel(tr("好友"));
    friendsTitle->setObjectName("sectionTitle");
    listLayout->addWidget(friendsTitle);
    for (Friend* f : friendList.getAllFriends()) {
        QPixmap avatar = makeCircleAvatar(profile.loadAvatar(f->getPublicKey(), f->getDisplayedName()), 26);
        auto* avatarLabel = new QLabel;
        avatarLabel->setPixmap(avatar);
        const uint32_t friendId = f->getId();
        makeRow(avatarLabel, f->getDisplayedName(),
                [this, &dlg, friendId, pk = f->getPublicKey(), file, filePath]() {
                    // 【自定义】转发选择好友发送文件前的网络质量确认（公用守卫）
                    if (!confirmPoorNetworkBeforeSendFile(pk)) {
                        return;  // 暂不发送：留在选择窗口，等用户决定
                    }
                    core.getCoreFile()->sendFile(friendId, file.fileName, filePath,
                                                 static_cast<long long>(file.progress.getFileSize()));
                    dlg.accept();
                });
    }

    auto* groupsTitle = new QLabel(tr("群聊"));
    groupsTitle->setObjectName("sectionTitle");
    listLayout->addWidget(groupsTitle);
    for (Conference* conf : conferenceList.getAllConferences()) {
        QPixmap groupPixmap(26, 26);
        groupPixmap.fill(Qt::transparent);
        {
            QPainter p(&groupPixmap);
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(borderColor);
            p.setPen(Qt::NoPen);
            p.drawEllipse(0, 0, 26, 26);
            p.setFont(QFont(QStringLiteral("Segoe UI Emoji"), 11));
            p.setPen(textColor);
            p.drawText(QRect(0, 0, 26, 26), Qt::AlignCenter, QStringLiteral("\U0001F465"));
        }
        auto* groupIcon = new QLabel;
        groupIcon->setPixmap(groupPixmap);
        const uint32_t confId = conf->getId();
        makeRow(groupIcon, conf->getDisplayedName(), [this, &dlg, confId, file, filePath]() {
            core.getCoreFile()->sendConferenceFile(confId, file.fileName, filePath,
                                                   static_cast<long long>(file.progress.getFileSize()));
            dlg.accept();
        });
    }

    listLayout->addStretch();
    scrollArea->setWidget(listWidget);
    mainLayout->addWidget(scrollArea, 1);

    dlg.exec();
}

/* 【转发】单条文本消息转发：取内容快照后交给转发组件处理
 *
 * 【Bug 修复·选错消息】原来这里把 forwardTargetIdx（索引）传给转发对话框，
 * 由对话框自己去聊天记录取内容。菜单弹出到用户点"转发"之间，聊天区仍在跑
 * 事件循环（分页装入、历史回收、重排），索引与内容的对应关系已经不可靠，
 * 于是出现"点 D 的消息、发出去却是 F 的消息"。
 * 现在在菜单构建阶段就把内容快照下来（见 onChatContextMenuRequested /
 * onDotsMenuRequested 里的 forwardTargetEntry），这里只负责转发，不再回头取。
 */
void GenericChatForm::onForwardMessageClicked()
{
    if (!forwardTargetEntry.isValid()) {
        return;
    }

    Forward::Dialog::Context ctx{core, settings, style, smileyPack, friendList, conferenceList,
                                  profile, this};
    Forward::Dialog::exec(ctx, Forward::EntryList{forwardTargetEntry});

    // 转发完成后清掉快照，避免下次误用旧内容
    forwardTargetEntry = Forward::Entry();
}

/* 【自定义】转发：选择目标联系人/群后发送当前选中的那条消息（已去掉批量勾选） */
/* 【自定义】转发对话框（批量转发共用）：预览 N 条消息 → 勾选好友/群 → 逐条发送 */
/* 收藏/取消收藏选中消息 */
void GenericChatForm::onFavoriteMessageClicked()
{
    if (favoriteTargetIdx == kNoChatTarget) {
        return;
    }
    const ChatLogItem& item = chatLog.at(favoriteTargetIdx);
    if (item.getContentType() != ChatLogItem::ContentType::message) {
        return;
    }
    const ChatLogMessage& msg = item.getContentAsMessage();
    if (msg.message.isRecalled) {
        return;
    }

    const QString messageId = computeMessageId(item);
    const QString chatKey = chat->getPersistentId().toString();
    FavoritesManager& manager = FavoritesManager::getInstance();
    if (manager.isFavorite(messageId, chatKey)) {
        manager.removeFavorite(messageId, chatKey);
        return;
    }

    FavoriteMessage fav;
    fav.chatKey = chatKey;
    fav.isConference = (dynamic_cast<const Conference*>(chat) != nullptr);
    fav.chatName = chat->getDisplayedName();
    fav.messageId = messageId;
    fav.senderName = item.getDisplayName().isEmpty() ? item.getSender().toString()
                                                     : item.getDisplayName();
    fav.content = msg.message.content;
    fav.timestamp = item.getTimestamp();
    manager.addFavorite(fav);
}

/* 从消息生成确定性消息 ID（SHA256(sender_pubkey + content) 前16位）
 * 关键：不包含时间戳。发送端和接收端的时间戳永远不同（发送时间 vs 接收时间），
 * 但 sender_pubkey 在两端相同：发送端 item.getSender() = selfPk，
 * 接收端 item.getSender() = friendPk = 发送端的 selfPk。
 * 因此 SHA256(sender_pubkey + content) 两端一致，编辑/撤回可以正确匹配。 */
QString GenericChatForm::computeMessageId(const ChatLogItem& item){
    const ChatLogMessage& msg = item.getContentAsMessage();
    return FriendControlProtocol::contentDigest(msg.message.content);
}

/* 【自定义修复】获取消息的跨端稳定标识：优先使用存储的 NGC messageId（两端一致），
 * 为空（旧消息/历史加载）时退回 computeMessageId 兼容。 */
QString GenericChatForm::getItemMessageId(const ChatLogItem& item)
{
    const ChatLogMessage& cm = item.getContentAsMessage();
    if (!cm.message.messageId.isEmpty()) {
        return cm.message.messageId;
    }
    return computeMessageId(item);
}

/* 处理收到的撤回指令：遍历 chatLog 查找匹配 messageId 的消息并标记为已撤回 */
bool GenericChatForm::applyMessageReaction(const QString& messageId, const QString& reaction)
{
    if (messageId.isEmpty() || reaction.isEmpty()) return false;
    ChatLogIdx match = kNoChatTarget;
    const ChatLogIdx first = chatLog.getFirstIdx();
    const ChatLogIdx next = chatLog.getNextIdx();
    for (ChatLogIdx idx = first; idx < next; idx = ChatLogIdx(idx.get() + 1)) {
        const ChatLogItem& item = chatLog.at(idx);
        if (item.getContentType() != ChatLogItem::ContentType::message
            || getItemMessageId(item) != messageId) continue;
        match = idx;
    }
    if (match == kNoChatTarget) return false;
    ChatLogItem& item = const_cast<ChatLogItem&>(chatLog.at(match));
    auto& msg = item.getContentAsMessage().message;
    if (msg.messageId.isEmpty()) {
        msg.messageId = messageId;
    }
    if (!msg.reactions.contains(reaction)) {
        msg.reactions.append(reaction);
        emit chatLog.itemUpdated(match);
    }
    MessageEditManager::getInstance().recordReaction(messageId, reaction, msg.timestamp);
    return true;
}

ChatLogIdx GenericChatForm::findMatchingMessageIdx(const QString& messageId,
                                                   const ToxPk& expectedSender, bool includeVoice) const
{
    if (messageId.isEmpty()) {
        return kNoChatTarget;
    }
    const ChatLogIdx firstIdx = chatLog.getFirstIdx();
    const ChatLogIdx end = chatLog.getNextIdx();
    for (ChatLogIdx idx = end; idx > firstIdx;) {
        idx = ChatLogIdx(idx.get() - 1);
        const ChatLogItem& item = chatLog.at(idx);
        if (!expectedSender.isEmpty() && item.getSender() != expectedSender) {
            continue;
        }
        if (includeVoice && item.getContentType() == ChatLogItem::ContentType::fileTransfer
            && VoiceMessageRecall::id(item.getContentAsFile().file) == messageId) return idx;
        if (item.getContentType() != ChatLogItem::ContentType::message) continue;
        const ChatLogMessage& cm = item.getContentAsMessage();
        if (FriendControlProtocol::matchesMessageId(messageId, item.getSender().toString(),
                                                    cm.message.content, cm.message.messageId)) {
            return idx;
        }
    }
    return kNoChatTarget;
}

bool GenericChatForm::validateEditContentLength(const QString& newContent)
{
    Q_UNUSED(newContent);
    return true;
}

/* 处理收到的撤回指令：从新到旧查找匹配 messageId 的消息并标记为已撤回 */
bool GenericChatForm::handleIncomingRecall(const QString& messageId, const ToxPk& expectedSender)
{
    if (expectedSender.isEmpty()) return false;
    const ChatLogIdx idx = findMatchingMessageIdx(messageId, expectedSender, true);
    if (idx != kNoChatTarget) {
        removeRecalledItem(idx, messageId);
        return true;
    }
    if (messageId.startsWith(QStringLiteral("f17e"))) {
        VoiceMessageRecall::remember(expectedSender, messageId);
        if (auto history = profile.getHistory())
            history->removeVoiceMessage(chat->getPersistentId(), expectedSender, messageId);
    }
    return false;
}

/* 处理收到的编辑指令：从新到旧查找匹配 messageId 的消息并替换内容 */
bool GenericChatForm::handleIncomingEdit(const QString& messageId, const QString& newContent,
                                         const ToxPk& expectedSender)
{
    const ChatLogIdx idx = findMatchingMessageIdx(messageId, expectedSender);
    if (idx != kNoChatTarget) {
        ChatLogItem& mutableItem = const_cast<ChatLogItem&>(chatLog.at(idx));
        ChatLogMessage& msg = mutableItem.getContentAsMessage();
        const QDateTime targetTime = msg.message.timestamp;
        const QString persistId =
            expectedSender.isEmpty()
                ? messageId
                : FriendControlProtocol::senderContentDigest(mutableItem.getSender().toString(),
                                                             msg.message.content);
        qDebug().nospace() << "[EditRecv] MATCH sender=" << mutableItem.getSender().toString()
                           << " id=" << messageId;
        msg.message.content = newContent;
        msg.message.isEdited = true;
        emit chatLog.itemUpdated(idx);
        // 【自定义】持久化编辑记录，离线补发/重启后历史加载时仍可应用
        MessageEditManager::getInstance().recordEdit(persistId, newContent, targetTime);
        return true;
    }
    const ChatLogIdx end = chatLog.getNextIdx();
    // 【诊断】编辑接收：遍历 chatLog 无匹配
    qWarning().nospace() << "[EditRecv] NO MATCH in " << (end.get() - chatLog.getFirstIdx().get())
                         << " items, id=" << messageId;
    // 【诊断】打印每条 item 的 sender + id + 内容摘要，定位两端消息ID不一致的根因
    ChatLogIdx dumpIdx = chatLog.getFirstIdx();
    while (dumpIdx < end) {
        const ChatLogItem& item = chatLog.at(dumpIdx);
        if (item.getContentType() == ChatLogItem::ContentType::message) {
            const ChatLogMessage& msg = item.getContentAsMessage();
            qWarning().nospace() << "[EditRecv] item sender=" << item.getSender().toString()
                                 << " id=" << getItemMessageId(item)
                                 << " len=" << msg.message.content.size()
                                 << " content=" << msg.message.content.left(80);
        } else {
            qWarning().nospace() << "[EditRecv] item type=" << static_cast<int>(item.getContentType());
        }
        dumpIdx = ChatLogIdx(dumpIdx + 1);
    }
    // 【自定义】即使当前 chatLog 未命中（历史尚未加载），也持久化，以备后续重放
    MessageEditManager::getInstance().recordEdit(messageId, newContent, QDateTime());
    return false;
}

bool GenericChatForm::handleIncomingReaction(const QString& messageId, const QString& reaction,
                                             const ToxPk& expectedSender)
{
    const ChatLogIdx idx = findMatchingMessageIdx(messageId, expectedSender);
    if (idx == kNoChatTarget) {
        return false;
    }
    ChatLogItem& mutableItem = const_cast<ChatLogItem&>(chatLog.at(idx));
    ChatLogMessage& msg = mutableItem.getContentAsMessage();
    if (reaction.isEmpty()) {
        if (!msg.message.reactions.isEmpty()) {
            msg.message.reactions.clear();
            emit chatLog.itemUpdated(idx);
        }
        return true;
    }
    if (!msg.message.reactions.contains(reaction)) {
        msg.message.reactions.append(reaction);
        emit chatLog.itemUpdated(idx);
    }
    return true;
}

/* 【自定义】外部文件拖入：拖拽到聊天窗口（消息区/空白区）统一走粘贴文件同款流程 */
void GenericChatForm::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void GenericChatForm::dragMoveEvent(QDragMoveEvent* event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void GenericChatForm::dropEvent(QDropEvent* event)
{
    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }

    QStringList paths;
    const auto urls = event->mimeData()->urls();
    for (const QUrl& url : urls) {
        if (!url.isLocalFile()) {
            continue;  // 非本地 URL（超链接等）不当作文件
        }
        paths.append(url.toLocalFile());
    }
    if (paths.isEmpty()) {
        event->ignore();
        return;
    }

    qInfo() << "拖拽文件进入聊天窗口, 数量:" << paths.size()
            << "首个:" << paths.first();
    event->acceptProposedAction();
    onFilesPasted(paths);
}

/* 【自定义】发送文件前的网络质量确认（公用守卫）：
 * 对方信号 1 格/离线/网络波动时弹窗询问是否继续，返回 true=继续发送。
 * 选文件、拖放直发、点发送按钮、转发选择好友四处发文件入口共用这一个检查。 */
bool GenericChatForm::confirmPoorNetworkBeforeSendFile(const ToxPk& friendPk)
{
    const auto quality = NetworkQualityMonitor::instance().qualityFor(friendPk);
    const int bars = quality.first;
    const bool fluctuating = quality.second;
    if (bars > 1 && !fluctuating) {
        return true;  // 网络一般及以上：不打扰，直接放行
    }

    QString reason;
    if (bars <= 0) {
        reason = tr("对方已离线");
    } else if (fluctuating) {
        reason = tr("对方网络正在波动");
    } else {
        reason = tr("对方信号仅 %1 格").arg(bars);
    }

    return messageBoxManager.askQuestion(
        tr("对方网络不佳"),
        tr("%1，现在发送文件可能很慢或失败。\n建议先提醒对方刷新网络，或等网络恢复后再发送。\n\n"
           "仍要现在发送吗？")
            .arg(reason),
        tr("继续发送"), tr("暂不发送"), false);
}

QStringList GenericChatForm::collectLocalDropFiles(const QList<QUrl>& urls) const
{
    QStringList paths;
    for (const QUrl& url : urls) {
        if (!url.isLocalFile()) {
            continue;
        }

        const QFileInfo info(url.toLocalFile());
        if (!info.exists()) {
            continue;
        }

        const QString path = info.canonicalFilePath().isEmpty() ? info.absoluteFilePath()
                                                                 : info.canonicalFilePath();
        if (!paths.contains(path)) {
            paths.append(path);
        }
    }
    return paths;
}

/* 处理粘贴或拖放文件：文件夹先打包为 zip，其余存入待发送列表，显示提示标签，切换按钮为发送模式 */
void GenericChatForm::onFilesPasted(const QStringList& filePaths)
{
    QStringList processed;
    processed.reserve(filePaths.size());
    for (const QString& path : filePaths) {
        const QFileInfo fi(path);
        if (!fi.exists()) {
            continue;
        }
        if (fi.isDir()) {
            const QString zipPath = packFolderToZip(path);
            if (zipPath.isEmpty()) {
                QMessageBox::warning(this, tr("打包失败"),
                                     tr("qTox 无法将文件夹 %1 打包为 zip").arg(fi.fileName()));
                continue;
            }
            if (!m_pendingPastedFiles.contains(zipPath) && !processed.contains(zipPath)) {
                processed.append(zipPath);
            }
        } else {
            const QString normalizedPath = fi.canonicalFilePath().isEmpty() ? fi.absoluteFilePath()
                                                                              : fi.canonicalFilePath();
            if (!m_pendingPastedFiles.contains(normalizedPath)
                && !processed.contains(normalizedPath)) {
                processed.append(normalizedPath);
            }
        }
    }
    m_pendingPastedFiles.append(processed);
    updatePasteFilesPreview();
    updateActionButtonMode();
    if (!processed.isEmpty() && msgEdit) {
        msgEdit->setFocus();
    }
}

/* 将文件夹打包为标准 zip（store 方式），输出到应用数据目录，失败返回空串 */
QString GenericChatForm::packFolderToZip(const QString& path)
{
    const QString folderName = QFileInfo(path).fileName();
    QDir(settings.getPaths().getAppDataDirPath()).mkpath("images");
    const QString zipPath =
        QString("%1images%2qTox_Folder_%3.zip")
            .arg(settings.getPaths().getAppDataDirPath())
            .arg(QDir::separator())
            .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss.zzz"));

    if (qtox::createFolderZip(path, zipPath)) {
        return zipPath;
    }
    return QString();
}

/* 发送前按设置压缩待发送图片：返回压缩后的文件路径列表，未压缩/失败保留原路径 */
QStringList GenericChatForm::compressImagesForSend(const QStringList& paths)
{
    const auto level = settings.getImageCompressionLevel();
    if (level == Settings::ImageCompressionLevel::NoCompression) {
        return paths;
    }

    QStringList result;
    result.reserve(paths.size());
    for (const QString& path : paths) {
        result.append(compressImageFile(path, level));
    }
    return result;
}

QString GenericChatForm::compressImageFile(const QString& path,
                                           Settings::ImageCompressionLevel level)
{
    QImage image;
    {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        if (!reader.canRead()) {
            return path;
        }
        image = reader.read();
    }
    if (image.isNull()) {
        return path;
    }

    int quality = 90;
    switch (level) {
    case Settings::ImageCompressionLevel::High:
        quality = 90;
        break;
    case Settings::ImageCompressionLevel::Balanced:
        quality = 70;
        break;
    case Settings::ImageCompressionLevel::Low:
        quality = 40;
        break;
    case Settings::ImageCompressionLevel::NoCompression:
        return path;
    }

    QDir(settings.getPaths().getAppDataDirPath()).mkpath("images");
    const QString base =
        QString("%1images%2qTox_Image_%3")
            .arg(settings.getPaths().getAppDataDirPath())
            .arg(QDir::separator())
            .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss.zzz"));

    QString outPath;
    if (image.hasAlphaChannel()) {
        // 含透明通道的图片保留 PNG 无损，避免破坏透明背景
        outPath = base + QStringLiteral(".png");
        QImageWriter writer(outPath, "PNG");
        writer.setCompression(9);
        if (!writer.write(image)) {
            return path;
        }
    } else {
        outPath = base + QStringLiteral(".jpg");
        QImageWriter writer(outPath, "JPEG");
        writer.setQuality(quality);
        if (!writer.write(image)) {
            return path;
        }
    }

    // 压缩后反而更大（如小尺寸原图）时保留原图
    if (QFileInfo(outPath).size() >= QFileInfo(path).size()) {
        QFile::remove(outPath);
        return path;
    }
    return outPath;
}

void GenericChatForm::updatePasteFilesPreview()
{
    QLayoutItem* child;
    while ((child = pasteFilesLayout->takeAt(0)) != nullptr) {
        if (child->widget()) {
            child->widget()->hide();
            child->widget()->deleteLater();
        }
        delete child;
    }

    if (m_pendingPastedFiles.isEmpty()) {
        pasteFilesScroll->hide();
        return;
    }

    static const QStringList imageExts = {"png", "jpg", "jpeg", "gif", "bmp", "webp", "svg"};
    QFileIconProvider iconProvider;
    const QColor base = style.getColor(Style::ColorPalette::GroundBase);
    const bool light = Style::isLightColor(base);
    const QColor cardBg = Style::themedInputBackground(base);
    const QColor dimText = light ? QColor(130, 130, 130) : QColor(150, 150, 150);
    const QColor faintText = light ? QColor(160, 160, 160) : QColor(120, 120, 120);

    for (const QString& filePath : m_pendingPastedFiles) {
        QFileInfo fi(filePath);
        const bool isImage = imageExts.contains(fi.suffix().toLower());

        if (isImage) {
            auto* card = new QWidget;
            card->setFixedSize(140, 160);
            card->setStyleSheet(
                QStringLiteral("QWidget { background: %1; border-radius: 6px; }").arg(cardBg.name())
            );

            auto* vLayout = new QVBoxLayout(card);
            vLayout->setContentsMargins(5, 5, 5, 2);
            vLayout->setSpacing(4);

            QPixmap thumb(filePath);
            if (thumb.isNull()) {
                thumb = QPixmap(120, 120);
                thumb.fill(Qt::darkGray);
            }
            thumb = thumb.scaled(120, 120, Qt::KeepAspectRatio, Qt::SmoothTransformation);

            // 这里只展示图片，使用图片控件，避免按钮胶囊遮罩裁掉右上角的移除入口。
            auto* thumbLabel = new QLabel;
            thumbLabel->setFixedSize(130, 120);
            thumbLabel->setPixmap(thumb);
            thumbLabel->setAlignment(Qt::AlignCenter);
            // 缩略图只作预览，点击不再打开图片编辑器

            auto* removeBtn = new QPushButton(QStringLiteral("\u00D7"));
            removeBtn->setFixedSize(22, 22);
            removeBtn->setCursor(Qt::PointingHandCursor);
            removeBtn->setStyleSheet(
                "QPushButton { border: none; border-radius: 11px;"
                "  padding: 0; min-width: 0; min-height: 0;"
                "  background: rgba(0,0,0,0.5); color: white; font-size: 14px;"
                "  font-weight: bold; }"
                "QPushButton:hover { background: #c44; }"
            );
            QString pathCopy2 = filePath;
            connect(removeBtn, &QPushButton::clicked, this, [this, pathCopy2]() {
                removePastedFile(pathCopy2);
            });

            removeBtn->setParent(thumbLabel);
            removeBtn->move(thumbLabel->width() - 24, 2);
            removeBtn->raise();

            vLayout->addWidget(thumbLabel, 0, Qt::AlignCenter);

            auto* nameLabel = new QLabel(fi.fileName());
            nameLabel->setAlignment(Qt::AlignCenter);
            nameLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 10px; background: transparent;").arg(dimText.name()));
            nameLabel->setFixedWidth(130);
            QFontMetrics fm(nameLabel->font());
            QString elidedName = fm.elidedText(fi.fileName(), Qt::ElideRight, 128);
            nameLabel->setText(elidedName);

            vLayout->addWidget(nameLabel, 0, Qt::AlignCenter);

            pasteFilesLayout->addWidget(card);
            card->show();
        } else {
            auto* card = new QWidget;
            auto* hLayout = new QHBoxLayout(card);
            hLayout->setContentsMargins(2, 0, 2, 0);
            hLayout->setSpacing(4);

            QIcon icon = iconProvider.icon(fi);
            auto* iconBtn = new QPushButton;
            iconBtn->setIcon(icon);
            iconBtn->setIconSize(QSize(32, 32));
            iconBtn->setFixedSize(36, 36);
            iconBtn->setFlat(true);
            iconBtn->setToolTip(filePath);
            iconBtn->setCursor(Qt::PointingHandCursor);

            auto* nameLabel = new QLabel(fi.fileName());
            nameLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(dimText.name()));

            qint64 size = fi.size();
            QString sizeStr;
            if (size < 1024)
                sizeStr = QString::number(size) + " B";
            else if (size < 1024 * 1024)
                sizeStr = QString::number(size / 1024) + " KB";
            else
                sizeStr = QString::number(size / (1024 * 1024)) + " MB";
            auto* sizeLabel = new QLabel(sizeStr);
            sizeLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 10px;").arg(faintText.name()));

            auto* removeBtn = new QPushButton(QStringLiteral("\u00D7"));
            removeBtn->setFixedSize(18, 18);
            removeBtn->setCursor(Qt::PointingHandCursor);
            removeBtn->setStyleSheet(QStringLiteral("border: none; font-size: 14px; color: %1;").arg(dimText.name()));
            QString pathCopy = filePath;
            connect(removeBtn, &QPushButton::clicked, this, [this, pathCopy]() {
                removePastedFile(pathCopy);
            });

            hLayout->addWidget(iconBtn);
            hLayout->addWidget(nameLabel, 1);
            hLayout->addWidget(sizeLabel);
            hLayout->addWidget(removeBtn);

            pasteFilesLayout->addWidget(card);
            card->show();
        }
    }

    pasteFilesScroll->show();
    pasteFilesLayout->invalidate();
    pasteFilesPreview->updateGeometry();
    contentLayout->invalidate();
    contentLayout->activate();
    updatePastePreviewSize();
}

void GenericChatForm::updatePastePreviewSize()
{
    if (!pasteFilesScroll || m_pendingPastedFiles.isEmpty()) return;
    const int width = qMax(1, pasteFilesScroll->viewport()->width());
    const int needed = pasteFilesLayout->heightForWidth(width);
    const int cap = qMax(1, qRound(175 * Style::uiScaleFactor()));
    if (pasteFilesPreview->minimumHeight() != needed) pasteFilesPreview->setMinimumHeight(needed);
    const int height = qMin(needed, cap);
    if (pasteFilesScroll->height() != height) pasteFilesScroll->setFixedHeight(height);
}

void GenericChatForm::removePastedFile(const QString& filePath)
{
    m_pendingPastedFiles.removeAll(filePath);
    updatePasteFilesPreview();
    updateActionButtonMode();
}

void GenericChatForm::updateActionButtonMode()
{
    // 【自定义埋点】输入响应耗时检测（每次按键触发）；>16ms 视为输入卡顿
    QElapsedTimer inputTimer;
    inputTimer.start();

    if (isRecording) {
        return;
    }
    bool hasText = !msgEdit->toPlainText().trimmed().isEmpty();
    bool hasPendingFile = !m_pendingVoiceFile.isEmpty();
    // 如果语音标记文本已从输入框中被用户手动删除，清除待发送状态
    if (hasPendingFile && !m_voiceMarkerText.isEmpty()) {
        if (!msgEdit->toPlainText().contains(m_voiceMarkerText)) {
            m_pendingVoiceFile.clear();
            m_voiceMarkerText.clear();
            hasPendingFile = false;
            hasText = !msgEdit->toPlainText().trimmed().isEmpty();
        }
    }
    bool sendMode = hasText || hasPendingFile || m_pendingImagePreview || !m_pendingPastedFiles.isEmpty();

    const qint64 inputMs = inputTimer.elapsed();
    if (inputMs > 16) {
        qWarning().nospace() << "[InputLag] updateActionButtonMode took " << inputMs
                             << "ms (THRESHOLD 16ms)";
    }

    // 【修复】模式没变化时无需重建图标/提示，直接返回，避免每次按键都重新加载 SVG 图标拖慢输入
    if (sendMode == lastSendMode) {
        return;
    }
    lastSendMode = sendMode;

#ifdef Q_OS_ANDROID
    actionButton->setProperty("micMode", false);
    actionButton->setProperty("mobileAttachmentMode", !sendMode);
    actionButton->setToolTip(sendMode ? tr("发送") : tr("发送文件"));
    updateActionButtonIcon();return;
#else
    actionButton->setProperty("micMode", !sendMode);
#endif
    actionButton->setToolTip(sendMode ? tr("发送") : tr("麦克风"));
    updateActionButtonIcon();
}

void GenericChatForm::startRecordingUI()
{
    isRecording = true;
#ifdef Q_OS_ANDROID
    inputStack->setCurrentWidget(mobileHoldControl);
#else
    inputStack->setCurrentIndex(1);
#endif
    // // 显示录音面板
    // 【修复】不再把输入区锁成单行固定高度：保持与输入框一致的高度，
    // 录音面板拉伸填满整个输入区、元素垂直居中，视觉上与输入框占位完全一致
    recordingTimeLabel->setText("00:00");
    recordingElapsed.start();
    recordingTimer->start();
    // 录音时按键变红，提示点击即停止录音
    lastSendMode = -1;                       // 哨兵：录音态不经过 updateActionButtonMode，强制下次无条件刷新
    actionButton->setProperty("micMode", false);
    actionButton->setProperty("recording", true);
    actionButton->setChecked(true);
    updateActionButtonIcon();
    actionButton->setToolTip(tr("录音中"));
}

void GenericChatForm::stopRecordingUI(bool focus)
{
    isRecording = false;
    recordingTimer->stop();
#ifdef Q_OS_ANDROID
    inputStack->setCurrentWidget(mobileVoiceMode?mobileHoldControl:static_cast<QWidget*>(msgEdit));
#else
    inputStack->setCurrentIndex(0); // show msgEdit
#endif
    actionButton->setChecked(false);
    actionButton->setProperty("recording", false);
#ifndef Q_OS_ANDROID
    if (focus) msgEdit->requestInputFocus(true); // 后台转换完成时不抢其他会话的焦点。
#endif
    updateActionButtonMode();
}

void GenericChatForm::updateActionButtonIcon()
{
    const bool micMode = actionButton->property("micMode").toBool();
    const bool recording = actionButton->property("recording").toBool();
    const bool online = QString(actionButton->property("online").toString()) != "false";

    const auto apply = [&](QAbstractButton* button, const QString& name) {
        QString icon = name;
        if (!online && name.endsWith(QStringLiteral(".svg"))) {
            icon.chop(4);
            icon += QStringLiteral("Off.svg");
            if (name == QStringLiteral("micButtonRed.svg")) icon = QStringLiteral("voiceButtonOff.svg");
        }
        ChatControlAppearance::applyIcon(button, style, settings, icon, 22, 32);
    };
    emoteButton->setProperty("online", online ? "true" : "false");
    apply(emoteButton, QStringLiteral("emoteButton.svg"));
    attachMenuButton->setOnline(online);
#ifdef Q_OS_ANDROID
    if(auto* toggle=dynamic_cast<MobileIconButton*>(mobileVoiceToggle)){toggle->setVoiceAvailability(online,style.controlAccent(QColor("#3cc963")));}
#endif
#ifdef Q_OS_ANDROID
    if (!recording && actionButton->property("mobileAttachmentMode").toBool()) {
        apply(actionButton, QStringLiteral("fileButton.svg"));
        return;
    }
#endif
    if (recording) {
        apply(actionButton, QStringLiteral("micButtonRed.svg"));
    } else if (micMode) {
        apply(actionButton, QStringLiteral("voiceButton.svg"));
    } else {
        apply(actionButton, QStringLiteral("sendButton.svg"));
    }
}

void GenericChatForm::onActionButtonClicked()
{
#ifdef Q_OS_ANDROID
    if(!isRecording && (!msgEdit->toPlainText().trimmed().isEmpty() || !m_pendingVoiceFile.isEmpty() || !m_pendingPastedFiles.isEmpty() || m_pendingImagePreview)){
        onSendTriggered();
        QTimer::singleShot(0,this,[this]{if(!mobileVoiceMode && isVisible()){msgEdit->requestInputFocus(true);QGuiApplication::inputMethod()->show();}});
    } else if (!isRecording && m_pendingVoiceFile.isEmpty()) {
        onAttachFilesClicked();
    }
    return;
#endif

    if (isRecording) {
        onVoicePressed();
    } else if (!msgEdit->toPlainText().trimmed().isEmpty()
               || !m_pendingVoiceFile.isEmpty()
               || !m_pendingPastedFiles.isEmpty()) {
        // 有文本、待发送语音或粘贴文件 → 发送
        onSendTriggered();
    } else {
        onVoicePressed();
    }
}

void GenericChatForm::onSendTriggered()
{
    auto msg = msgEdit->toPlainText();

    const bool isAction = msg.startsWith(ChatForm::ACTION_PREFIX, Qt::CaseInsensitive);
    if (isAction) {
        msg.remove(0, ChatForm::ACTION_PREFIX.length());
    }

    if (msg.isEmpty()) {
        return;
    }

    if (editInProgress && editTargetIdx != kNoChatTarget && !validateEditContentLength(msg)) {
        return;
    }

    msgEdit->setLastMessage(msg);
    msgEdit->clear();

    // 编辑模式：发送编辑指令替换原消息内容（仅在用户真正点击过"编辑"菜单时才进入）
    if (editInProgress && editTargetIdx != kNoChatTarget) {
        const ChatLogItem& item = chatLog.at(editTargetIdx);
        if (item.getContentType() == ChatLogItem::ContentType::message
            && item.getSender() == core.getSelfPublicKey()) {
        const QString messageId = getItemMessageId(item);
            // 【诊断】编辑发送：打印原始消息的 sender PK 与内容、计算出的 messageId，便于排查对方端不匹配问题
            qDebug().nospace() << "[EditSend] sender=" << item.getSender().toString()
                               << " id=" << messageId
                               << " localMsg=" << (item.getSender() == core.getSelfPublicKey())
                               << " len=" << item.getContentAsMessage().message.content.size()
                               << " content=" << item.getContentAsMessage().message.content.left(80);
            // 本地替换内容并标记已编辑
            ChatLogItem& mutableItem = const_cast<ChatLogItem&>(item);
            ChatLogMessage& mutableMsg = mutableItem.getContentAsMessage();
            mutableMsg.message.content = msg;
            mutableMsg.message.isEdited = true;
            emit chatLog.itemUpdated(editTargetIdx);
            // 【自定义】持久化编辑记录（携带被编辑消息的原始时间戳）
            MessageEditManager::getInstance().recordEdit(messageId, msg, mutableMsg.message.timestamp);
            // 发送编辑指令给对方
            emit editMessageRequested(messageId, msg);
            editTargetIdx = kNoChatTarget;
            editInProgress = false;
            return;
        }
        editTargetIdx = kNoChatTarget;
        editInProgress = false;
    }
    // 非编辑模式：若曾有残留的编辑目标（只打开过菜单未点编辑），一并清除，避免污染下一次发送
    editTargetIdx = kNoChatTarget;
    editInProgress = false;

    // 如果有回复目标且确实处于回复流程，保存回复元数据并立即取消回复栏；
    // 若只是打开过菜单未点回复（replyActive=false），则清除残留目标，避免污染本次发送
    QString savedReplyToId;
    QString savedReplyContent;
    QString savedReplySenderName;
    if (replyActive && replyTargetIdx != kNoChatTarget) {
        const ChatLogItem& targetItem = chatLog.at(replyTargetIdx);
        if (targetItem.getContentType() == ChatLogItem::ContentType::message) {
            savedReplyToId = getItemMessageId(targetItem);
            const ChatLogMessage& targetMsg = targetItem.getContentAsMessage();
            savedReplyContent = targetMsg.message.content.left(100);
            savedReplySenderName = targetItem.getDisplayName();
        }
        cancelReply();
    } else {
        // 非回复流程：清掉可能残留的回复目标，防止下一条消息被误挂引用
        replyTargetIdx = kNoChatTarget;
        replyActive = false;
    }

    // 正文和引用帧由消息调度器一起发送、一起重试，避免离线或发送队列满时错配。
    messageDispatcher.sendMessage(isAction, msg, savedReplyToId, savedReplyContent,
                                  savedReplySenderName);
    if (auto* widget = Widget::getInstance()) widget->playSentMessageSound();

    // 注入回复元数据到本地chatLog
    if (!savedReplyToId.isEmpty()) {
        const ChatLogIdx lastIdx = ChatLogIdx(chatLog.getNextIdx().get() - 1);
        ChatLogItem& lastItem = const_cast<ChatLogItem&>(chatLog.at(lastIdx));
        if (lastItem.getContentType() == ChatLogItem::ContentType::message) {
            ChatLogMessage& chatMsg = lastItem.getContentAsMessage();
            chatMsg.message.replyToId = savedReplyToId;
            chatMsg.message.replyContent = savedReplyContent;
            chatMsg.message.replySenderName = savedReplySenderName;
            emit chatLog.itemUpdated(lastIdx);
        }
    }
}


void GenericChatForm::ensureEmoticonsWidget()
{
    if (m_emoticonsWidget != nullptr) return;
    QElapsedTimer emoteTimer;
    emoteTimer.start();

    m_emoticonsWidget = new EmoticonsWidget(smileyPack, settings, style, this);
    connect(m_emoticonsWidget, &EmoticonsWidget::insertEmoticon, this,
            &GenericChatForm::onEmoteInsertRequested);
    connect(m_emoticonsWidget, &EmoticonsWidget::buildFinished, this,
            &GenericChatForm::onEmoticonsBuilt);
    m_emoticonsWidget->installEventFilter(this);

    const qint64 emoteMs = emoteTimer.elapsed();
    if (emoteMs > 100) {
        qWarning().nospace() << "[EmoteLag] EmoticonsWidget prepare took " << emoteMs
                             << "ms (THRESHOLD 100ms)";
    }
}

void GenericChatForm::onEmoteButtonClicked()
{
#ifdef Q_OS_ANDROID
    MobileEmojiPicker::open(emoteButton,MobilePalette::palette(style),[this](const QString& emoji){msgEdit->insertPlainText(emoji);});return;
#endif
    if (smileyPack.getEmoticons().empty())
        return;

    QWidget* sender = qobject_cast<QWidget*>(QObject::sender());
    if (sender == nullptr)
        return;

    ensureEmoticonsWidget();
    m_emoteSender = sender;

    // 面板尺寸固定，首批表情已就绪；余下图标分片补齐，无需等待全部构建。
    showEmoticonsMenu();
}

void GenericChatForm::onEmoticonsBuilt()
{
    if (!m_emoteShowPending) {
        return;
    }
    showEmoticonsMenu();
}

void GenericChatForm::showEmoticonsMenu()
{
    if (m_emoticonsWidget == nullptr || m_emoteSender.isNull() || m_emoteShowPending) {
        return;
    }

    // QMenu::popup() 在这个复用面板状态下不会真正显示（实测 visible=false）。
    // 推迟到下一轮事件循环，并直接定位后 show()，避免点击释放事件干扰弹窗。
    m_emoteShowPending = true;
    EmoticonsWidget* widget = m_emoticonsWidget;
    QPointer<QWidget> sender = m_emoteSender;
    QTimer::singleShot(0, this, [this, widget, sender]() {
        m_emoteShowPending = false;
        if (widget == nullptr || sender.isNull()) {
            return;
        }
        widget->resetView();
        const QPoint pos = sender->mapToGlobal(QPoint(0, -widget->sizeHint().height()));
        widget->setGeometry(QRect(pos, widget->sizeHint()));
        widget->show();
        widget->raise();
    });
}

void GenericChatForm::onEmoteInsertRequested(QString str)
{
    QWidget* sender = qobject_cast<QWidget*>(QObject::sender());
    if (sender != nullptr)
        msgEdit->insertPlainText(str);

    msgEdit->requestInputFocus();
}

void GenericChatForm::onCopyLogClicked()
{
    chatWidget->copySelectedText();
}

void GenericChatForm::focusInput()
{
    msgEdit->requestInputFocus();
}



void GenericChatForm::setColorizedNames(bool enable)
{
    chatWidget->setColorizedNames(enable);
}

void GenericChatForm::addSystemInfoMessage(const QDateTime& datetime, SystemMessageType messageType,
                                           SystemMessage::Args messageArgs)
{
    SystemMessage systemMessage;
    systemMessage.messageType = messageType;
    systemMessage.timestamp = datetime;
    systemMessage.args = std::move(messageArgs);
    chatLog.addSystemMessage(systemMessage);
}

QDateTime GenericChatForm::getTime(const ChatLine::Ptr& chatLine)
{
    if (chatLine) {
        // 【自定义】气泡模式无时间戳列，改用消息保存的时间
        auto* msg = dynamic_cast<ChatMessage*>(chatLine.get());
        if (msg != nullptr && msg->isBubbleMode() && msg->getMessageDate().isValid()) {
            return msg->getMessageDate();
        }

        auto* const timestamp = qobject_cast<Timestamp*>(chatLine->getContent(2));

        if (timestamp != nullptr) {
            return timestamp->getTime();
        }
        return {};
    }

    return {};
}


void GenericChatForm::clearChatArea()
{
    clearChatArea(/* confirm = */ true, /* inform = */ true);
}

void GenericChatForm::clearChatArea(bool confirm, bool inform)
{
    if (confirm) {
        QMessageBox confirmation(QMessageBox::Question, tr("确认"),
            tr("确定清空当前会话的全部消息吗？\n软件默认附件目录中关联的图片、文件和语音也会删除；配置文件和自定义路径中的文件将保留。"),
            QMessageBox::Yes | QMessageBox::No, this);
        confirmation.setDefaultButton(QMessageBox::No);
        confirmation.setEscapeButton(QMessageBox::No);
        style.applyThemeToMessageBox(&confirmation);
        if (confirmation.exec() != QMessageBox::Yes) {
            return;
        }
    }

    /* 【修复·清空后消息复活】
     * 原先只 chatWidget->clear() —— 只清内存显示，数据库记录原封不动。
     * 对方随后发来一条消息触发历史同步，已清空的消息就被重新拉回界面。
     * 现在连历史库一起清，保证"清空"是真的清空、不会复活。 */
    const size_t removed = chatLog.clearAllMessages();
    if (removed == std::numeric_limits<size_t>::max()) {
        QMessageBox failure(QMessageBox::Warning, tr("清空失败"),
            tr("历史记录未能清空，消息和附件已保留，请稍后重试。"), QMessageBox::Ok, this);
        style.applyThemeToMessageBox(&failure);
        failure.exec();
        return;
    }
    chatWidget->clear();
    clearPinnedMessage();
    /* 索引已归零，视图行容器必须整体重建，否则新消息与旧行索引错位 */
    chatWidget->rebuildAfterHistoryReset();

    if (inform)
        addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::cleared, {});

    /* 只在确实清掉了东西时留一条记录，避免"没什么可清"也提示吓人 */
    if (removed > 0) {
        qInfo() << "[ChatClear] 已清空本会话历史消息" << removed << "条";
    }
}

void GenericChatForm::onSelectAllClicked()
{
    chatWidget->selectAll();
}

void GenericChatForm::hideEvent(QHideEvent* event)
{
    hideFileMenu();
#ifdef Q_OS_ANDROID
    if(auto* hold=dynamic_cast<MobileHoldButton*>(mobileHoldControl))hold->cancel();
#endif
    QWidget::hideEvent(event);
}

void GenericChatForm::resizeEvent(QResizeEvent* event)
{
    adjustFileMenuPosition();
    QWidget::resizeEvent(event);
}

bool GenericChatForm::eventFilter(QObject* object, QEvent* event)
{
    if (pasteFilesScroll && object == pasteFilesScroll->viewport() && event->type() == QEvent::Resize)
        updatePastePreviewSize();
    // 【自定义】Ctrl+A 全选消息：焦点不在输入框时转发给 chatWidget
    if (event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if ((key->modifiers() & Qt::ControlModifier) && key->key() == Qt::Key_A) {
            if (chatWidget && object != msgEdit) {
                chatWidget->selectAll();
                key->accept();
                return true;
            }
        }
    }

    // 【自定义】Ctrl+C优先复制选中的气泡消息
    if (event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if ((key->modifiers() & Qt::ControlModifier) && key->key() == Qt::Key_C) {
            qDebug() << "[CopyDebug] eventFilter: Ctrl+C caught, object=" << object->metaObject()->className();
            if (chatWidget) {
                auto msgs = chatWidget->selectedMessages();
                qDebug() << "[CopyDebug] eventFilter: selectedMessages count=" << msgs.size()
                         << "selectingMessages flag check needed";
                if (!msgs.isEmpty()) {
                    qDebug() << "[CopyDebug] eventFilter: calling copySelectedText, count=" << msgs.size();
                    chatWidget->copySelectedText();
                    return true;
                } else {
                    qDebug() << "[CopyDebug] eventFilter: no selected messages, passing through";
                }
            }
        }
    }

    auto* ev = qobject_cast<EmoticonsWidget*>(object);
    if ((ev != nullptr) && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        msgEdit->sendKeyEvent(key);
        msgEdit->requestInputFocus();
        return false;
    }

    return false;
}

void GenericChatForm::quoteSelectedText()
{
    const QString selectedText = chatWidget->getSelectedText();

    if (selectedText.isEmpty())
        return;

    QString quote = selectedText;

    quote.insert(0, "> ");
    quote.replace(QRegularExpression(QString("\r\n|[\r\n\u2028\u2029]")), QString("\n> "));
    quote.append("\n");

    msgEdit->append(quote);
}

/* 【自定义】引用/回复合并：有选中文字→引用选中文字；无选中→整条消息转引用块插入输入框顶部 */
void GenericChatForm::onQuoteOrReplyClicked()
{
    const QString selectedText = chatWidget->getSelectedText();
    if (!selectedText.isEmpty()) {
        quoteSelectedText();
        return;
    }

    if (replyTargetIdx == kNoChatTarget) {
        return;
    }
    const ChatLogItem& item = chatLog.at(replyTargetIdx);
    if (item.getContentType() != ChatLogItem::ContentType::message) {
        return;
    }
    const ChatLogMessage& msg = item.getContentAsMessage();
    if (msg.message.isRecalled) {
        return;
    }

    QString quote = QStringLiteral("> ") + msg.message.content;
    quote.replace(QRegularExpression(QStringLiteral("\r\n|[\r\n\u2028\u2029]")),
                  QStringLiteral("\n> "));
    quote.append(QStringLiteral("\n"));

    msgEdit->moveCursor(QTextCursor::Start);
    msgEdit->insertPlainText(quote);
    msgEdit->requestInputFocus();
}

/* 菜单打开时已保存内容，点击时不再回查索引或重新判断选区。 */
void GenericChatForm::onCopyMessageClicked()
{
    chatWidget->copyText(copyMessageText);
}

void GenericChatForm::copyLink()
{
    const QString linkText = copyLinkAction->data().toString();
    auto* clipboard = QApplication::clipboard();
    clipboard->setText(linkText, QClipboard::Clipboard);
    if (clipboard->supportsSelection()) {
        clipboard->setText(linkText, QClipboard::Selection);
    }
}

void GenericChatForm::searchFormShow()
{
    if (searchForm->isHidden()) {
        searchForm->show();
        searchForm->setFocusEditor();
    }
}

void GenericChatForm::onLoadHistory()
{
    LoadHistoryDialog dlg(&chatLog);
    if (dlg.exec() != 0) {
        chatWidget->jumpToDate(dlg.getFromDate().date());
    }
}

void GenericChatForm::onExportChat()
{
    const QString path =
        QFileDialog::getSaveFileName(Q_NULLPTR, tr("保存聊天记录"), QString(),
                                     tr("文本文件 (*.txt)"));
    if (path.isEmpty()) {
        return;
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qWarning() << "无法打开聊天记录文件用于写入" << path;
        return;
    }

    QString buffer;
    QDate lastDate;
    for (auto i = chatLog.getFirstIdx(); i < chatLog.getNextIdx(); ++i) {
        const auto& item = chatLog.at(i);
        if (item.getContentType() != ChatLogItem::ContentType::message) {
            continue;
        }

        QDateTime dt = item.getTimestamp();
        QDate curDate = dt.date();
        if (curDate != lastDate) {
            if (!buffer.isEmpty()) {
                buffer += '\n';
            }
            buffer += QStringLiteral("【日期】") % curDate.toString(QStringLiteral("yyyy-MM-dd")) % '\n';
            lastDate = curDate;
        }

        QString timestamp = dt.time().toString(QStringLiteral("hh:mm:ss"));
        QString author = item.getDisplayName();
        QString content = item.getContentAsMessage().message.content;

        buffer += QStringLiteral("[%1] %2: %3\n").arg(timestamp, author, content);
    }
    file.write(buffer.toUtf8());
    file.close();
}

void GenericChatForm::goToCurrentDate()
{
    chatWidget->jumpToIdx(chatLog.getNextIdx());
}

void GenericChatForm::retranslateUi()
{
    actionButton->setToolTip(tr("麦克风/发送"));
    emoteButton->setToolTip(tr("表情"));
    attachMenuButton->retranslate();
    recallMessageAction->setText(tr("撤回消息"));
    clearAction->setText(tr("清空消息"));
    quoteAction->setText(tr("引用选中文本"));
    replyAction->setText(tr("回复"));
    quoteReplyAction->setText(tr("回复消息"));
    copyMessageAction->setText(tr("复制消息"));
    editMessageAction->setText(tr("编辑消息"));
    forwardMessageAction->setText(tr("转发消息"));
    favoriteMessageAction->setText(tr("加入收藏"));
    copyLinkAction->setText(tr("复制链接地址"));
    loadHistoryAction->setText(tr("加载记录"));
    exportChatAction->setText(tr("导出消息"));
}

#ifdef Q_OS_ANDROID
void GenericChatForm::onActionPressed()
{
    if(!mobileVoiceMode || isRecording)return;
    onVoicePressed();
}
void GenericChatForm::onActionReleased()
{
    if(!isRecording)return;
    onVoicePressed();
    if(mobileVoiceSendOnRelease && !m_pendingVoiceFile.isEmpty())onSendTriggered();
    else {
        if(!m_pendingVoiceFile.isEmpty())QFile::remove(m_pendingVoiceFile);
        m_pendingVoiceFile.clear();
        if(!m_voiceMarkerText.isEmpty()) {
            QString text=msgEdit->toPlainText();text.remove(m_voiceMarkerText);
            msgEdit->setPlainText(text);m_voiceMarkerText.clear();
        }
        updateActionButtonMode();
    }
}

#endif

bool GenericChatForm::canHandleVoiceRecording(Widget& widget)
{
    auto& recorder=widget.getVoiceRecorder();
    if (recorder.isProcessing() || (recorder.isRecording() && !widget.ownsVoiceRecording(this))) {
        QToolTip::showText(actionButton->mapToGlobal(QPoint()),tr("请先结束其他录音或等待语音转换完成。"),actionButton);
        return false;
    }
    return true;
}
bool GenericChatForm::startOwnedVoiceRecording(Widget& widget)
{
    disconnect(m_voiceFailConnection);
    if (!widget.startVoiceRecording(this)) return false;
    m_ownedVoiceRecorder=&widget.getVoiceRecorder();
    m_ownedVoiceSession=m_ownedVoiceRecorder->sessionId();
    return true;
}
void GenericChatForm::finishOwnedVoiceRecording(Widget& widget)
{
    if (!widget.ownsVoiceRecording(this)) return;
    disconnect(m_voiceFailConnection);disconnect(m_voiceResultConnection);disconnect(m_voiceProgressConnection);
    auto& recorder=widget.getVoiceRecorder();
    m_voiceResultConnection=connect(&recorder,&VoiceRecorder::finished,this,[this](const QString& path){
        disconnect(m_voiceFailConnection);disconnect(m_voiceResultConnection);disconnect(m_voiceProgressConnection);
        m_ownedVoiceRecorder.clear();
        actionButton->setEnabled(true);recordingPauseButton->setEnabled(true);
        recordingDiscardButton->setToolTip(tr("取消录音"));
        stopRecordingUI(isVisible());
        m_pendingVoiceFile=path;
        m_voiceMarkerText.clear();
        onSendTriggered();
    });
    m_voiceFailConnection=connect(&recorder,&VoiceRecorder::failed,this,[this](const QString& reason){
        disconnect(m_voiceFailConnection);disconnect(m_voiceResultConnection);disconnect(m_voiceProgressConnection);
        m_ownedVoiceRecorder.clear();
        actionButton->setEnabled(true);recordingPauseButton->setEnabled(true);
        stopRecordingUI(isVisible());
        addSystemInfoMessage(QDateTime::currentDateTime(),SystemMessageType::voiceConversionFailed,
            {reason.isEmpty()?tr("没有生成可用音频。"):reason,{}, {}, {}});
    });
    m_voiceProgressConnection=connect(&recorder,&VoiceRecorder::processingProgress,this,[this](const QString& stage){
        recordingTimer->stop();recordingTimeLabel->setText(stage);
        recordingPauseButton->setEnabled(false);actionButton->setEnabled(false);
        recordingDiscardButton->setToolTip(tr("取消转换"));
    });
    widget.stopVoiceRecording();
}
void GenericChatForm::cancelOwnedVoiceRecording()
{
    disconnect(m_voiceFailConnection);disconnect(m_voiceResultConnection);disconnect(m_voiceProgressConnection);
    if (m_ownedVoiceRecorder && m_ownedVoiceRecorder->sessionId()==m_ownedVoiceSession)
        m_ownedVoiceRecorder->cancel();
    m_ownedVoiceRecorder.clear();m_pendingVoiceFile.clear();m_voiceMarkerText.clear();
    if (lastVoiceRecordStartIdx!=kNoChatTarget) {
        chatLog.removeMessage(lastVoiceRecordStartIdx);lastVoiceRecordStartIdx=kNoChatTarget;
    }
    actionButton->setEnabled(true);recordingPauseButton->setEnabled(true);
    recordingDiscardButton->setToolTip(tr("取消录音"));stopRecordingUI();
    addSystemInfoMessage(QDateTime::currentDateTime(),SystemMessageType::voiceRecordCancelled,{});
}
