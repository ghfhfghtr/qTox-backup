/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QByteArray>
#include <QString>

#include <cstddef>

class Core;

namespace Group {

/**
 * @brief 群内私聊发送器
 *
 * ============================================================================
 * 【职责单一】只做一件事：把一条私聊消息可靠地发给指定群成员。
 *
 * 具体包括：空内容校验、长度上限校验、调用协议层发送、把错误码翻译成中文。
 * **不含任何界面逻辑**（不弹窗、不画东西），由调用方负责呈现。
 *
 * ============================================================================
 * 【为什么要抽这个组件】
 * 此前私聊发送散落在两处：
 *   - src/core/core.cpp 的 Core::sendGroupPrivateMessage —— 协议调用与错误翻译
 *   - src/widget/form/conferenceform.cpp 的 sendGroupPrivateMessageTo —— 弹输入框
 * 结果是两边各管一半：界面自己拼错误文案、核心只判空不判长度，
 * 于是用户发长消息时只能看到"错误码 7"这种天书（见下方根因）。
 *
 * 抽到这里之后：长度规则只有一处定义，界面只管收发的 UI。
 *
 * ============================================================================
 * 【长度上限：为什么会出现"错误码 7"】
 * 协议限制单条消息不得超过 TOX_GROUP_MAX_MESSAGE_LENGTH = 1372 **字节**。
 * 注意是字节不是字符：UTF-8 下中文一字占 3 字节，所以 1372 字节约合 457 个汉字。
 *
 * 旧实现只判断内容是否为空，把长度校验完全丢给协议层，
 * 超限时协议返回 TOX_ERR_GROUP_SEND_PRIVATE_MESSAGE_TOO_LONG（枚举值 7），
 * 而界面直接把这个数字显示给用户 —— 这就是"发消息失败 错误码7"的由来。
 *
 * 现在本组件在发送前就按字节数拦截并给出可读提示。
 */
class PrivateMessage
{
public:
    /**
     * @brief 单条群私聊的字节数上限（与协议层 TOX_GROUP_MAX_MESSAGE_LENGTH 一致）
     *
     * 之所以写死而不去调 tox_group_max_message_length()：
     * 该常量在头文件中就是 1372，且本组件运行在协议对象之外，
     * 为了一个编译期常量去查一次协议不值得。两者不一致时以本值为准，
     * 下方 static_assert 无法覆盖跨语言常量，但已在注释中标明来源。
     */
    static constexpr size_t MaxBytes = 1372;

    /**
     * @brief 发送结果
     *
     * 用枚举而不是 bool，是为了区分"内容问题"（可引导用户改）与
     * "环境问题"（重试无用），界面据此给出不同提示。
     */
    enum class Result {
        Sent,          ///< 已成功提交发送
        Empty,         ///< 内容为空（全空白）
        TooLong,       ///< 超过长度上限，reason 里带具体字数与上限
        GroupNotFound, ///< 群不存在（可能已解散）
        PeerNotFound,  ///< 该成员已不在群里
        Disconnected,  ///< 群连接已断开
        NoPermission,  ///< 没有权限（协议层判定）
        Failed         ///< 其他失败，reason 里带协议原始错误码
    };

    /**
     * @brief 发送一条群内私聊
     *
     * @param core 核心（非空）
     * @param groupId 群编号
     * @param peerNumber 目标成员的**群内编号**，不是公钥
     * @param content 消息内容（内部会去掉首尾空白）
     * @param reason [出参] 失败时的中文原因，可直接展示给用户
     * @return 发送结果
     */
    static Result send(Core& core, uint32_t groupId, uint32_t peerNumber, const QString& content,
                       QString* reason = nullptr);

    /**
     * @brief 校验内容是否会超长（供输入框实时提示用）
     *
     * @param content 待校验内容
     * @param outBytes [出参] 实际占用的字节数
     * @return true 表示会超长
     */
    static bool isTooLong(const QString& content, size_t* outBytes = nullptr);

    /**
     * @brief 计算内容占用的字节数
     *
     * 用 UTF-8 编码后的长度，与协议层实际收到的一致。
     * 直接用 QString::size() 会得到字符数，中文场景下只有真实字节数的 1/3，
     * 用来判断是否超长会严重失准。
     */
    static size_t byteLength(const QString& content);

    /**
     * @brief 生成"还能再输入多少字节"的提示文案
     *
     * @param content 当前内容
     * @return 剩余可用字节数
     */
    static int remainingBytes(const QString& content);
};

}  // namespace Group