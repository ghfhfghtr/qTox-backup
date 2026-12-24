/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "databackupmanager.h"
#include <QStandardPaths>

#include "paths.h"
#include "settings.h"

#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

namespace {

// 顶层数据文件白名单（小写扩展名）：联系人存档 / 各类设置 / 聊天数据库 / 群信息等
const QStringList dataFileSuffixes{QStringLiteral("tox"), QStringLiteral("ini"),
                                   QStringLiteral("db"),  QStringLiteral("json")};

// 需要整树备份的数据子目录
const QStringList dataDirNames{QStringLiteral("avatars"), QStringLiteral("images"),
                               QStringLiteral("voice"), QStringLiteral("transfers")};

// 程序自带示例文件，不属于用户数据
const QString excludedFileName = QStringLiteral("bootstrapNodes.example.json");

// 路径是否等于 dir 或位于 dir 之内（备份目录自身必须被收集逻辑排除；
// 同时用于拒绝"备份位置落在数据目录上层/同处"这类会误删源数据的配置）
bool isInsideDir(const QString& path, const QString& dir)
{
    const QString p = QDir::cleanPath(path);
    const QString d = QDir::cleanPath(dir);
    // Windows 下路径大小写不敏感统一比较；Linux 下误判概率近似为零，只会多排除不会漏收
    if (p.compare(d, Qt::CaseInsensitive) == 0) {
        return true;
    }
    return p.startsWith(d + QLatin1Char('/'), Qt::CaseInsensitive);
}

// 单个数据根目录的待备份文件清单
struct RootPlan {
    QString root;       // 源根目录
    QString backupName; // 备份目录下对应的子目录名（同名已去重）
    QStringList srcs;   // 源文件绝对路径
    QStringList rels;   // 相对根目录的路径（备份内相对路径，统一用 '/'）
    int count() const
    {
        return srcs.size();
    }
};

// 收集单个根目录下的全部备份对象
RootPlan collectRoot(const QString& root, const QString& backupName, const QString& backupDir)
{
    RootPlan plan;
    plan.root = root;
    plan.backupName = backupName;

    const QDir rootDir(root);

    // 顶层数据文件：*.tox / *.ini / *.db / *.json（排除程序自带示例与备份目录自身）
    const QFileInfoList topFiles =
        rootDir.entryInfoList(QDir::Files | QDir::Hidden | QDir::System, QDir::Name);
    for (const QFileInfo& fi : topFiles) {
        if (fi.fileName().compare(excludedFileName, Qt::CaseInsensitive) == 0) {
            continue;
        }
        if (!dataFileSuffixes.contains(fi.suffix().toLower())) {
            continue;
        }
        if (isInsideDir(fi.absoluteFilePath(), backupDir)) {
            continue;
        }
        plan.srcs.append(fi.absoluteFilePath());
        plan.rels.append(fi.fileName());
    }

    // 数据子目录整树（头像 / 聊天图片 / 语音 / 接收文件）
    for (const QString& dirName : dataDirNames) {
        const QString subAbs = rootDir.filePath(dirName);
        QDirIterator it(subAbs, QDir::Files | QDir::Hidden | QDir::System,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString abs = it.next();
            if (isInsideDir(abs, backupDir)) {
                continue;
            }
            plan.srcs.append(abs);
            QString rel = rootDir.relativeFilePath(abs);
            rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
            plan.rels.append(rel);
        }
    }

    return plan;
}

// 判断该根目录是否需要备份：任一源文件在备份中缺失、或比备份中的副本新
bool planNeedsBackup(const RootPlan& plan, const QString& backupDir)
{
    const QDir dstRootDir(QDir(backupDir).filePath(plan.backupName));
    for (int i = 0; i < plan.count(); ++i) {
        const QFileInfo dstInfo(dstRootDir.filePath(plan.rels.at(i)));
        if (!dstInfo.exists()) {
            return true;
        }
        if (QFileInfo(plan.srcs.at(i)).lastModified() > dstInfo.lastModified()) {
            return true;
        }
    }
    return false;
}

// 整树替换某个根目录的备份：先删旧子树（只保留最新一份），再逐文件拷贝
bool copyRoot(const RootPlan& plan, const QString& backupDir, QString& errorOut)
{
    const QString dstRoot = QDir(backupDir).filePath(plan.backupName);
    if (QFileInfo::exists(dstRoot)) {
        QDir oldDir(dstRoot);
        if (!oldDir.removeRecursively()) {
            errorOut = QStringLiteral("无法清理旧备份目录：%1").arg(dstRoot);
            return false;
        }
    }

    for (int i = 0; i < plan.count(); ++i) {
        const QString dst = QDir(dstRoot).filePath(plan.rels.at(i));
        const QString dstParent = QFileInfo(dst).path();
        if (!QDir().mkpath(dstParent)) {
            errorOut = QStringLiteral("无法创建备份子目录：%1").arg(dstParent);
            return false;
        }
        if (!QFile::copy(plan.srcs.at(i), dst)) {
            errorOut = QStringLiteral("复制文件失败：%1 → %2").arg(plan.srcs.at(i), dst);
            return false;
        }
    }
    return true;
}

// 备份公共执行器：组装两个数据根目录 → 防呆校验 → 收集 →（可选）变化比对 → 整树替换
bool runBackup(const Settings& settings, bool onlyIfChanged, QString* errorOut)
{
    static QString dummyError;
    QString& error = errorOut != nullptr ? *errorOut : dummyError;
    error.clear();

    const QString backupDir = DataBackup::effectiveBackupDir(settings);
    if (backupDir.isEmpty()) {
        error = QStringLiteral("备份目录无效（为空）");
        return false;
    }

    // 数据根目录：主根 + 副根；Windows 下两者相同，去重后只备一次
    QStringList roots;
    roots.append(settings.getPaths().getSettingsDirPath());
    const QString appDataDir = settings.getPaths().getAppDataDirPath();
    if (QDir::cleanPath(appDataDir).compare(QDir::cleanPath(roots.first()),
                                            Qt::CaseInsensitive)
        != 0) {
        roots.append(appDataDir);
    }

    // 防呆：拒绝"备份位置与数据目录相同、或位于数据目录上层"的配置，
    // 否则备份子树可能与源数据重叠，导致删旧备份时误删源数据
    for (const QString& root : roots) {
        if (isInsideDir(root, backupDir)) {
            error = QStringLiteral("备份位置不能与数据目录相同或位于其上层：%1").arg(root);
            return false;
        }
    }

    // 收集两个根目录（备份子目录名同名时加后缀去重；正常情况不会发生）
    QStringList usedNames;
    QList<RootPlan> plans;
    for (const QString& root : roots) {
        QString name = QFileInfo(QDir::cleanPath(root)).fileName();
        if (name.isEmpty()) {
            name = QStringLiteral("数据");
        }
        if (usedNames.contains(name, Qt::CaseInsensitive)) {
            name += QStringLiteral("_2");
        }
        usedNames.append(name);
        plans.append(collectRoot(root, name, backupDir));
    }

    bool copiedAny = false;
    int copiedCount = 0;
    for (const RootPlan& plan : plans) {
        if (onlyIfChanged && !planNeedsBackup(plan, backupDir)) {
            continue;
        }
        if (!copyRoot(plan, backupDir, error)) {
            qWarning().noquote() << QStringLiteral("数据备份失败：") << error;
            return false;
        }
        copiedAny = true;
        copiedCount += plan.count();
    }

    if (onlyIfChanged && !copiedAny) {
        qDebug().noquote() << QStringLiteral("数据自上次备份后无变化，跳过自动备份");
        return true;
    }

    qInfo().noquote() << QStringLiteral("数据备份完成：共 %1 个文件 → %2")
                             .arg(copiedCount)
                             .arg(backupDir);
    return true;
}

} // namespace

namespace DataBackup {

/**
 * @brief 计算生效的备份目录
 * @details 用户设置的目录优先；未设置时用主数据目录旁的"备份"文件夹
 *          （Windows: %APPDATA%\tox\备份；Linux: ~/.config/tox/备份），
 *          符合"备份默认放在配置文件位置旁边、单独文件夹"的要求。
 */
QString effectiveBackupDir(const Settings& settings)
{
#ifdef Q_OS_ANDROID
    const QString base=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return base.isEmpty()?QString():QDir(base).filePath(QStringLiteral("backups"));
#endif
    const QString configured = settings.getAutoBackupDir().trimmed();
    if (!configured.isEmpty()) {
        return QDir::cleanPath(configured);
    }
    return QDir(settings.getPaths().getSettingsDirPath()).filePath(QStringLiteral("备份"));
}

/**
 * @brief 手动全量备份一次（设置页"立即手动备份一次"按钮走这里）
 */
bool backupNow(const Settings& settings, QString* errorOut)
{
    return runBackup(settings, false, errorOut);
}

/**
 * @brief 退出程序时的自动备份：数据有变化才执行
 */
bool backupIfChanged(const Settings& settings, QString* errorOut)
{
    return runBackup(settings, true, errorOut);
}

} // namespace DataBackup
