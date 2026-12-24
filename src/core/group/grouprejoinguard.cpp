/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "grouprejoinguard.h"

namespace Group {

bool RejoinGuard::canAttempt(const QString& chatIdHex) const
{
    if (failed_.contains(chatIdHex)) {
        return false;
    }
    return attempts_.value(chatIdHex, 0) < kMaxAttemptsPerSession;
}

void RejoinGuard::recordAttempt(const QString& chatIdHex)
{
    ++attempts_[chatIdHex];
}

bool RejoinGuard::confirmStillMissing(const QString& chatIdHex)
{
    if (failed_.contains(chatIdHex)) {
        return false;
    }
    if (attempts_.value(chatIdHex, 0) < kMaxAttemptsPerSession) {
        return false;
    }
    failed_.insert(chatIdHex);
    return true;
}

void RejoinGuard::markFailed(const QString& chatIdHex)
{
    failed_.insert(chatIdHex);
}

void RejoinGuard::markLoaded(const QString& chatIdHex)
{
    attempts_.remove(chatIdHex);
    failed_.remove(chatIdHex);
}

bool RejoinGuard::isFailed(const QString& chatIdHex) const
{
    return failed_.contains(chatIdHex);
}

int RejoinGuard::attemptCount(const QString& chatIdHex) const
{
    return attempts_.value(chatIdHex, 0);
}

void RejoinGuard::reset(const QString& chatIdHex)
{
    attempts_.remove(chatIdHex);
    failed_.remove(chatIdHex);
}

void RejoinGuard::clear()
{
    attempts_.clear();
    failed_.clear();
}

} // namespace Group
