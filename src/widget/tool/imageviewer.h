/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDialog>
#include <QPixmap>
#include <QString>

class QGraphicsScene;
class QGraphicsPixmapItem;
class QGraphicsView;
class QLabel;
class QWheelEvent;
class QKeyEvent;
class QResizeEvent;
class ImageGraphicsView;

/**
 * @brief 功能完善的图片查看器（独立顶层窗口）。
 *
 * 特性：
 *  - 基于 QGraphicsView：平滑缩放/平移，以鼠标位置为中心缩放
 *  - 可自由缩放窗口（原生窗口边框）
 *  - 工具栏：放大/缩小/适应窗口/1:1/左旋/右旋/另存为/复制/在文件夹显示
 *  - 快捷键：+/- 缩放，Ctrl+0 适应，Ctrl+1 原始，方向键旋转，Ctrl+S 另存，Esc 关闭
 *  - 双击在“适应窗口 / 100%”间切换
 */
class ImageViewer : public QDialog
{
    Q_OBJECT
public:
    explicit ImageViewer(const QString& filePath, QWidget* parent = nullptr);
    ~ImageViewer() override;
    bool isLoaded() const { return !sourcePixmap.isNull(); }

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
#ifdef Q_OS_ANDROID
    bool eventFilter(QObject* watched, QEvent* event) override;
#endif

private slots:
    void zoomIn();
    void zoomOut();
    void fitToWindow();
    void actualSize();
    void rotateLeft();
    void rotateRight();
    void saveAs();
    void copyToClipboard();
    void showInFolder();
#ifdef Q_OS_ANDROID
    void showMobileFeedback(const QString& message);
#endif

private:
    void applyTransform();
    void updateZoomLabel();
    void setScale(double newScale, const QPoint& viewportAnchor);

    QString sourcePath;
    QPixmap sourcePixmap;

    ImageGraphicsView* view = nullptr;
    QGraphicsScene* scene = nullptr;
    QGraphicsPixmapItem* pixmapItem = nullptr;
    QLabel* zoomLabel = nullptr;
#ifdef Q_OS_ANDROID
    QLabel* mobileFeedback = nullptr;
#endif

    double scale = 1.0;
    int rotation = 0;      // 累计旋转角度（度）
    bool fitMode = true;   // 当前是否处于“适应窗口”模式

    friend class ImageGraphicsView;
};
