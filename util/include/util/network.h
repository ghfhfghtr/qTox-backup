/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025-2026 The TokTok team.
 */

#pragma once

#include <QList>

class QString;
class QHostAddress;
class QHostInfo;

namespace NetworkUtil {
bool isValidProxyAddress(const QString& address);
QList<QHostAddress> ipAddresses(const QHostInfo& hostInfo, bool enableIPv6);
} // namespace NetworkUtil
