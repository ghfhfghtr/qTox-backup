/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QJniObject>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QInputMethod>
#include <QTimer>
#include <QStandardPaths>
#include <QUuid>
#include <functional>

namespace MobileAttachmentPicker {
inline void open(QWidget* parent, std::function<void(const QStringList&)> selected,
                 const QString& title = QObject::tr("选择要发送的文件"),
                 const QString& filter = QString(), bool multiple = true)
{
    auto* dialog = new QFileDialog(parent, title);
    if (!filter.isEmpty()) dialog->setNameFilter(filter);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(multiple ? QFileDialog::ExistingFiles : QFileDialog::ExistingFile);
    dialog->setAcceptMode(QFileDialog::AcceptOpen);
    QObject::connect(dialog, &QFileDialog::urlsSelected, parent,
        [parent, selected](const QList<QUrl>& urls) {
            QStringList files;
            for (const QUrl& url : urls) {
                if (url.isLocalFile()) { files.append(url.toLocalFile()); continue; }
                if (url.scheme() != QStringLiteral("content")) continue;
                QFile source(url.toString(QUrl::FullyEncoded));
                if (!source.open(QIODevice::ReadOnly)) {
                    QMessageBox::warning(parent, QObject::tr("无法打开"), source.errorString());
                    continue;
                }
                const QString folder = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                    + QStringLiteral("/outgoing/") + QUuid::createUuid().toString(QUuid::WithoutBraces);
                if (!QDir().mkpath(folder)) {
                    QMessageBox::warning(parent, QObject::tr("无法打开"), QObject::tr("无法创建附件缓存目录"));
                    continue;
                }
                const QJniObject context{QNativeInterface::QAndroidApplication::context()};
                const QJniObject address = QJniObject::fromString(url.toString(QUrl::FullyEncoded));
                const QJniObject displayName = QJniObject::callStaticObjectMethod(
                    "io/github/qtox/android/MobilePlatform", "documentName",
                    "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;",
                    context.object(), address.object<jstring>());
                QString name = QFileInfo(displayName.toString()).fileName();
                if (name.isEmpty()) name = QFileInfo(QUrl::fromPercentEncoding(url.fileName().toUtf8())).fileName();
                if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral(".."))
                    name = QStringLiteral("attachment");
                const QString path = QDir(folder).filePath(name);
                QFile target(path);
                if (!target.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    QMessageBox::warning(parent, QObject::tr("无法打开"), target.errorString());
                    continue;
                }
                bool ok = true;
                while (!source.atEnd()) {
                    const QByteArray chunk = source.read(65536);
                    if (chunk.isEmpty() && source.error() != QFile::NoError) { ok = false; break; }
                    if (target.write(chunk) != chunk.size()) { ok = false; break; }
                }
                if (!target.flush()) ok = false;
                target.close();
                if (!ok) { QFile::remove(path); QMessageBox::warning(parent, QObject::tr("无法打开"), QObject::tr("读取附件失败")); continue; }
                files.append(path);
            }
            if (!files.isEmpty()) selected(files);
        }, Qt::QueuedConnection);
    if (auto* focus = QApplication::focusWidget()) focus->clearFocus();
    QGuiApplication::inputMethod()->hide();
    QTimer::singleShot(350, dialog, [dialog] { dialog->open(); });
}
}
