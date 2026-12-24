/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QByteArray>

// 校验签名 manifest 信封 {schema, payload(BASE64), signature(BASE64)}。
// 返回 true 时 payloadOut 为验签通过的真实 payload 字节（客户端只信任它）。
// 返回 false 时客户端必须 fail-closed（拒绝该 manifest），不得继续使用。
bool verifyUpdateManifest(const QByteArray& envelopeJson, QByteArray* payloadOut = nullptr);
