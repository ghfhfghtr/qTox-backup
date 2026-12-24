/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "audio/iaudiosink.h"

// 消息与来电分别控制；呼叫、通话结束和设备测试音不受这两个开关影响。
namespace NotificationPolicy {
// 标题栏与托盘共用未读状态；普通通知事件不能留下持续闪动的标志。
class MessageIconState
{
public:
    bool synchronize(bool notificationsEnabled, bool hasUnread, bool windowInactive)
    {
        active_ = notificationsEnabled && hasUnread && windowInactive;
        const bool wasHighlighted = highlighted_;
        if (!active_) highlighted_ = false;
        return wasHighlighted != highlighted_;
    }
    bool tick()
    {
        if (!active_) return false;
        highlighted_ = !highlighted_;
        return true;
    }
    void reset() { active_ = highlighted_ = false; }
    bool active() const { return active_; }
    bool highlighted() const { return highlighted_; }
private:
    bool active_ = false;
    bool highlighted_ = false;
};

constexpr bool shouldPlaySound(bool outputEnabled, bool messagesEnabled, IAudioSink::Sound sound,
                               bool incomingCallEnabled = true)
{
    if (sound == IAudioSink::Sound::IncomingCall)
        return outputEnabled && incomingCallEnabled;
    return outputEnabled && (sound != IAudioSink::Sound::NewMessage || messagesEnabled);
}

// 分类中未显示的会话不能当作正在阅读；独立聊天窗口由调用方单独判断。
constexpr bool conversationVisible(bool sameConversation, bool formVisible, bool isGroup,
                                   bool friendsOnly, bool groupsOnly)
{
    return sameConversation && formVisible && !(isGroup ? friendsOnly : groupsOnly);
}

constexpr bool needsAttention(bool conversationActive, bool windowInactive)
{
    return windowInactive || !conversationActive;
}

constexpr bool shouldNotify(bool messagesEnabled, bool muted, bool needsAttention)
{
    return messagesEnabled && !muted && needsAttention;
}
}
