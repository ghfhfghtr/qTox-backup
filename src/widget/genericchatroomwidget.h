/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericchatitemwidget.h"

#include "src/model/status.h"

#include <QPixmap>
#include <QString>

class CroppingLabel;
class MaskablePixmapWidget;
class QVBoxLayout;
class QHBoxLayout;
class ContentLayout;
class Friend;
class Conference;
class Settings;
class Chat;
class Style;
class QTimer;

class GenericChatroomWidget : public GenericChatItemWidget
{
    Q_OBJECT
public:
    GenericChatroomWidget(bool compact, Settings& settings, Style& style, QWidget* parent);
    ~GenericChatroomWidget() override;
    void setTypingIndicatorActive(bool active);

public slots:
    virtual void setAsActiveChatroom() = 0;
    virtual void setAsInactiveChatroom() = 0;
    virtual void updateStatusLight() = 0;
    virtual void resetEventFlags() = 0;
    virtual QString getStatusString() const = 0;
    virtual const Chat* getChat() const = 0;
    virtual const Friend* getFriend() const
    {
        return nullptr;
    }
    virtual Conference* getConference() const
    {
        return nullptr;
    }

    bool eventFilter(QObject* object, QEvent* event) final;

    bool isActive() const;
#ifdef Q_OS_ANDROID
    QPixmap mobileAvatarPixmap() const { return avatarNormal_; }
#endif

    void setName(const QString& name);
    void setStatusMsg(const QString& status);
    void setStatusMessageOverride(const QString& status);
    QString getStatusMsg() const;
    QString getTitle() const;

    void repositionStatusOverlay();  // 【自定义】状态圆点改变后刷新叠加定位
    void alignStatusPic();           // 【自定义】状态圆点统一缩放并贴到头像右下角（防裁切）
    void setStatusDot(const QColor& color);
    /* 【自定义】按联系人状态绘制状态灯：忙碌带中间横杠，离线为纯红实心。
     * 忙碌与离线都是红色，只靠颜色无法区分，必须同时用形状表达。 */
    void setStatusDotForStatus(Status::Status status);  // 【自定义】自绘实心圆状态灯，杜绝 SVG 渲染成方块的裁切问题
    void startEventBlink(const QColor& color);  // 【自定义】来消息时状态灯突兀闪（定时器驱动 0.6s 亮/暗脉冲）
    void stopEventBlink();                     // 【自定义】停止闪烁，恢复静态状态灯
    QColor capsuleColor(bool forActive) const;  // 【自定义】自绘胶囊配色（浅色 Signal 蓝 / 深色琥珀）

    void activate();
    void compactChange(bool compact);
    void setAvatarOnly(bool enabled);
    bool isAvatarOnly() const { return avatarOnly_; }
    void reloadTheme() override;

    /* 【自定义】联系人列表头像闪动（共用组件）：有未读且会话未激活时，
     * 头像按 600ms 亮/暗交替提醒；未读清零或打开会话后自动恢复。
     * 闪动节拍由公用驱动 AvatarFlashDriver 统一提供，与托盘闪动共用一份实现。 */
    void setAvatarBlinkEnabled(bool enabled);  // 按需启停本条目的头像闪动

signals:
    void chatroomWidgetClicked(GenericChatroomWidget* widget);
    void newWindowOpened(GenericChatroomWidget* widget);
    void middleMouseClicked();
    void avatarOnlyChanged(bool enabled);

protected:
    void mouseReleaseEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;  // 【自定义】自绘选中/悬停胶胶囊，按行高实时垂直居中
    void setActive(bool active);
    /* 【自定义】统一设置侧栏头像并保存正常态：闪动的亮相与停止后的恢复都以它为底图 */
    void setAvatarPixmap(const QPixmap& p);
    /* 【自定义】按当前未读数与激活状态刷新头像闪动（有未读且未激活才闪） */
    void refreshAvatarBlink();

protected:
    QPoint dragStartPos;
    QColor lastColor;
    QHBoxLayout* mainLayout = nullptr;
    QVBoxLayout* textLayout = nullptr;
    QWidget* avatarOverlay = nullptr;  // 【自定义】头像容器（非紧凑模式承载头像+状态圆点叠加）
    MaskablePixmapWidget* avatar;
    CroppingLabel* statusMessageLabel;
    bool active;
    bool hovered = false;  // 【自定义】悬停状态标记（自绘胶囊用）
    Settings& settings;
    Style& style;

private:
    void applyUiScale();
    void prepareAvatarOverlay(int side);
    bool avatarOnly_ = false;
    QString regularToolTip_;
    void refreshStatusMessage();
    QString normalStatusMessage;
    QString statusMessageOverride;
    void blinkTick();                   // 【自定义】闪烁定时器触发：切换状态灯亮/暗
    QTimer* blinkTimer = nullptr;       // 【自定义】来消息闪烁定时器
    QColor eventBlinkColor;             // 【自定义】闪烁用颜色（官方 event 通知黄 #CDBE41）
    bool blinkStage = false;            // 【自定义】当前闪烁阶段（false=暗 true=亮）
    QColor lastStatusDotColor;          // 【自定义】最近一次自绘状态圆点的颜色：无效色=尚未绘制（屏蔽/通话中走图标）
    /* 【自定义】当前联系人状态：状态灯要按状态区分形状
     * （忙碌 = 红点加横杠，离线 = 纯红实心），仅凭颜色无法区分。 */
    Status::Status lastStatus = Status::Status::Offline;

    /* 【自定义】头像闪动（订阅公用驱动 AvatarFlashDriver，本类只负责画亮/暗两相） */
    void onAvatarFlashPhase(bool bright);  // 驱动器相位回调：正常头像/半透明头像交替
    bool avatarBlinking_ = false;          // 是否已订阅闪动驱动
    QPixmap avatarNormal_;                 // 正常态头像底图（亮相与恢复用）
};
