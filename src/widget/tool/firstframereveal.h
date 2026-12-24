/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "src/persistence/errorlogpath.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoop>
#include <QGuiApplication>
#include <QLabel>
#include <QPalette>
#include <QPointer>
#include <QPixmap>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <utility>

// 首帧完成后交接窗口；未收到绘制事件时也不能让登录窗口一直停留。
class FirstFrameReveal final : public QObject
{
public:
    explicit FirstFrameReveal(QWidget* window, std::function<void()> onReady, bool embedded = false)
        : QObject(window), target(window), ready(std::move(onReady)), embeddedWindow(embedded)
    {
        elapsed.start();
#ifdef Q_OS_WIN
        if (!embeddedWindow) {
            // Give the native surface a themed fill before Windows ever composites it. Without
            // this, restoring opacity can expose the platform's white default for one frame.
            QPalette palette = target->palette();
            palette.setColor(QPalette::Window, target->palette().color(QPalette::Window));
            target->setPalette(palette);
            target->setAutoFillBackground(true);
            target->setAttribute(Qt::WA_OpaquePaintEvent, true);
            target->setWindowOpacity(0.0);
        }
#endif
        QCoreApplication::instance()->installEventFilter(this);
        QTimer::singleShot(1500, this, [this] { scheduleReveal(true); });
    }

protected:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (target && object == target && event->type() == QEvent::Paint && target->isVisible()) {
            scheduleReveal(false);
        }
        return QObject::eventFilter(object, event);
    }

private:
    void scheduleReveal(bool timedOut)
    {
        if (scheduled) return;
        scheduled = true;
        QCoreApplication::instance()->removeEventFilter(this);
        // A top-level paint is not a completed native frame: child widgets and style updates may
        // still be pending. Build a temporary snapshot while the window remains transparent so
        // making the native surface visible cannot expose the system's default white background.
        QTimer::singleShot(0, this, [this, timedOut] {
            qtoxDiagnosticEvent(QStringLiteral("启动性能"), QStringLiteral("主窗口显示交接"),
                QStringLiteral("耗时=%1毫秒，超时兜底=%2").arg(elapsed.elapsed()).arg(timedOut), 0, timedOut);
            QPointer<FirstFrameReveal> guard(this);
#ifdef Q_OS_WIN
            if (target && !embeddedWindow) {
                target->update();
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                target->repaint();
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

                QPointer<QLabel> snapshot;
                const QPixmap frame = target->grab();
                if (!frame.isNull()) {
                    auto* cover = new QLabel(target);
                    cover->setPixmap(frame);
                    cover->setGeometry(target->rect());
                    cover->setAttribute(Qt::WA_TransparentForMouseEvents);
                    cover->show();
                    cover->raise();
                    cover->repaint();
                    snapshot = cover;
                }

                // Flush the snapshot first, then reveal the native surface. The second event
                // turn lets DWM composite that surface before the login dialog is dismissed.
                QGuiApplication::sync();
                target->setWindowOpacity(1.0);
                QGuiApplication::sync();
                QTimer::singleShot(32, this, [this, guard, snapshot] {
                    if (snapshot) snapshot->deleteLater();
                    if (!guard) return;
                    completeReveal();
                });
                return;
            }
#endif
            completeReveal();
        });
    }

    void completeReveal()
    {
        auto callback = std::move(ready);
        if (callback) callback();
        deleteLater();
    }

    QElapsedTimer elapsed;
    QPointer<QWidget> target;
    std::function<void()> ready;
    bool embeddedWindow = false;
    bool scheduled = false;
};
