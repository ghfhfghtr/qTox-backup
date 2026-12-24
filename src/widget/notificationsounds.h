/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QString>

// 所有通知事件共用同一套保存、资源选择和音频导入规则。
class NotificationSounds {
public:
    enum Event { Sent, ReceivedActive, ReceivedInactive, CallEnd, CallOutgoing, CallIncoming, Count };
    static bool enabled(const QString& directory);
    static void setEnabled(const QString& directory, bool enabled);
    static QString eventKey(Event event);
    static QString eventTitle(Event event);
    static QString selectedPath(const QString& directory, Event event);
    static bool hasLocalSound(const QString& directory, Event event);
    static int mode(const QString& directory, Event event);
    static void setMode(const QString& directory, Event event, int mode);
    static bool importFile(const QString& directory, Event event, const QString& file, QString* error);
};
