/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QWidget>

class NetCamView;
class QPushButton;

class VideoWindow : public QWidget
{
    Q_OBJECT
public:
    explicit VideoWindow(NetCamView* view, QWidget* mainWindow, QWidget* parent = nullptr);
    ~VideoWindow() override;

    NetCamView* netcamView() const { return netcam; }

signals:
    void mergeBackRequested();

protected:
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void checkSnap();
    void enterFullScreen();
    void exitFullScreen();
    void toggleFullScreen();

    NetCamView* netcam;
    QWidget* mainWindow;
    QPushButton* fullScreenBtn;
    QPushButton* mergeBtn;
    bool isFullScreenMode;
    bool snapped;
    Qt::Edge snapEdge;
    static constexpr int SNAP_THRESHOLD = 30;
};
