/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#ifdef Q_OS_ANDROID
#include "src/widget/avatareditor.h"
#include "src/widget/menu/contextmenu.h"
#include "src/widget/mobile/mobileattachmentpicker.h"
#include <QMenu>
#include <QMessageBox>
#include <QTimer>
#include <functional>

// 两类头像共用非阻塞的菜单、安卓文件选择和裁剪流程。
namespace MobileAvatarPicker {
inline void show(QWidget* parent, const QPoint& position, Style* style, bool emoji,
                 std::function<void(const QPixmap&)> selected, std::function<void()> clear)
{
    auto* menu = ContextMenu::buildPersistent(ContextMenu::avatarMenu(emoji, true), style, parent,
        [parent, selected, clear](ContextMenu::Action action) {
            QTimer::singleShot(0, parent, [parent, selected, clear, action] {
                if (action == ContextMenu::Action::ClearAvatar) { clear(); return; }
                if (action != ContextMenu::Action::SetAvatar) return;
                MobileAttachmentPicker::open(parent, [parent, selected](const QStringList& paths) {
                    const QString path = paths.first();
                    // 系统文件窗口返回时安卓窗口和输入法仍可能在恢复，避免立即创建新窗口。
                    auto* resume = new QTimer(parent);
                    resume->setInterval(300);
                    QObject::connect(resume, &QTimer::timeout, parent, [parent, selected, path, resume] {
                        if (QGuiApplication::applicationState() != Qt::ApplicationActive) return;
                        resume->stop();
                        resume->deleteLater();
                        QTimer::singleShot(800, parent, [parent, selected, path] {
                            if (QGuiApplication::applicationState() != Qt::ApplicationActive) return;
                            const QPixmap image(path);
                            if (image.isNull()) {
                                QMessageBox::warning(parent, QObject::tr("无法打开"), QObject::tr("无法读取此图片。"));
                                return;
                            }
                            auto* editor = new AvatarEditorDialog(parent, image);
                            editor->setAttribute(Qt::WA_DeleteOnClose);
                            QObject::connect(editor, &QDialog::accepted, parent, [editor, selected] {
                                const QPixmap cropped = editor->getCroppedPixmap();
                                if (!cropped.isNull()) selected(cropped);
                            });
                            editor->open();
                        });
                    });
                    resume->start();
                }, QObject::tr("选择头像图片"), QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp *.webp *.svg)"), false);
            });
        });
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(position);
}
}
#endif
