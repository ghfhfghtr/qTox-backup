/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QMap>
#include <QMutex>
#include <QMutexLocker>
#include <memory>
// 多账号锁按完整路径持有；关闭或失败只释放目标档案，不影响其他会话。
class ProfileLockSet final
{
public:
    bool owns(const QString& directory,const QString& name) const
    { const QMutexLocker guard(&mutex);return locks.contains(key(directory,name)); }
    bool lock(const QString& directory,const QString& name)
    {
        const QMutexLocker guard(&mutex);const QString path=key(directory,name);
        if(locks.contains(path)) return true;
        auto file=std::make_shared<QLockFile>(path);file->setStaleLockTime(0);
        if(!file->tryLock()) return false;
        locks.insert(path,std::move(file));return true;
    }
    void unlock(const QString& directory,const QString& name)
    { const QMutexLocker guard(&mutex);locks.remove(key(directory,name)); }
    bool verify(const QString& directory,const QString& name)
    {
        const QMutexLocker guard(&mutex);const auto path=key(directory,name);
        if(!locks.contains(path)) return false;
        if(QFile::exists(path)) return true;
        locks.remove(path);
        auto file=std::make_shared<QLockFile>(path);file->setStaleLockTime(0);
        if(!file->tryLock()) return false;
        locks.insert(path,std::move(file));return true;
    }
private:
    static QString key(const QString& directory,const QString& name)
    { return QDir::cleanPath(QDir(directory).absoluteFilePath(name+QStringLiteral(".lock"))); }
    mutable QMutex mutex;
    QMap<QString,std::shared_ptr<QLockFile>> locks;
};
