/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */


#include "translator.h"

#include <QApplication>
#include <QDebug>
#include <QLibraryInfo>
#include <QLocale>
#include <QMutexLocker>
#include <QString>
#include <QCoreApplication>
#include <QStringList>
#include <QTranslator>

#include <algorithm>

QTranslator* Translator::core_translator{nullptr};
QTranslator* Translator::app_translator{nullptr};
QVector<Translator::Callback> Translator::callbacks;
QMutex Translator::lock;

/**
 * @brief Loads the translations according to the settings or locale.
 */
void Translator::translate(const QString& localeName)
{
    const QMutexLocker<QMutex> locker{&lock};

    if (core_translator == nullptr)
        core_translator = new QTranslator();

    if (app_translator == nullptr)
        app_translator = new QTranslator();

    // Remove old translations
    QCoreApplication::removeTranslator(core_translator);
    QApplication::removeTranslator(app_translator);

    // Load translations
    const QString& locale = localeName.isEmpty() ? "zh_CN" : localeName;

    if (core_translator->load(locale, ":translations/")) {
        qDebug() << "Loaded translation" << locale;

        /* 【修复·标准菜单仍是英文】原来只试 "qt_" + locale，即 qt_zh_CN.qm。
         * 但 Qt 把 QtWidgets/QtGui/QtCore 的标准文案放在 **qtbase_** 前缀的文件里，
         * 真正提供"复制/粘贴/撤销"等菜单译文的正是 qtbase_zh_CN.qm。
         * 于是即便装了语言包也匹配不上，日志长期停在 "System translation not loaded"，
         * 右键菜单里的标准项就一直是英文。
         *
         * 现在按 Qt 的实际约定依次尝试两种命名，任一命中即可。
         * 顺序无关紧要：两个文件通常由同一个语言包提供，内容一致。
         */
        const QStringList sysCandidates{"qtbase_" + locale, "qt_" + locale};

        /* 【修复·打包后标准菜单又变英文】Qt 的 TranslationsPath 在**未部署**时会解析到
         * Qt 自身的安装目录（如 C:/msys64/ucrt64/translations）。
         * 开发机上恰好把语言包放在那儿，所以开发时一切正常；
         * 但打包后的用户机器上没有 Qt，这个目录根本不存在 ——
         * 于是查找失败，右键菜单又变回英文。
         *
         * 语言包随安装包放在 exe 同级的 translations\ 下，所以必须补查这个位置。
         * 两者都查：先 Qt 官方路径（覆盖系统级安装），再应用目录（覆盖随包分发）。
         */
        QStringList searchDirs{QStringLiteral(":/translations"),
                               QCoreApplication::applicationDirPath() + "/translations"};
        const QString qtPath = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
        if (!searchDirs.contains(qtPath)) {
            searchDirs << qtPath;
        }

        bool sysLoaded = false;
        for (const QString& dir : searchDirs) {
            for (const QString& candidate : sysCandidates) {
                if (app_translator->load(candidate, dir)) {
                    QApplication::installTranslator(app_translator);
                    qDebug() << "System translation loaded" << candidate << "from" << dir;
                    sysLoaded = true;
                    break;
                }
            }
            if (sysLoaded) {
                break;
            }
        }
        const QString location = qtPath;
        if (!sysLoaded) {
            // 两种命名都没找到时把路径一并打出来，省得下次再猜目录
            qDebug() << "System translation not loaded" << locale
                     << "(尝试过" << sysCandidates.join(", ")
                     << "，目录:" << searchDirs.join(" / ") << ")";
        }

        // Application translation
        QCoreApplication::installTranslator(core_translator);
    } else {
        qDebug() << "Error loading translation" << locale;
    }

    // After the language is changed from RTL to LTR, the layout direction isn't
    // always restored
    const QString direction =
        QApplication::tr("LTR", "DO NOT TRANSLATE. Instead, set this string "
                                "to 'RTL' in right-to-left languages (for example "
                                "Hebrew and Arabic) to get proper widget layout. "
                                "This string should only ever be 'LTR' or 'RTL'.");

    QGuiApplication::setLayoutDirection(direction == "RTL" ? Qt::RightToLeft : Qt::LeftToRight);

    for (auto pair : callbacks)
        pair.second();
}

/**
 * @brief Register a function to be called when the UI needs to be retranslated.
 * @param f Function, which will called.
 * @param owner Widget to retranslate.
 */
void Translator::registerHandler(const std::function<void()>& f, QObject* owner)
{
    const QMutexLocker<QMutex> locker{&lock};
    callbacks.push_back({owner, f});
}

/**
 * @brief Unregisters all handlers of an owner.
 * @param owner Owner to unregister.
 */
void Translator::unregister(QObject* owner)
{
    const QMutexLocker<QMutex> locker{&lock};
    callbacks.erase(std::remove_if(begin(callbacks), end(callbacks),
                                   [=](const Callback& c) { return c.first == owner; }),
                    end(callbacks));
}
