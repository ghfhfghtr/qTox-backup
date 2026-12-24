/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "profileimporter.h"

#include "src/core/core.h"
#include "src/persistence/paths.h"
#include "util/ziparchive.h"

#include <QApplication>
#include <QFileDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QDirIterator>
#include <QInputDialog>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUrl>

/**
 * @class ProfileImporter
 * @brief This class provides the ability to import profile.
 * @note This class can be used before @a Nexus instance will be created,
 * consequently it can't use @a GUI class. Therefore it should use QMessageBox
 * to create dialog forms.
 */
ProfileImporter::ProfileImporter(Paths& paths_, QWidget* parent)
    : QWidget(parent)
    , paths{paths_}
{
}

/**
 * @brief Show a file dialog. Selected file will be imported as Tox profile.
 * @return True, if the import was successful. False otherwise.
 */
bool ProfileImporter::importProfile()
{
    const QString title = tr("导入档案", "import dialog title");
    const QString filter = tr("账号及备份文件 (*.tox *.zip)");
    const QString dir = QDir::homePath();

    // TODO: Change all QFileDialog instances across project to use
    // this instead of Q_NULLPTR. Possibly requires >Qt 5.9 due to:
    // https://bugreports.qt.io/browse/QTBUG-59184
    QMessageBox choice(QMessageBox::Question, title, tr("请选择备份来源。"), QMessageBox::NoButton, this);
    auto* fileButton = choice.addButton(tr("选择文件"), QMessageBox::AcceptRole);
    auto* folderButton = choice.addButton(tr("选择文件夹"), QMessageBox::ActionRole);
    choice.addButton(tr("取消"), QMessageBox::RejectRole);
    choice.exec();
    if (choice.clickedButton() == folderButton)
        return importProfile(QFileDialog::getExistingDirectory(this, title, dir));
    if (choice.clickedButton() != fileButton) return false;
    const QUrl url = QFileDialog::getOpenFileUrl(this, title, QUrl::fromLocalFile(dir), filter);
    if (url.isEmpty()) return false;
    return importProfile(url.isLocalFile() ? url.toLocalFile() : url.toString(QUrl::FullyEncoded));
}

/**
 * @brief Asks the user a question with Yes/No choices.
 * @param title Title of question window.
 * @param message Text in question window.
 * @return True if the answer is positive, false otherwise.
 */
bool ProfileImporter::askQuestion(QString title, QString message)
{
    const QMessageBox::Icon icon = QMessageBox::Warning;
    QMessageBox box(icon, title, message, QMessageBox::NoButton, this);
    QPushButton* pushButton1 = box.addButton(QApplication::tr("是"), QMessageBox::AcceptRole);
    QPushButton* pushButton2 = box.addButton(QApplication::tr("否"), QMessageBox::RejectRole);
    box.setDefaultButton(pushButton2);
    box.setEscapeButton(pushButton2);

    box.exec();
    return box.clickedButton() == pushButton1;
}

/**
 * @brief Try to import Tox profile.
 * @param path Path to Tox profile.
 * @return True, if the import was successful. False otherwise.
 */
bool ProfileImporter::importProfile(const QString& path)
{
    if (path.isEmpty())
        return false;

    QFileInfo info(path);
    if (!info.exists() && !path.startsWith(QStringLiteral("content://"))) {
        QMessageBox::warning(this, tr("文件不存在"), tr("档案不存在"),
                             QMessageBox::Ok);
        return false;
    }

    QTemporaryDir extracted;
    QString folder;
    if (info.isDir()) {
        folder = info.absoluteFilePath();
    } else {
        QFile probe(path);
        if (!probe.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(this, tr("导入失败"), tr("无法读取所选文件。"));
            return false;
        }
        const bool zip = probe.read(4) == QByteArray("PK\x03\x04", 4);
        probe.close();
        if (zip) {
            if (!extracted.isValid() || !qtox::extractFolderZip(path, extracted.path())) {
                QMessageBox::warning(this, tr("导入失败"), tr("备份包损坏或格式不受支持。请选择 qTox 导出的备份包。"));
                return false;
            }
            folder = extracted.path();
        } else if (info.suffix().compare(QStringLiteral("tox"), Qt::CaseInsensitive) != 0) {
            QMessageBox::warning(this, tr("导入失败"), tr("请选择账号文件或 qTox 备份包。"));
            return false;
        }
    }
    if (!folder.isEmpty()) {
        QStringList candidates;
        QDirIterator it(folder, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString candidate = it.next();
            if (it.fileInfo().suffix().compare(QStringLiteral("tox"), Qt::CaseInsensitive) == 0)
                candidates.append(candidate);
        }
        if (candidates.isEmpty()) {
            QMessageBox::warning(this, tr("导入失败"), tr("备份中没有找到账号文件。"));
            return false;
        }
        int selected = 0;
        if (candidates.size() > 1) {
            QStringList names;
            for (const QString& candidate : candidates) names.append(QDir(folder).relativeFilePath(candidate));
            bool accepted = false;
            const QString item = QInputDialog::getItem(this, tr("选择账号"), tr("备份中包含多个账号："),
                                                       names, 0, false, &accepted);
            if (!accepted) return false;
            selected = names.indexOf(item);
            if (selected < 0) return false;
        }
        info = QFileInfo(candidates.at(selected));
    }
    const QString profile = info.completeBaseName();
    if (profile.isEmpty() || profile == QStringLiteral(".") || profile == QStringLiteral("..")
        || profile.contains(QLatin1Char('/')) || profile.contains(QLatin1Char('\\'))) {
        QMessageBox::warning(this, tr("导入失败"), tr("无法识别账号名称。"));
        return false;
    }

    const QString settingsPath = paths.getSettingsDirPath();
    const QString profilePath = QDir(settingsPath).filePath(profile + Core::TOX_EXT);

    const bool destinationExists = QFileInfo(profilePath).exists()
        || QFileInfo(QDir(settingsPath).filePath(profile + QStringLiteral(".ini"))).exists()
        || QFileInfo(QDir(settingsPath).filePath(profile + QStringLiteral(".db"))).exists();
    if (destinationExists) {
        const QString title = tr("档案已存在", "import confirm title");
        const QString message = tr("已存在名为“%1”的账号或相关数据。"
                                   "导入会覆盖备份中包含的同名文件，您要继续吗？",
                                   "import confirm text")
                                    .arg(profile);
        const bool erase = askQuestion(title, message);

        if (!erase)
            return false; // import cancelled

    }
    // 先备份将被覆盖的文件；全部复制成功后才报告成功。
    QTemporaryDir rollback(QDir(settingsPath).filePath(QStringLiteral(".qtox-import-XXXXXX")));
    if (!rollback.isValid()) {
        QMessageBox::warning(this, tr("导入失败"), tr("无法准备导入目录。"));
        return false;
    }
    QStringList sources, destinations, originals, changed;
    for (const QString& ext : {QStringLiteral(".tox"), QStringLiteral(".ini"), QStringLiteral(".db")}) {
        const QString src = ext == QStringLiteral(".tox")
            ? (folder.isEmpty() ? path : info.filePath()) : info.dir().filePath(profile + ext);
        if (ext != QStringLiteral(".tox") && (path.startsWith(QStringLiteral("content://")) || !QFile::exists(src))) continue;
        const QString dest = QDir(settingsPath).filePath(profile + ext);
        if (QFileInfo(src).absoluteFilePath() == QFileInfo(dest).absoluteFilePath()) continue;
        if (QFile::exists(dest)) {
            if (!QFile::copy(dest, QDir(rollback.path()).filePath(profile + ext))) {
                QMessageBox::warning(this, tr("导入失败"), tr("无法备份已有账号，未做任何修改。"));
                return false;
            }
            originals.append(dest);
        }
        sources.append(src);
        destinations.append(dest);
    }
    for (int i = 0; i < sources.size(); ++i) {
        QFile input(sources.at(i));
        QSaveFile output(destinations.at(i));
        bool ok = input.open(QIODevice::ReadOnly) && output.open(QIODevice::WriteOnly);
        if (destinations.at(i) == profilePath && ok && input.size() == 0) ok = false;
        while (ok && !input.atEnd()) {
            const QByteArray chunk = input.read(65536);
            ok = !chunk.isEmpty() && output.write(chunk) == chunk.size();
        }
        ok = ok && input.error() == QFile::NoError && output.commit();
        if (!ok) {
            bool restored = true;
            for (const QString& dest : changed) {
                if (!QFile::remove(dest)) restored = false;
                if (originals.contains(dest) && !QFile::copy(QDir(rollback.path()).filePath(QFileInfo(dest).fileName()), dest)) restored = false;
            }
            if (!restored) rollback.setAutoRemove(false);
            QMessageBox::warning(this, tr("导入失败"), restored ? tr("文件读取或保存失败，原有数据已保留。")
                : tr("恢复原有文件未完全成功，备份保存在：%1").arg(rollback.path()));
            return false;
        }
        changed.append(destinations.at(i));
    }

    QMessageBox::information(this, tr("档案已导入"),
                             tr("%1.tox 导入成功").arg(profile), QMessageBox::Ok);

    return true; // import successful
}
