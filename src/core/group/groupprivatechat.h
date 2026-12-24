/*
 * groupprivatechat.h - 发起群内私聊的交互组件（独立组件）
 *
 * 【为什么要抽出来】
 * "对某个群成员发起私聊"这套交互此前只长在 ConferenceForm 里
 * （弹输入框 → 校验 → 调用 Group::PrivateMessage → 提示结果）。
 * 群资料页的成员列表同样需要它，若在那里照抄一遍，
 * 输入框文案、错误提示、长度校验就会有两份，改一处必漏另一处。
 *
 * 抽成组件后：
 *   - ConferenceForm（群成员标签右键）与 GroupInfoPage（成员列表右键）共用同一套
 *   - 校验与发送仍由 Group::PrivateMessage 负责，本组件只管"收集输入 + 呈现结果"
 */
#pragma once

#include <QObject>
#include <QString>

class Core;
class QWidget;

class ToxPk;

namespace Group {

/**
 * @brief 弹出输入框并向指定群成员发一条私聊
 *
 * @param parent     父窗口（用于定位对话框）
 * @param core       核心引用
 * @param groupId    群编号
 * @param peerNumber 目标成员的**群内编号**（不是公钥）
 * @param peerName   对方昵称，用于对话框标题
 * @param peerPk     对方公钥（保留参数，便于调用方后续扩展，当前仅用于日志）
 *
 * @return true 表示消息已成功发出；false 表示用户取消、输入为空或发送失败
 */
bool startPrivateChat(QWidget* parent, Core& core, uint32_t groupId, uint32_t peerNumber,
                     const QString& peerName, const ToxPk& peerPk, QString* sentContent = nullptr);

}  // namespace Group
