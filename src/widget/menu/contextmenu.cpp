/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "contextmenu.h"

#include "menumetrics.h"

#include "src/persistence/settings.h"
#include "src/widget/style.h"

#include <QCoreApplication>
#include <QIcon>
#include <QObject>

#include <QWidget>

namespace ContextMenu {

namespace {
/// 全局样式指针。由 setGlobalStyle() 在应用启动时注入。
/// 不放在函数局部，是为了让栈上临时菜单也能取到 —— 那正是 findChildren 扫不到的一类。
Style* g_style = nullptr;
}  // namespace

void setGlobalStyle(Style* style)
{
    g_style = style;
}

Style* globalStyle()
{
    return g_style;
}

namespace {

/// payload 存放处的动态属性名（QAction 无 setData(value, role) 重载）
constexpr const char* kPayloadProp = "contextMenuPayload";

QAction* addItemToMenu(QMenu* menu, const Item& item)
{
    // 空项 = 分隔线
    if (item.text.isEmpty() && item.subItems.empty()) {
        menu->addSeparator();
        return nullptr;
    }

    if (!item.subItems.empty()) {
        QMenu* sub = menu->addMenu(item.icon, item.text);
        for (const Item& subItem : item.subItems) {
            addItemToMenu(sub, subItem);
        }
        sub->menuAction()->setEnabled(item.enabled);
        if (!item.toolTip.isEmpty()) {
            sub->menuAction()->setToolTip(item.toolTip);
        }
        return sub->menuAction();
    }

    QAction* action = menu->addAction(item.icon, item.text);
    action->setData(static_cast<int>(item.action));
    if (item.payload != -1) {
        // QAction 没有 setData(value, role) 重载，payload 走动态属性存放。
        // 不能占用 data —— data 已被 Action 枚举占用。
        action->setProperty(kPayloadProp, item.payload);
    }
    action->setEnabled(item.enabled);
    if (item.checkable) {
        action->setCheckable(true);
        action->setChecked(item.checked);
    }
    if (!item.shortcut.isEmpty()) {
        action->setShortcut(item.shortcut);
        // 显示在菜单右侧而不是成为全局快捷键（局部菜单里显式设 QKeySequence
        // 会注册为 Widget 级快捷键，行为容易出乎意料）
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    }
    if (!item.toolTip.isEmpty()) {
        action->setToolTip(item.toolTip);
    }
    return action;
}

}  // namespace

void applyTheme(QMenu* menu)
{
    if (menu == nullptr) {
        return;
    }
    if (g_style != nullptr) {
        g_style->applyThemeToMenu(menu);
    }
}

std::unique_ptr<QMenu> build(const MenuDesc& desc, Style* style, QWidget* parent)
{
    auto menu = std::make_unique<QMenu>(parent);

    if (!desc.title.isEmpty()) {
        // 灰色标题项：放在最上方且不可点击，作用是让用户确认自己在对谁操作
        QAction* titleAction = menu->addAction(desc.title);
        titleAction->setEnabled(false);
        menu->addSeparator();
    }

    for (const Item& item : desc.items) {
        addItemToMenu(menu.get(), item);
    }

    // 主题统一在这里应用。此前各处手写内联 QSS，groupinfopage 里甚至有两段
    // 字面完全相同的 QSS，既重复又容易与全局主题冲突。
    /* 配色唯一来源。没显式传 Style 时回退到全局注入的那个，
     * 保证栈上临时菜单（无父对象，findChildren 扫不到）也能有主题。
     * 只有全局 Style 也没注入时才跳过（极早期初始化阶段）。
     *
     * 【尺寸与配色的顺序】尺寸（行高/边距）由 MenuMetrics 只算好规则，真正写样式表
     * 只在 Style::applyThemeToMenu 里做一次。此前 MenuMetrics::apply 会自己
     * setStyleSheet()，把刚写好的主题配色整段盖掉，于是菜单变成"默认主题下黑底"。 */
    Style* effective = style != nullptr ? style : g_style;
    if (effective != nullptr) {
        effective->applyThemeToMenu(menu.get());
    } else {
        // 还没有 Style（极早期）时至少保证行高与边距，且不写任何颜色
        MenuMetrics::apply(menu.get());
        menu->setStyleSheet(MenuMetrics::styleSheet());
    }
    return menu;
}

Action exec(const MenuDesc& desc, QWidget* parent, const QPoint& pos, Style* style)
{
    std::unique_ptr<QMenu> menu = build(desc, style, parent);
    QAction* chosen = menu->exec(pos);
    if (chosen == nullptr) {
        return Action::None;  // 用户点了空白处或按 Esc
    }
    return actionOf(chosen);
}

QMenu* buildPersistent(const MenuDesc& desc, Style* style, QWidget* parent,
                       std::function<void(Action)> onTriggered)
{
    auto owned = build(desc, style, parent);
    QMenu* menu = owned.release();

    if (onTriggered) {
        QObject::connect(menu, &QMenu::triggered, menu,
                         [onTriggered](QAction* action) { onTriggered(actionOf(action)); });
    }
    return menu;
}

Action actionOf(const QAction* action)
{
    if (action == nullptr) {
        return Action::None;
    }
    const QVariant data = action->data();
    if (!data.isValid()) {
        // 标题项 / 分隔线 / 未设置 data 的项，一律视为"无动作"
        return Action::None;
    }
    return static_cast<Action>(data.toInt());
}

MenuDesc editableMenu(bool canUndo, bool canRedo, bool canCut, bool canCopy, bool canPaste,
                      bool canDelete, bool canSelectAll, const QString& trPrefix)
{
    // trPrefix 允许调用方指定 QObject::tr 的上下文（如 "ChatTextEdit"），
    // 以便 Qt 翻译系统按不同上下文查找译文。
    const auto T = [&trPrefix](const char* text) {
        return trPrefix.isEmpty() ? QString::fromUtf8(text)
                                  : QCoreApplication::translate("ContextMenu", text);
    };

    MenuDesc menu;

    if (canUndo) {
        menu.addItem(Action::Undo, T("撤销"));
    }
    if (canRedo) {
        menu.addItem(Action::Redo, T("重做"));
    }
    if (canUndo || canRedo) {
        menu.addSeparator();
    }

    if (canCut) {
        menu.addItem(Action::Cut, T("剪切"));
    }
    if (canCopy) {
        menu.addItem(Action::Copy, T("复制"));
    }
    if (canPaste) {
        menu.addItem(Action::Paste, T("粘贴"));
    }
    if (canDelete) {
        menu.addItem(Action::Delete, T("删除"));
    }
    if (canCut || canCopy || canPaste || canDelete) {
        menu.addSeparator();
    }

    if (canSelectAll) {
        menu.addItem(Action::SelectAll, T("全选"));
    }

    return menu;
}

MenuDesc selectableLabelMenu(bool hasSelection)
{
    MenuDesc menu;
    menu.addItem(Action::Copy, QCoreApplication::translate("ContextMenu", "复制"));
    if (hasSelection) {
        menu.addItem(Action::SelectAll, QCoreApplication::translate("ContextMenu", "全选"));
    }
    return menu;
}

MenuDesc moveToCircleMenu(const QStringList& circleNames, const std::vector<int>& circleIds,
                          int currentCircleId, int excludeCircleId, bool hasCircles,
                          bool canRemoveFromCircle, const QString& trPrefix)
{
    const auto T = [&trPrefix](const char* text) {
        return QCoreApplication::translate("ContextMenu", text);
    };

    Item item;
    item.action = Action::AddToCircle;
    item.text = T("加入分组");
    item.enabled = hasCircles || canRemoveFromCircle;

    for (int i = 0; i < circleNames.size() && i < static_cast<int>(circleIds.size()); ++i) {
        // 分组自身不能"加入自己"
        if (circleIds[i] == excludeCircleId) {
            continue;
        }
        Item sub;
        sub.action = Action::AddToCircle;
        sub.text = circleNames[i];
        sub.checkable = true;
        sub.checked = (circleIds[i] == currentCircleId);
        // 携带分组 id：三个调用点都要靠它区分"加入了哪一组"
        sub.payload = circleIds[i];
        item.subItems.push_back(sub);
    }

    if (!item.subItems.empty()) {
        item.subItems.push_back(Item());
        Item newCircle;
        newCircle.action = Action::NewCircle;
        newCircle.text = T("新建分组...");
        item.subItems.push_back(newCircle);
    }

    if (canRemoveFromCircle) {
        if (!item.subItems.empty()) {
            item.subItems.push_back(Item());
        }
        Item remove;
        remove.action = Action::RemoveFromCircle;
        remove.text = T("从分组移除");
        item.subItems.push_back(remove);
    }

    // 没有可用的子项时整个"加入分组"灰显，而不是显示一个空菜单
    if (item.subItems.empty()) {
        item.enabled = false;
        item.toolTip = T("没有可加入的分组");
    }

    MenuDesc menu;
    menu.items.push_back(item);
    return menu;
}

int payloadOf(const QAction* action)
{
    if (action == nullptr) {
        return -1;
    }
    return action->property(kPayloadProp).toInt();
}

void buildCircleMenu(QMenu* host, const Settings& settings, int currentCircleId,
                     int excludeCircleId, std::function<void(int)> onMoveToCircle,
                     std::function<void()> onNewCircle, std::function<void()> onRemoveFromCircle,
                     std::function<bool(int)> acceptsCircle)
{
    if (host == nullptr || !onMoveToCircle) {
        return;
    }

    const QString plusIcon = QStringLiteral(":/themes/default/chatForm/menuGroupPlus.svg");
    const QString dirIcon = QStringLiteral(":/themes/default/fileTransferInstance/dir.svg");

    QMenu* sub =
        host->addMenu(QIcon(plusIcon),
                            QCoreApplication::translate("ContextMenu", "加入分组"));

    int added = 0;
    for (int i = 0; i < settings.getCircleCount(); ++i) {
        if (i == excludeCircleId || (acceptsCircle && !acceptsCircle(i))) {
            continue;
        }
        QAction* action =
            sub->addAction(QIcon(dirIcon), settings.getCircleName(i));
        action->setCheckable(true);
        action->setChecked(currentCircleId == i);
        QObject::connect(action, &QAction::triggered, sub, [onMoveToCircle, i]() {
            onMoveToCircle(i);
        });
        ++added;
    }

    if (added > 0) {
        sub->addSeparator();
    }

    if (onNewCircle) {
        QAction* newCircle =
            sub->addAction(QIcon(plusIcon),
                                  QCoreApplication::translate("ContextMenu", "新建分组..."));
        QObject::connect(newCircle, &QAction::triggered, sub, [onNewCircle]() { onNewCircle(); });
        ++added;
    }

    if (onRemoveFromCircle) {
        QAction* removeCircle = sub->addAction(
            QIcon(QStringLiteral(":/themes/default/chatForm/menuRemove.svg")),
            QCoreApplication::translate("ContextMenu", "从分组移除"));
        // 只有确实在某个分组里才允许移出
        removeCircle->setEnabled(currentCircleId >= 0);
        QObject::connect(removeCircle, &QAction::triggered, sub,
                [onRemoveFromCircle]() { onRemoveFromCircle(); });
        ++added;
    }

    // 一个可用项都没有时整个子菜单灰显，而不是弹出一个空菜单
    sub->setEnabled(added > 0);
}

MenuDesc avatarMenu(bool withEmojiPrefix, bool canClear)
{
    const QString picPrefix = withEmojiPrefix ? QStringLiteral("\U0001F4F7 ") : QString();
    const QString delPrefix = withEmojiPrefix ? QStringLiteral("\U0001F5D1 ") : QString();

    MenuDesc desc;
    desc.addItem(Action::SetAvatar, picPrefix + QCoreApplication::translate("ContextMenu", "自定义图片..."));
    desc.addSeparator();

    Item clear(Action::ClearAvatar, delPrefix + QCoreApplication::translate("ContextMenu", "清除头像"));
    clear.enabled = canClear;
    if (!canClear) {
        clear.toolTip = QCoreApplication::translate("ContextMenu", "当前没有头像");
    }
    desc.addItem(clear);
    return desc;
}

MenuDesc peerMenu(const QString& peerName, bool isMuted, bool showPrivateChat,
                  bool showAdminItems, bool peerIsAdmin, bool showKick)
{
    const auto T = [](const char* s) { return QCoreApplication::translate("ContextMenu", s); };

    MenuDesc desc;
    desc.setTitle(peerName);
    desc.addSeparator();

    if (showPrivateChat) {
        desc.addItem(Action::PrivateChat, T("私聊"));
    }

    desc.addSeparator();
    desc.addItem(Action::ToggleMute, isMuted ? T("取消静音") : T("静音"));

    if (showAdminItems || showKick) {
        desc.addSeparator();
    }
    if (showAdminItems) {
        desc.addItem(peerIsAdmin ? Action::UnsetAdmin : Action::SetAdmin,
                     peerIsAdmin ? T("取消管理员") : T("设为管理员"));
    }
    if (showKick) {
        desc.addItem(Action::KickPeer, T("移出群聊"));
    }

    return desc;
}

}  // namespace ContextMenu
