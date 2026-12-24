/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QElapsedTimer>
#include <android/log.h>
#include <QEvent>
#include <QObject>
#include <array>
// 只在事件异常密集时每五秒汇总一次，不记录控件文字或账号内容。
namespace MobileUiProbe {
inline void record(QObject* object, QEvent* event)
{
    static QElapsedTimer clock;
    static std::array<int,256> counts{};
    static std::array<QByteArray,256> owners{};
    static int total=0;
    static bool reporting=false;
    if(reporting) return;
    if(!clock.isValid()) clock.start();
    const int index=qMin(255,static_cast<int>(event->type()));
    ++counts[index];++total;
    if(counts[index]%100==1) owners[index]=QByteArray(object->metaObject()->className())+":"+object->objectName().toUtf8();
    if(clock.elapsed()<5000) return;
    reporting=true;
    if(total>1000) {
        for(int i=0;i<256;++i)if(counts[i]>100)
            __android_log_print(ANDROID_LOG_WARN,"QtoxUiLoad","event=%d count=%d owner=%s",i,counts[i],owners[i].constData());
    }
    counts.fill(0);total=0;clock.restart();reporting=false;
}
}
