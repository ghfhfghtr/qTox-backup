/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "voicechanger.h"
#include <QObject>
#include <QByteArray>
class QProcess;
class QTimer;
namespace VoiceChange {
class ModelJob : public QObject {
    Q_OBJECT
public:
    explicit ModelJob(QObject* parent=nullptr);
    ~ModelJob() override;
    void start(const Options&,const QByteArray& pcm,unsigned rate,bool probe=false);
    void cancel();
    static QString defaultPython();
    static QString validate(const Options&);
signals:
    void progress(const QString& stage);
    void completed(const QByteArray& pcm,unsigned rate);
    void checked();
    void failed(const QString& reason);
private:
    void readOutput();
    void fail(const QString&);
    QProcess* process;
    QTimer* timeout;
    QByteArray output;
    QByteArray errorOutput;
    bool done=false;
};
}
