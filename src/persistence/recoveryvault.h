/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <optional>

// 恢复码只用于解封账号原密码；档案和数据库仍使用同一个账号密码。
class RecoveryVault final
{
public:
    struct Created {
        QString code;
        QByteArray record;
    };

    static std::optional<Created> create(const QString& password);
    static std::optional<QString> recover(const QByteArray& record, const QString& code);
    // 用原子替换写入加密记录；读取限制大小并拒绝损坏格式。
    static bool saveRecord(const QString& path, const QByteArray& record);
    static std::optional<QByteArray> loadRecord(const QString& path);
    // 改密期间保留新旧密文，异常中断后仍可尝试两组密码。
    static std::optional<QByteArray> preparePasswordChange(const QByteArray& record,
                                                            const QString& oldPassword,
                                                            const QString& newPassword);
    static QStringList recoverCandidates(const QByteArray& record, const QString& code);
    static std::optional<QByteArray> changePassword(const QByteArray& record,
                                                     const QString& oldPassword,
                                                     const QString& newPassword);
};
