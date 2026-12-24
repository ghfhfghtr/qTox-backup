/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "videowindow.h"

#include "netcamview.h"

#include <QApplication>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMoveEvent>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

VideoWindow::VideoWindow(NetCamView* view, QWidget* mainWindow_, QWidget* parent)
    : QWidget(parent)
    , netcam(view)
    , mainWindow(mainWindow_)
    , isFullScreenMode(false)
    , snapped(false)
    , snapEdge(Qt::LeftEdge)
{
    setWindowTitle(view->videoEnabled() ? tr("视频通话") : tr("语音通话"));
    setMinimumSize(320, 240);
    resize(640, 480);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* topBar = new QWidget(this);

    auto* topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(8, 4, 8, 4);

    mergeBtn = new QPushButton(tr("合并"));
    fullScreenBtn = new QPushButton(tr("全屏"));
    fullScreenBtn->setObjectName(QStringLiteral("callWindowFullScreenButton"));
    mergeBtn->setProperty("qtoxVideoTextControl", true);
    fullScreenBtn->setProperty("qtoxVideoTextControl", true);

    topLayout->addWidget(mergeBtn);
    topLayout->addStretch();
    topLayout->addWidget(fullScreenBtn);

    layout->addWidget(topBar);
    layout->addWidget(netcam, 1);

    connect(mergeBtn, &QPushButton::clicked, this, &VideoWindow::mergeBackRequested);
    connect(fullScreenBtn, &QPushButton::clicked, this, &VideoWindow::toggleFullScreen);
    connect(netcam, &NetCamView::fullScreenToggleRequested, this, &VideoWindow::toggleFullScreen);

    netcam->setDetached(true);
    netcam->applyVideoTheme(this);
    connect(netcam, &NetCamView::appearanceChanged, this, [this] { netcam->applyVideoTheme(this); });
}

VideoWindow::~VideoWindow() = default;

void VideoWindow::toggleFullScreen()
{
    if (isFullScreenMode)
        exitFullScreen();
    else
        enterFullScreen();
}

void VideoWindow::enterFullScreen()
{
    isFullScreenMode = true;
    mergeBtn->hide();
    fullScreenBtn->setText(tr("退出全屏"));
    showFullScreen();
}

void VideoWindow::exitFullScreen()
{
    isFullScreenMode = false;
    mergeBtn->show();
    fullScreenBtn->setText(tr("全屏"));
    showNormal();
    if (snapped)
        checkSnap();
}

void VideoWindow::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && isFullScreenMode) {
        exitFullScreen();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void VideoWindow::closeEvent(QCloseEvent* event)
{
    if (isFullScreenMode)
        exitFullScreen();
    emit mergeBackRequested();
    event->accept();
}

void VideoWindow::moveEvent(QMoveEvent* event)
{
    QWidget::moveEvent(event);
    checkSnap();
}

void VideoWindow::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (snapped)
        checkSnap();
}

void VideoWindow::checkSnap()
{
    if (isFullScreenMode || !mainWindow || !mainWindow->isVisible())
        return;

    const QRect mainGeo = mainWindow->geometry();
    const QPoint myPos = pos();
    const QSize mySize = size();

    bool nearLeft = qAbs(myPos.x() - mainGeo.left()) < SNAP_THRESHOLD;
    bool nearRight = qAbs(myPos.x() + mySize.width() - mainGeo.right()) < SNAP_THRESHOLD;

    if (nearLeft || nearRight) {
        snapped = true;
        snapEdge = nearLeft ? Qt::LeftEdge : Qt::RightEdge;
        int newX = (snapEdge == Qt::LeftEdge) ? mainGeo.left() : mainGeo.right() - mySize.width();
        setGeometry(newX, mainGeo.top(), mySize.width(), mainGeo.height());
    } else if (snapped) {
        snapped = false;
    }
}
