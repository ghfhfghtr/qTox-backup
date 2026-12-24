/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "errorlogpath.h"
#include <QElapsedTimer>

// 启动与核心服务共用的分阶段计时；日志写入时间不计入下一阶段。
class QtoxDiagnosticTimer final
{
public:
    explicit QtoxDiagnosticTimer(const QString& category_) : category(category_) { timer.start(); }
    void stage(const QString& action)
    {
        const auto elapsed = timer.elapsed();
        qtoxDiagnosticEvent(category, action, QStringLiteral("耗时=%1毫秒").arg(elapsed));
        timer.restart();
    }
private:
    QString category;
    QElapsedTimer timer;
};
