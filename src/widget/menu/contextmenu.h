/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QIcon>
#include <QKeySequence>
#include <QMenu>
#include <QPoint>
#include <QString>

#include <functional>
#include <memory>
#include <vector>

class QWidget;
class Settings;

class Style;

/**
 * @brief 通用右键/弹出菜单组件
 *
 * ============================================================================
 * 【为什么要有这个组件】
 * 改这个组件之前，全仓库有 27 处独立的 QMenu 构建点散落在十几个文件里，
 * 同一类菜单被复制了多遍：
 *   - 文本编辑标准菜单（撤销/重做/剪切/复制/粘贴/删除/全选）被复制 **5 遍**
 *     （main.cpp 三份 + chattextedit.cpp 一份 + friendinfopage.cpp 一份），
 *     其中 main.cpp 的后两份几乎逐字符相同。
 *   - 成员管理菜单（静音/私聊/设管理员/移出群聊）在 conferenceform.cpp 与
 *     groupinfopage.cpp 各写一遍，60% 菜单项重叠。
 *   - "加入分组"子菜单被复制 3 遍（friendwidget / conferencewidget / circlewidget）。
 *   - "头像菜单"被复制 2 遍（profileform / groupinfopage）。
 *   - 主题应用方式并存 **4 套**（Style::applyThemeToMenu、findChildren 扫描、
 *     两处字面相同的手写内联 QSS、以及全局 QSS）。
 * 后果是改一处菜单文案或样式要同步改好几个地方，漏改就不一致；
 * 还出现过"局部 QMenu 建了但 addAction 加到了另一个成员上"这类真 bug。
 *
 * ============================================================================
 * 【职责边界 —— 最重要的一条】
 * 本组件**只负责**：
 *   1. 按描述把菜单项组装出来（含图标、快捷键、勾选态、子菜单、分隔线）
 *   2. 应用主题样式（统一走 Style::applyThemeToMenu）
 *   3. 弹出并返回"用户选了哪一项"
 *
 * 本组件**绝不负责**：任何业务动作。
 * 点了"踢出群聊"之后要调 Core::kickPeer、点了"删除好友"之后要 emit 信号，
 * 这些都由**调用方**根据返回的动作自行处理。
 * 原因：菜单组件一旦直接调 Core，它就成了 UI 和业务逻辑的耦合点，
 * 既无法单测、也无法在不同界面复用同一套菜单项。
 *
 * ============================================================================
 * 【典型用法】
 * @code
 *   using namespace ContextMenu;
 *   MenuDesc menu;
 *   menu.title = peerName;
 *   menu.addSeparator();
 *   menu.addItem(Action::CopyId, tr("复制ID"));
 *   menu.addItem(Action::PrivateChat, tr("私聊"));
 *   menu.addItem(Action::ToggleMute, isMuted ? tr("取消静音") : tr("静音"));
 *
 *   const Action chosen = ContextMenu::exec(menu, widget, pos, style);
 *   switch (chosen) {
 *   case Action::CopyId:      copyId(peerPk); break;
 *   case Action::PrivateChat: startPrivateChat(peerPk); break;
 *   case Action::ToggleMute:  toggleMute(peerPk); break;
 *   default: break;
 *   }
 * @endcode
 */
namespace ContextMenu {

/**
 * @brief 设置全局 Style 指针（菜单配色的唯一来源）
 *
 * 【为什么需要】
 * 此前全应用的菜单配色有两条互不相干的路径：
 *   - Widget::applyMenuPalette() 遍历 findChildren<QMenu*>() 给菜单上色
 *   - 各处按需手写样式表或干脆不设色
 * 前者只能扫到**有父对象**的菜单，而右键菜单绝大多数是栈上临时对象
 * （QMenu menu;），根本扫不到，于是显示成 Qt 默认外观。
 * 结果就是：侧栏好友菜单、搜索框菜单、聊天区菜单长得都不一样。
 *
 * 现统一：全局注入一个 Style，所有菜单（无论何时创建、是否有父对象）
 * 都由 build()/exec() 内部调用 Style::applyThemeToMenu 上色，
 * 全应用右键菜单外观一致。
 *
 * @param style 全局样式指针；传 nullptr 会退回 Qt 默认外观（不推荐）
 */
void setGlobalStyle(Style* style);

/**
 * @brief 取全局 Style 指针（可能为 nullptr）
 */
Style* globalStyle();

/**
 * @brief 给一个已有的 QMenu 应用主题
 *
 * 【什么时候用这个】
 * 少数菜单结构复杂、暂时不适合改写成 MenuDesc（例如消息气泡菜单的显隐逻辑），
 * 仍然保留手写 QMenu。此时**必须调用本函数**，否则栈上临时菜单没有父对象，
 * Widget::applyMenuPalette() 的 findChildren 扫不到，会显示成 Qt 默认外观，
 * 与其他已上主题的菜单不一致。
 *
 * @param menu 待上色的菜单，可为空
 */
void applyTheme(QMenu* menu);

/**
 * @brief 菜单动作标识
 *
 * 用枚举而不是字符串，避免拼写错误；用强类型而不是 int，
 * 避免调用方把不相关的两个枚举值混着用。
 *
 * 各界面只取用自己需要的成员，未使用的枚举值互不影响。
 */
enum class Action {
    None = 0,  ///< 用户点了空白处或按 Esc 取消

    // ---- 通用编辑类 ----
    Undo,          ///< 撤销
    Redo,          ///< 重做
    Cut,           ///< 剪切
    Copy,          ///< 复制
    Paste,         ///< 粘贴
    Delete,        ///< 删除选区
    SelectAll,     ///< 全选

    // ---- 联系人 / 成员类 ----
    CopyId,          ///< 复制 ToxID
    PrivateChat,     ///< 私聊
    ToggleMute,      ///< 静音 / 取消静音
    SetAdmin,        ///< 设为管理员
    UnsetAdmin,      ///< 取消管理员
    KickPeer,        ///< 移出群聊 / 踢出群聊
    InviteToChat,    ///< 邀请到群聊
    RenameContact,   ///< 重命名 / 设置别名
    RemoveContact,   ///< 删除好友
    AddToCircle,     ///< 加入分组（带子菜单）
    NewCircle,       ///< 新建分组
    RemoveFromCircle,///< 从分组移除
    ToggleAutoAccept,///< 自动接收文件开关
    RemoveFromWindow,///< 从此窗口移除会话

    // ---- 头像类 ----
    SetAvatar,   ///< 自定义图片
    ClearAvatar, ///< 清除头像

    // ---- 会话 / 消息类 ----
    QuitChat,      ///< 退出群聊
    RenameChat,    ///< 设置标题
    ReplyMessage,  ///< 引用回复
    CopyMessage,   ///< 复制消息
    CopyLink,      ///< 复制链接
    RecallMessage, ///< 撤回
    EditMessage,   ///< 编辑
    ForwardMessage,///< 转发
    FavoriteMessage,///< 收藏 / 取消收藏
    SelectMessages,///< 选择消息
    ForwardSelected,///< 转发选中
    ClearChatArea, ///< 清除聊天区
    LoadHistory,   ///< 加载历史
    ExportChat,    ///< 导出聊天记录
    ScrollToTop,   ///< 滚动到顶部
    ScrollToBottom,///< 滚动到底部

    // ---- 通用 ----
    Other,          ///< 未归类的自定义项（配 lambda 使用）
};

/**
 * @brief 单个菜单项的描述
 *
 * 只描述"长什么样"，不含任何执行逻辑 —— 执行由调用方按返回的 Action 处理。
 */
struct Item {
    Action action = Action::Other;   ///< 选中后返回给调用方的动作标识
    QString text;                    ///< 显示文案（调用方负责 tr()）
    QIcon icon;                      ///< 可选图标
    QKeySequence shortcut;           ///< 可选快捷键（显示在右侧）
    bool checkable = false;          ///< 是否可勾选
    bool checked = false;            ///< 当前勾选态
    bool enabled = true;             ///< 是否可用（灰显）
    QString toolTip;                 ///< 灰显时显示的原因

    /// 附加数据：供调用方区分同一 Action 下的不同选项
    /// （例如"加入分组 ▸ 分组A / 分组B" 都是 AddToCircle，靠它区分是哪一组）
    int payload = -1;

    /**
     * @brief 子菜单项（用于"加入分组 ▸"这类二级菜单）
     *
     * 为空表示这是普通项。子菜单里的项同样只是描述。
     */
    std::vector<Item> subItems;

    Item() = default;

    /// @brief 构造普通菜单项
    Item(Action action_, QString text_)
        : action(action_)
        , text(std::move(text_))
    {
    }
};

/**
 * @brief 一份完整菜单的描述
 */
struct MenuDesc {
    /// 置顶的灰色标题（通常是对象名，如昵称）。为空则不加。
    QString title;

    /// 按顺序排列的菜单项，元素可为 Item{}（即分隔线）
    std::vector<Item> items;

    /**
     * @brief 追加一个菜单项
     * @return MenuDesc 自身，便于链式调用
     */
    MenuDesc& addItem(Action action, QString text)
    {
        items.push_back(Item(action, std::move(text)));
        return *this;
    }

    /// @brief 追加一个带完整属性的菜单项
    MenuDesc& addItem(Item item)
    {
        items.push_back(std::move(item));
        return *this;
    }

    /// @brief 追加一条分隔线
    MenuDesc& addSeparator()
    {
        items.push_back(Item());  // 默认构造 = 空项 = 分隔线
        return *this;
    }

    /// @brief 设置灰色标题
    MenuDesc& setTitle(QString text)
    {
        title = std::move(text);
        return *this;
    }
};

/**
 * @brief 按描述构建 QMenu
 *
 * 主题统一走 Style::applyThemeToMenu，杜绝各处手写内联 QSS。
 *
 * @param desc 菜单描述
 * @param style 主题
 * @param parent 菜单的父对象（影响生命周期；传 nullptr 则菜单由本函数内自管）
 * @return 构建好的菜单，调用方负责 exec 或 setContextMenu
 */
std::unique_ptr<QMenu> build(const MenuDesc& desc, Style* style, QWidget* parent = nullptr);

/**
 * @brief 弹出菜单并返回用户选中的动作
 *
 * 这是最常用的入口：内部完成 build → exec → 回收 全过程。
 *
 * @param desc 菜单描述
 * @param parent 父对象
 * @param pos 弹出位置（通常是控件的 mapToGlobal）
 * @param style 主题
 * @return 用户选中的动作；用户取消则返回 Action::None
 */
Action exec(const MenuDesc& desc, QWidget* parent, const QPoint& pos, Style* style);

/**
 * @brief 文本控件（QLineEdit / QTextEdit / QPlainTextEdit）的标准编辑菜单
 *
 * 合并了原先散落在 main.cpp（3 份）、chattextedit.cpp、friendinfopage.cpp
 * 共 5 处的重复实现。差异只在"删除"和"粘贴"的可用性判定上，
 * 因此用回调交给调用方决定。
 *
 * @param canUndo 是否可撤销
 * @param canRedo 是否可重做
 * @param canCut 是否可剪切（有选区且非只读）
 * @param canCopy 是否可复制（有选区）
 * @param canPaste 是否可粘贴
 * @param canDelete 是否可删除（有选区且非只读）
 * @param canSelectAll 是否可全选
 * @return 标准编辑菜单描述
 */
MenuDesc editableMenu(bool canUndo, bool canRedo, bool canCut, bool canCopy, bool canPaste,
                      bool canDelete, bool canSelectAll, const QString& trPrefix);

/**
 * @brief 可选中文本 QLabel 的菜单（复制 / 全选）
 *
 * 合并了 main.cpp 与 friendinfopage.cpp 中的两份实现。
 */
MenuDesc selectableLabelMenu(bool hasSelection);

/**
 * @brief "加入分组"二级菜单的通用构造
 *
 * 合并了原先 friendwidget.cpp / conferencewidget.cpp / circlewidget.cpp
 * 三处逐行重复的分组子菜单代码。
 *
 * @param circleNames 各分组名
 * @param circleIds 对应的分组 id（数量须与 circleNames 一致）
 * @param currentCircleId 当前所在分组，-1 表示未分组
 * @param excludeCircleId 需要排除的分组 id（-1 不排除）。用于"分组自身不能加入自己"
 * @param hasCircles 是否存在可加入的分组（为 false 时整个子菜单灰显）
 * @param canRemoveFromCircle 是否可"从分组移除"（当前确实在某个分组里）
 */
/**
 * @brief 直接在既有 QMenu 上挂好「加入分组」子菜单
 *
 * 这是迁移过程中发现的实际情况：三个调用点的循环结构几乎逐行相同，
 * 但**后处理方式不同**（moveToCircle / moveMembersToCircle，
 * 有的要新建分组、有的不要，还要排除自身），
 * 因此用一个带回调的辅助函数比纯描述式 MenuDesc 更贴合。
 *
 * @param parentMenu 要挂到哪个菜单上
 * @param settings 设置（读分组数量与名称）
 * @param currentCircleId 当前所在分组，-1 表示未分组（决定勾选态与「从分组移除」可用性）
 * @param excludeCircleId 需要排除的分组 id（分组自身不能加入自己），-1 不排除
 * @param onMoveToCircle 选中某分组时的回调，参数为分组 id
 * @param onNewCircle 点「新建分组...」的回调；为 nullptr 则不显示该项
 * @param onRemoveFromCircle 点「从分组移除」的回调；为 nullptr 则不显示该项
 */
/**
 * @brief 头像菜单：自定义图片 / 清除头像
 *
 * 合并了原先 profileform.cpp（自己档案头像）与 groupinfopage.cpp（群头像）
 * 两处几乎逐字符相同的实现。两者的差异仅在：
 *   - 菜单项前是否带 emoji 前缀
 *   - 选中之后各自怎么处理（自己档案要落盘 + 弹错误，群头像要同步给群成员）
 * 这些差异全部留给调用方，本组件只负责组装与返回动作。
 *
 * @param withEmojiPrefix 是否给菜单项加 emoji 前缀（群头像用，自己档案不用）
 * @param canClear 是否允许清除（没有头像时该项灰显）
 */
/**
 * @brief 群成员操作菜单
 *
 * 合并了原先 conferenceform.cpp（成员标签右键）与 groupinfopage.cpp
 * （成员 ⋮ 按钮）两处，两者的菜单项有 60% 重叠。
 *
 * 差异点已全部参数化：是否显示"私聊"、踢人项的可见条件、
 * 「设为/取消管理员」用哪种判据。
 *
 * @param peerName 成员昵称（作为灰色标题）
 * @param isMuted 该成员是否已被静音
 * @param showPrivateChat 是否提供「私聊」项（群聊窗口提供，成员列表不提供）
 * @param showAdminItems 是否显示管理员相关项（仅管理员可见）
 * @param peerIsAdmin 该成员当前是否已是管理员（决定显示"设为"还是"取消"）
 * @param showKick 是否显示「移出群聊」（不能踢管理员）
 */
MenuDesc peerMenu(const QString& peerName, bool isMuted, bool showPrivateChat,
                  bool showAdminItems, bool peerIsAdmin, bool showKick);

MenuDesc avatarMenu(bool withEmojiPrefix, bool canClear);

void buildCircleMenu(QMenu* parentMenu, const Settings& settings, int currentCircleId,
                     int excludeCircleId, std::function<void(int)> onMoveToCircle,
                     std::function<void()> onNewCircle = nullptr,
                     std::function<void()> onRemoveFromCircle = nullptr,
                     std::function<bool(int)> acceptsCircle = nullptr);

MenuDesc moveToCircleMenu(const QStringList& circleNames, const std::vector<int>& circleIds,
                          int currentCircleId, int excludeCircleId, bool hasCircles,
                          bool canRemoveFromCircle, const QString& trPrefix);

/**
 * @brief 把 QMenuItem 的 Action 映射回 Action 枚举
 *
 * 供需要长期持有 QMenu 的场合使用（例如托盘图标 setContextMenu 需要菜单常驻）。
 * 内部通过 qId() 存枚举值，这里负责读回。
 */
Action actionOf(const QAction* action);

/**
 * @brief 取回菜单项携带的附加数据（分组 id 等）
 *
 * 与 actionOf 配套：Action 说明"做了哪类事"，payload 说明"是哪一项"。
 */
int payloadOf(const QAction* action);

/**
 * @brief 创建一个"常驻"菜单（用于 setContextMenu 这类不接受临时对象的地方）
 *
 * 返回的菜单由调用方持有。选中动作通过 signal-like 回调传出：
 * @param desc 菜单描述
 * @param style 主题
 * @param parent 父对象
 * @param onTriggered 菜单项被点击时的回调（参数为对应 Action）
 */
QMenu* buildPersistent(const MenuDesc& desc, Style* style, QWidget* parent,
                       std::function<void(Action)> onTriggered);

}  // namespace ContextMenu
