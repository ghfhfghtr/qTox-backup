/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDialog>

class QSlider;
class QLabel;
class QPushButton;

class AvatarEditorDialog : public QDialog
{
    Q_OBJECT
public:
    explicit AvatarEditorDialog(QWidget* parent, const QPixmap& image, int outputSize = 256);
    ~AvatarEditorDialog() override;

    QPixmap getCroppedPixmap() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private slots:
    void onZoomChanged(int value);
    void onResetClicked();
    void onCenterClicked();

private:
    void updatePreview();
    void clampOffset();

    QPixmap m_sourceImage;
    QPixmap m_renderTarget;
    int m_outputSize;

    double m_zoom = 1.0;
    double m_minZoom = 0.2;
    double m_maxZoom = 3.0;
    QPointF m_offset;
    QPoint m_dragStart;
    bool m_dragging = false;

    static constexpr int CanvasSize = 220;

    QLabel* m_canvasLabel = nullptr;
    QSlider* m_zoomSlider = nullptr;
    QLabel* m_previewLabel = nullptr;
    QLabel* m_zoomValueLabel = nullptr;
};
