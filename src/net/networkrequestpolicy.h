/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QNetworkRequest>

namespace NetworkRequestPolicy
{
inline void applyCompatibilityPolicy(QNetworkRequest& request)
{
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    // Qt 6.4 的 OpenSSL 后端在部分 Debian 12/13 环境复用 HTTP/2 TLS 会话时会访问
    // 已释放的会话对象。更新和节点拉取不需要 HTTP/2 的多路复用，固定 HTTP/1.1 更稳定。
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
#else
    Q_UNUSED(request);
#endif
}
}
