/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QHash>
#include <QSet>
#include <QString>

namespace Group {

/**
 * @brief 群重入守卫（全项目唯一实现）
 *
 * 【为什么需要它】客户端启动/网络就绪后，会按本地群账把"记录里存在、
 * 但当前 tox 群列表里没有"的群逐个重新加入，并每 15 秒重试一次。
 * `tox_group_join` 对这种群经常返回成功（拿到了一个新群编号），
 * 但下一轮扫描时该群**仍然不在** tox 群列表里 —— 于是每一轮都被当成
 * "缺失"再 join 一次，最多重试 40 轮（约 10 分钟）。
 *
 * 后果不只是白耗网络：反复 join 会让同一个群的群编号来回漂移，
 * 而上层会话是按群编号认群的，编号一变就"群还在、消息却对不上人"。
 *
 * 本组件负责把"这个群本次会话还值不值得再试"收在一处：
 * - 每个群每会话最多尝试固定次数；
 * - 次数用尽仍不在群列表，就判定为失败，本会话不再尝试；
 * - 群一旦真的回来了，立刻清掉记录，重新获得完整的尝试额度。
 */
class RejoinGuard
{
public:
    /// 每个群每次会话最多尝试重入的次数
    static constexpr int kMaxAttemptsPerSession = 2;

    /// 本轮是否还允许为该群发起重入
    bool canAttempt(const QString& chatIdHex) const;

    /// 记录一次已发起的重入
    void recordAttempt(const QString& chatIdHex);

    /// 本轮确认该群仍不在 tox 群列表：次数用尽的转入失败集合
    /// @return 本次调用是否把它新判定为失败
    bool confirmStillMissing(const QString& chatIdHex);

    /// 直接判定为失败（join 返回硬错误时使用），本会话不再尝试
    void markFailed(const QString& chatIdHex);

    /// 群已回到 tox 群列表：清空该群的尝试与失败记录
    void markLoaded(const QString& chatIdHex);

    /// 该群是否已被判定为失败
    bool isFailed(const QString& chatIdHex) const;

    /// 该群本会话已尝试的次数
    int attemptCount(const QString& chatIdHex) const;

    /// 彻底清除某个群的记录（群账被删除时调用）
    void reset(const QString& chatIdHex);

    /// 清空全部记录（重新登录/更换账号时调用）
    void clear();

private:
    QHash<QString, int> attempts_;
    QSet<QString> failed_;
};

} // namespace Group
