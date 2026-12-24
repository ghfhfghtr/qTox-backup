/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QFile>
#include <QSaveFile>
#include <QFileDialog>
#include <QUrl>
namespace MobileFileExport {
enum class Result {Saved,Cancelled,Failed};
inline bool copyToUrl(const QString& source,const QUrl& destination,QString& error)
{
    QFile input(source);if(!input.open(QIODevice::ReadOnly)){error=input.errorString();return false;}
    const auto copy=[&](QIODevice& output){
        while(!input.atEnd()) {
            const auto bytes=input.read(65536);
            if(bytes.isEmpty() && input.error()!=QFile::NoError){error=input.errorString();return false;}
            qint64 written=0;
            while(written<bytes.size()) {
                const auto count=output.write(bytes.constData()+written,bytes.size()-written);
                if(count<=0){error=output.errorString();return false;}written+=count;
            }
        }
        return true;
    };
    if(destination.isLocalFile()) {
        QSaveFile output(destination.toLocalFile());if(!output.open(QIODevice::WriteOnly)){error=output.errorString();return false;}
        if(!copy(output))return false;
        if(!output.commit()){error=output.errorString();return false;}return true;
    }
    if(destination.scheme()!=QStringLiteral("content")){error=QStringLiteral("不支持的保存位置");return false;}
    // SAF 文档 URI 不是本地目录，不能重命名或使用 QDir/QSaveFile。
    QFile output(destination.toString(QUrl::FullyEncoded));
    if(!output.open(QIODevice::WriteOnly|QIODevice::Truncate)){error=output.errorString();return false;}
    if(!copy(output))return false;
    if(!output.flush()){error=output.errorString();return false;}return true;
}
inline Result save(QWidget* parent,const QString& archive,const QString& name,QString& error)
{
    const auto url=QFileDialog::getSaveFileUrl(parent,QStringLiteral("保存文件"),QUrl(name),QStringLiteral("ZIP 文件 (*.zip)"));
    if(url.isEmpty())return Result::Cancelled;
    return copyToUrl(archive,url,error)?Result::Saved:Result::Failed;
}
}
