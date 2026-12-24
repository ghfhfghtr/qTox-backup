/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025-2026 The TokTok team.
 */

#include "util/network.h"

#include <QHostAddress>
#include <QHostInfo>
#include <QUrl>

bool NetworkUtil::isValidProxyAddress(const QString& address)
{
    const QString host=address.trimmed();
    if(host.isEmpty())return false;
    QHostAddress literal;
    if(literal.setAddress(host))return true;
    QByteArray ascii=QUrl::toAce(host);
    if(ascii.endsWith('.'))ascii.chop(1);
    if(ascii.isEmpty() || ascii.size()>253)return false;
    const auto labels=ascii.split('.');
    for(const auto& label:labels) {
        if(label.isEmpty() || label.size()>63 || label.startsWith('-') || label.endsWith('-'))return false;
        for(char c:label)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'))return false;
    }
    return true;
}

QList<QHostAddress> NetworkUtil::ipAddresses(const QHostInfo& hostInfo, bool enableIPv6)
{
    QList<QHostAddress> addresses;
    for (const QHostAddress& address : hostInfo.addresses()) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol) {
            addresses.append(address);
        } else if (enableIPv6 && address.protocol() == QAbstractSocket::IPv6Protocol) {
            addresses.append(address);
        }
    }
    return addresses;
}
