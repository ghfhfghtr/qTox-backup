/*
 * updaterland —— 【阶段一】updater 自愈落地
 *
 * 为什么需要：
 *   阶段一只替换 qtox.exe 一个文件（单文件全量 / bsdiff 增量），装不进新的
 *   updater.exe。存量用户手上是旧客户端，它的更新逻辑只有"下载一个文件 → 覆盖
 *   qtox.exe"，不认识"顺便再取一个 updater"。于是新 updater 永远送不到老用户
 *   机器上，阶段二的 package 全量包就永远自动不起来（更糟：旧 updater 会把
 *   安装包当主程序覆盖，把程序写坏）。
 *
 *   所以编译期把 updater 本体编进 qtox.exe（Qt 资源 :/updater/*），启动时再自愈
 *   写盘。补丁依然只有一个文件，updater 是"压在 exe 里的一段数据"。
 *
 * 落地目录：优先程序所在目录（与铁律 #28 三件套同目录，行为最直观），
 *           不可写则退到用户可写目录（%LOCALAPPDATA% / ~/.local/share）。
 *           两者都失败只记日志，绝不阻断启动。
 *
 * 落地后 aboutform.cpp 经 resolveUpdater() 优先使用这里的副本，阶段一升上来
 * 即带着新 updater。
 */
#pragma once

#include <QString>
#include <QStringList>

/* 落地目录（Qt 资源 :/updater/* 的宿主目录）。未落地成功时返回空串。 */
QString updaterLandDir();

/* 自愈落地：把内置 updater 本体写到用户可写目录。
 * 返回落地后的目录；无内置资源或全部写入失败时返回空串。
 * 幂等：已落地且版本标记一致时不重复写盘。 */
QString landEmbeddedUpdater();

/* 解析 updater 可执行文件路径：优先落地目录，其次 appDir。
 * appDir 传入 QCoreApplication::applicationDirPath()。
 * 找不到返回空串。 */
QString resolveUpdater(const QString &appDir, const QString &name);

/* 本机已落地 updater 的版本号（形如 "2609.25"），未落地/无标记返回空串。
 * updatecheck.cpp 用它与 manifest 的 updaterMin 比较做安全网。 */
QString landedUpdaterVersion();

// 各平台更新助手共用启动入口，传递实际日志目录并核对进程是否启动。
bool startUpdateHelper(const QString& program, const QStringList& arguments,
                       const QString& logDirectory, qint64* pid = nullptr);
