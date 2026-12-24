/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/chatlog/chatmessage.h"
#include "src/core/toxpk.h"
#include "src/model/ichatlog.h"
#include "src/persistence/settings.h"
#include "src/widget/forward/forwardtypes.h"

#include <limits>
#include <memory>

#include <QAction>
#include <QCursor>
#include <QElapsedTimer>
#include <QMenu>
#include <QPointer>
#include <QUrl>
#include <QWidget>

/**
 * Spacing in px inserted when the author of the last message changes
 * @note Why the hell is this a thing? surely the different font is enough?
 *        - Even a different font is not enough – TODO #1307 ~~zetok
 */

class ChatFormHeader;
class ChatWidget;
class RoundedFrame;
class ChatTextEdit;
class Chat;
class ContentLayout;
class CroppingLabel;
class ComposerHeightController;
class EmoticonsWidget;
class FlyoutOverlayWidget;
class GenericNetCamView;
class FlowLayout;
class MaskablePixmapWidget;
class SearchForm;
class QMenu;
class QScrollArea;
class Widget;
class VoiceRecorder;

class QLabel;
class QPushButton;
class AttachMenuButton;
class QSplitter;
class QStackedWidget;
class QTimer;
class QNetworkAccessManager;
class QNetworkReply;
class QToolButton;
class QVBoxLayout;
#include "src/widget/tool/pinnedmessagestore.h"

class IMessageDispatcher;
struct Message;
class DocumentCache;
class SmileyPack;
class Settings;
class Style;
class IMessageBoxManager;
class FriendList;
class Profile;

namespace Ui {
class MainWindow;
}

#ifdef SPELL_CHECKING
namespace Sonnet {
class SpellCheckDecorator;
}
#endif

class GenericChatForm : public QWidget
{
    Q_OBJECT
public:
    GenericChatForm(const Core& core_, const Chat* chat, IChatLog& chatLog_,
                    IMessageDispatcher& messageDispatcher_, DocumentCache& documentCache,
                    SmileyPack& smileyPack, Settings& settings, Style& style,
                    IMessageBoxManager& messageBoxmanager, FriendList& friendList,
                    ConferenceList& conferenceList, Profile& profile_, QWidget* parent_ = nullptr);
    ~GenericChatForm() override;

    void setName(const QString& newName);
    virtual void show(ContentLayout* contentLayout_);

    void addSystemInfoMessage(const QDateTime& datetime, SystemMessageType messageType,
                              SystemMessage::Args messageArgs);
    QString resolveToxPk(const ToxPk& pk);
    QDateTime getLatestTime() const;

signals:
    void messageInserted();
    void recallMessageRequested(const QString& messageId);  // 用户点击撤回消息，由子类处理网络发送
    void editMessageRequested(const QString& messageId,      // 用户点击编辑消息，发送编辑指令
                              const QString& newContent);
    void replyRequested(const QString& messageId, const QString& replyContent, const QString& message);  // 用户发送引用回复，子类处理
    void reactRequested(const QString& messageId, const QString& reaction);      // 用户发送消息反应，子类处理
    void pinMessageRequested(const QString& messageId, const QString& preview);  // 用户置顶消息/文件，子类处理同步
    void unpinMessageRequested(const QString& messageId);                        // 用户取消置顶，子类处理同步

public slots:
    void clearChatArea();
    void focusInput();
    void setColorizedNames(bool enable);
    virtual void reloadTheme();

protected slots:
    void onChatContextMenuRequested(QPoint pos);
    void onDotsMenuRequested(QPoint pos);  // 【自定义】气泡三点按钮的精简菜单
    virtual void onActionButtonClicked();
    virtual void onScreenshotClicked() = 0;
    virtual void onSendTriggered();
    virtual void onAttachFilesClicked() = 0;   // 附件菜单：发送文件（不限类型）
    virtual void onAttachFolderClicked() = 0;  // 附件菜单：发送文件夹
    virtual void onVoicePressed() {}
    void onEmoteButtonClicked();
    void onEmoteInsertRequested(QString str);
    void onEmoticonsBuilt();   // 【性能修复】表情面板分片构建完成后再弹出，避免面板内容跳动
    void onCopyLogClicked();
    void clearChatArea(bool confirm, bool inform);
    void onSelectAllClicked();
    void showFileMenu();
    void hideFileMenu();
    void quoteSelectedText();
    void onQuoteOrReplyClicked();       // 【自定义】引用/回复合并：有选中文字→引用文字；无→整条转引用块
    void onCopyMessageClicked();        // 复制菜单打开时已确定的选区或正文
    void onRecallMessageClicked();  // 撤回选中消息
    void onReplyMessageClicked();   // 回复选中消息
    void onEditMessageClicked();    // 编辑消息：回填到输入框
    void onForwardMessageClicked(); // 【转发】单条文本消息转发（内容快照已就绪）
    void onForwardMessageTriggered(); // 【转发】菜单分派：文本消息→转发对话框；文件→转发文件
    void onForwardFileClicked();      // 【转发】转发文件/图片：重新发送到目标联系人/群
    void onSelectMessagesTriggered();  // 【自定义】选择消息模式开关
    void updateMessageSelectionUi();  // 【自定义】刷新选择消息相关菜单项
    void onForwardSelectedTriggered(); // 【转发】转发选中的多条消息
    void onFavoriteMessageClicked();// 收藏/取消收藏选中消息
    void cancelReply();             // 取消回复
    static QString computeMessageId(const ChatLogItem& item);  // 从消息生成确定性ID
    static QString getItemMessageId(const ChatLogItem& item);  // 跨端稳定标识：优先 NGC messageId
    bool applyMessageReaction(const QString& messageId, const QString& reaction);
    ChatLogIdx findMatchingMessageIdx(const QString& messageId,
                                      const ToxPk& expectedSender = ToxPk{}, bool includeVoice = false) const;
    void removeRecalledItem(ChatLogIdx idx, const QString& messageId);
    bool handleIncomingRecall(const QString& messageId,  // 处理收到的撤回指令，返回是否找到并标记
                              const ToxPk& expectedSender = ToxPk{});
    void handleIncomingPin(const QString& messageId, const ToxPk& senderPk, const QString& preview);
    void handleIncomingUnpin(const QString& messageId);
    bool handleIncomingEdit(const QString& messageId,     // 处理收到的编辑指令，替换消息内容
                            const QString& newContent,
                            const ToxPk& expectedSender = ToxPk{});
    bool handleIncomingReaction(const QString& messageId,
                                const QString& reaction,
                                const ToxPk& expectedSender = ToxPk{});
    virtual bool validateEditContentLength(const QString& newContent);
    void copyLink();
    void onLoadHistory();
    void onExportChat();
    void searchFormShow();
    void goToCurrentDate();

private:
    void retranslateUi();
    void refreshPinnedMessage();
    void togglePinnedMessage();
    void clearPinnedMessage();
    void clearAllPinnedMessages();
    void jumpToPinnedMessage();
    ChatLogIdx findPinnedMessage(const PinnedMessageStore::Entry& entry) const;
    bool isMessagePinned(ChatLogIdx idx) const;
    QString computePinId(const ChatLogItem& item) const;
    QString extractPinPreview(const ChatLogItem& item) const;
    void ensureEmoticonsWidget();
    void updateMessageFont();
    static QDateTime getTime(const ChatLine::Ptr& chatLine);
    void applyChatBackground(); /* 【自定义】解析全局/每好友背景并应用到聊天区 */
    void applyReplyPreviewTheme(); /* 【自定义】回复预览栏统一按当前主题上色（构造与换主题共用） */
    void applyThemeToMenu(QMenu* contextMenu) const; /* 【自定义】让栈上临时菜单在任何主题下清晰可读 */
    void updateChatBackgroundOverlay(); /* 【自定义】把背景图交给覆盖层铺满整块聊天区 */

    class ChatBackgroundLayer* chatBgOverlay = nullptr;
    // 背景覆盖层之上的容器：需显式设为透明，否则深色主题下会把背景整块遮住
    QWidget* bgContentWidget = nullptr;
    QWidget* bgFootWidget = nullptr;
    // 重入保护：应用背景时会改样式表/控件属性，可能触发样式与布局事件；
    // 一旦事件里再次走到这里就会层层递归直到底栈溢出（进程直接崩），
    // 这里用标记拦住第二次进入，保证一次应用只跑一遍。
    bool applyingChatBackground = false;

protected:
    void updateActionButtonMode();
    void updateActionButtonIcon();
    void adjustFileMenuPosition();
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool event(QEvent* event) final;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) final;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

#ifdef Q_OS_ANDROID
    QPushButton* mobileVoiceToggle = nullptr;
    QPushButton* mobileHoldControl = nullptr;
    bool mobileVoiceMode = false;
    bool mobileVoiceSendOnRelease = false;
    void onActionPressed();     // Android：按住说话—按下启动录音
    void onActionReleased();    // Android：按住说话—松手停止并自动发送
#endif

    void startRecordingUI();
    void stopRecordingUI(bool focus = true);
    bool startOwnedVoiceRecording(Widget& widget);
    bool canHandleVoiceRecording(Widget& widget);
    void finishOwnedVoiceRecording(Widget& widget);
    void cancelOwnedVoiceRecording();

protected:
    const Core& core;
    bool audioInputFlag;
    bool audioOutputFlag;
    int curRow;

    QAction* clearAction;
    QAction* quoteAction;
    QAction* quoteReplyAction;          // 【自定义】引用/回复合并菜单项
    QAction* copyMessageAction;         // 【自定义】复制消息菜单项
    QAction* recallMessageAction;   // 撤回消息
    QAction* replyAction;           // 回复消息
    QAction* editMessageAction;     // 编辑消息（回填到输入框）
    QAction* forwardMessageAction;  // 转发消息
    QAction* selectMessagesAction;  // 【自定义】选择消息（Signal 风格多选，配合批量转发）
    QAction* forwardSelectedAction; // 【自定义】转发选中消息（N 条）
    QAction* favoriteMessageAction; // 收藏消息
    QAction* copyLinkAction;
    QAction* pinMessageAction = nullptr;
    QPushButton* pinnedMessageBar = nullptr;
    std::unique_ptr<PinnedMessageStore> pinnedMessages;
    QAction* searchAction;
    QAction* goToCurrentDateAction;
    QAction* loadHistoryAction;
    QAction* exportChatAction;

    // 【改名·避开 Win32 宏】原名 menu 会被 windows.h 的宏展开成 connect(...)，
    // 使本类遮蔽 QObject::connect，连带所有子类里的 connect(...) 全部编译失败。
    QMenu contextMenu;

    // 【性能修复】表情面板懒创建 + 复用：1833 个表情分片构建完成后再弹窗，
    // 建好后长期复用，避免每次点击都重建整面板
    class EmoticonsWidget* m_emoticonsWidget = nullptr;
    QPointer<QWidget> m_emoteSender;
    bool m_emoteShowPending = false;
    void showEmoticonsMenu();

    QVBoxLayout* contentLayout;
    QPushButton* emoteButton;
    QPushButton* actionButton;
    AttachMenuButton* attachMenuButton;  // 【公用组件】附件按钮（内含截图/附件菜单）
    QWidget* pasteFilesPreview = nullptr;
    QScrollArea* pasteFilesScroll = nullptr;
    FlowLayout* pasteFilesLayout = nullptr;

    QSplitter* bodySplitter;
    ComposerHeightController* composerHeight = nullptr;
    // 【自定义】按钮上次所处的模式（true=发送 / false=麦克风），
    // 模式未变化时跳过图标与提示重建，避免每次按键都重新加载 SVG 图标造成输入卡顿。
    // -1 为哨兵值：录音开始/结束时外部会直接改动 micMode/recording，
    // 置 -1 强制下一次 updateActionButtonMode 无条件刷新，防止图标滞留在录音态。
    int lastSendMode = -1;

    QStackedWidget* inputStack;
    QWidget* inputContainer;
    QWidget* recordingWidget;
    QLabel* recordingTimeLabel;
    QPushButton* recordingPauseButton;
    QPushButton* recordingDiscardButton;
    QTimer* recordingTimer;
    QElapsedTimer recordingElapsed;
    bool isRecording;

    ChatFormHeader* headWidget;

    SearchForm* searchForm;
    ChatWidget* chatWidget;
    ChatTextEdit* msgEdit;
#ifdef SPELL_CHECKING
    Sonnet::SpellCheckDecorator* decorator{nullptr};
#endif
    FlyoutOverlayWidget* fileFlyout;
    Widget* parent;
    const Chat* chat;               // 会话对象（好友或群）

    IChatLog& chatLog;

public:
    IChatLog& getChatLog() { return chatLog; }

protected:
    IMessageDispatcher& messageDispatcher;
    SmileyPack& smileyPack;
    Settings& settings;
    Style& style;
    IMessageBoxManager& messageBoxManager;  // 【自定义】发送文件网络差弹窗要用（构造参数原本就收了，存下来）
    Profile& profile;
    FriendList& friendList;
    ConferenceList& conferenceList;
    QMetaObject::Connection m_voiceFailConnection, m_voiceResultConnection, m_voiceProgressConnection;
    QPointer<VoiceRecorder> m_ownedVoiceRecorder;
    quint64 m_ownedVoiceSession = 0;
    ChatLogIdx lastVoiceRecordStartIdx = kNoChatTarget;
    QString m_pendingVoiceFile;
    QString m_voiceMarkerText;  // 语音标记文本，用于检测用户手动删除
    bool m_pendingImagePreview = false;  // 是否有待发送的截图预览，用于切换按钮为发送模式
    QStringList m_pendingPastedFiles;   // 粘贴待发送的文件路径列表

    // 【自定义】发送文件前的网络质量确认（公用守卫，三处发文件入口共用）：
    // 对方信号 1 格/离线/波动时弹窗询问，返回 true=继续发送，false=用户选择暂不发送
    bool confirmPoorNetworkBeforeSendFile(const ToxPk& friendPk);

    QStringList collectLocalDropFiles(const QList<QUrl>& urls) const;
    virtual void onFilesPasted(const QStringList& filePaths);  // 处理粘贴文件
    void updatePasteFilesPreview();                   // 更新粘贴文件预览面板
    void updatePastePreviewSize();
    void removePastedFile(const QString& filePath);   // 从待发送列表中移除指定文件
    QStringList compressImagesForSend(const QStringList& paths);   // 发送前按设置压缩图片
    QString compressImageFile(const QString& path,                 // 压缩单个图片文件，失败返回原路径
                              Settings::ImageCompressionLevel level);
    QString packFolderToZip(const QString& path);                  // 打包文件夹为 zip，失败返回空串

signals:

protected:
    // 无效目标哨兵：消息索引从 0 开始（第一条消息 idx=0），不能再用默认 0 表示"无目标"，
    // 否则第一条消息的编辑/回复/撤回等全部失效。改用 size_t 最大值表示无效。
    static inline const ChatLogIdx kNoChatTarget = ChatLogIdx(std::numeric_limits<size_t>::max());
    ChatLogIdx recallTargetIdx = kNoChatTarget;  // 右键/三点菜单选中的消息索引（用于撤回）
    ChatLogIdx pinnedVisibleIdx = kNoChatTarget;
    int pinnedCycleIndex = 0;
    ChatLogIdx replyTargetIdx = kNoChatTarget;   // 右键/三点菜单选中的消息索引（用于回复）
    QString copyMessageText;                    // 菜单打开时的复制快照，不受分页和选区变化影响
    ChatLogIdx editTargetIdx = kNoChatTarget;    // 菜单选中的消息索引（用于编辑）
    // 【转发】菜单命中的那条消息的内容快照。
    // 【Bug 修复·选错消息】这里不再保存索引：菜单弹出到用户点"转发"之间，
    // 聊天区仍在跑事件循环（分页装入、历史回收、重排），索引可能已指向别的消息，
    // 于是出现"点 D 的消息、发出去却是 F 的消息"。改为在点中的当下就取好内容。
    Forward::Entry forwardTargetEntry;
    // 文件/图片转发要读取文件条目本身（不只是正文），仍按索引取；
    // 该索引在菜单动作触发时立刻使用，窗口很短。
    ChatLogIdx forwardTargetIdx = kNoChatTarget;
    ChatLogIdx favoriteTargetIdx = kNoChatTarget;// 菜单选中的消息索引（用于收藏）
    RoundedFrame* replyPreviewBar;    // 回复预览栏，显示在输入框上方
    QLabel* replyPreviewLabel;   // 回复预览标签，显示被回复内容
    QPushButton* replyCancelBtn; // 取消回复按钮
    bool replyActive = false;    // 是否正处于"回复"流程（点过回复菜单，等待发送）
    bool editInProgress = false; // 是否正处于"编辑"流程（点过编辑菜单，回填后等待发送）
    void clearMenuTargets();     // 菜单关闭后清理一次性目标状态（编辑/回复进行中除外）
};
