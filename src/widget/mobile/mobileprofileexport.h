/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "mobilefileexport.h"
#include "src/persistence/settings.h"
#include "src/persistence/databackupmanager.h"
#include "util/ziparchive.h"
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QDir>
#include <QDateTime>
namespace MobileProfileExport {
inline MobileFileExport::Result run(QWidget* parent,Settings& settings,const QString& profile,bool fullBackup,QString& error)
{
    using Result=MobileFileExport::Result;
    const auto cache=QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if(cache.isEmpty() || !QDir().mkpath(cache)){error=QStringLiteral("无法创建备份临时目录");return Result::Failed;}
    QTemporaryDir temporary(QDir(cache).filePath(QStringLiteral("qtox-export-XXXXXX")));
    if(!temporary.isValid()){error=temporary.errorString();return Result::Failed;}
    QString folder;
    if(fullBackup) {
        if(!DataBackup::backupNow(settings,&error))return Result::Failed;
        folder=DataBackup::effectiveBackupDir(settings);
    } else {
        folder=QDir(temporary.path()).filePath(QStringLiteral("database"));
        if(!QDir().mkpath(folder)){error=QStringLiteral("无法创建导出目录");return Result::Failed;}
        int copied=0;
        for(const auto& extension:{".tox",".ini",".db"}) {
            const QString name=profile+QString::fromLatin1(extension);
            const QString source=QDir(settings.getPaths().getSettingsDirPath()).filePath(name);
            if(!QFile::exists(source))continue;
            if(!QFile::copy(source,QDir(folder).filePath(QFileInfo(name).fileName()))){error=QStringLiteral("无法读取完整的账号数据");return Result::Failed;}
            ++copied;
        }
        if(!copied){error=QStringLiteral("未找到账号数据");return Result::Failed;}
    }
    const auto name=QStringLiteral("qtox_%1_%2.zip").arg(fullBackup?QStringLiteral("backup"):QFileInfo(profile).fileName(),QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    const auto zip=QDir(temporary.path()).filePath(name);
    if(!qtox::createFolderZip(folder,zip)){error=QStringLiteral("备份打包失败");return Result::Failed;}
    return MobileFileExport::save(parent,zip,name,error);
}
}
