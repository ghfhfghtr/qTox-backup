/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "avatareditor.h"

#include <QPainter>
#include <QPainterPath>
#include <QSlider>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QDialogButtonBox>
#include <QApplication>
#include <QtMath>

AvatarEditorDialog::AvatarEditorDialog(QWidget* parent, const QPixmap& image, int outputSize)
    : QDialog(parent)
    , m_sourceImage(image)
    , m_outputSize(qBound(32, outputSize, 512))
{
    setWindowTitle(tr("编辑头像"));
    setFixedSize(380, 350);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(10, 8, 10, 8);
    mainLayout->setSpacing(8);

    auto* topRow = new QHBoxLayout;
    topRow->setSpacing(10);

    // Left: canvas + zoom slider
    auto* leftCol = new QVBoxLayout;
    leftCol->setSpacing(8);

    m_canvasLabel = new QLabel;
    m_canvasLabel->setFixedSize(CanvasSize, CanvasSize);
    m_canvasLabel->setStyleSheet(
        "background: #0d1117; border: 1px solid #2a3a5c; border-radius: 4px;");
    leftCol->addWidget(m_canvasLabel, 0, Qt::AlignHCenter);

    auto* sliderRow = new QHBoxLayout;
    sliderRow->setSpacing(6);
    auto* zoomOutLabel = new QLabel(QStringLiteral("🔍−"));
    zoomOutLabel->setStyleSheet("color: #888; font-size: 12px; background: transparent;");
    sliderRow->addWidget(zoomOutLabel);
    m_zoomSlider = new QSlider(Qt::Horizontal);
    m_zoomSlider->setRange(20, 300);
    m_zoomSlider->setValue(100);
    m_zoomSlider->setStyleSheet(
        "QSlider::groove:horizontal { height: 4px; background: #2a3a5c; border-radius: 2px; }"
        "QSlider::handle:horizontal { width: 14px; height: 14px; margin: -5px 0;"
        "  background: #667eea; border-radius: 7px; }");
    sliderRow->addWidget(m_zoomSlider, 1);
    auto* zoomInLabel = new QLabel(QStringLiteral("+"));
    zoomInLabel->setStyleSheet("color: #888; font-size: 12px; background: transparent;");
    sliderRow->addWidget(zoomInLabel);
    leftCol->addLayout(sliderRow);

    m_zoomValueLabel = new QLabel(tr("缩放: 100%"));
    m_zoomValueLabel->setStyleSheet("color: #888; font-size: 11px; background: transparent;");
    m_zoomValueLabel->setAlignment(Qt::AlignCenter);
    leftCol->addWidget(m_zoomValueLabel);

    topRow->addLayout(leftCol);

    // Right: preview + buttons
    auto* rightCol = new QVBoxLayout;
    rightCol->setSpacing(8);
    rightCol->setAlignment(Qt::AlignTop);

    auto* previewTitle = new QLabel(tr("最终预览"));
    previewTitle->setStyleSheet("color: #888; font-size: 11px; background: transparent;");
    previewTitle->setAlignment(Qt::AlignCenter);
    rightCol->addWidget(previewTitle);

    m_previewLabel = new QLabel;
    m_previewLabel->setFixedSize(70, 70);
    m_previewLabel->setStyleSheet(
        "border-radius: 35px; border: 2px solid #3a4a6c; background: #0d1117;");
    rightCol->addWidget(m_previewLabel, 0, Qt::AlignHCenter);

    auto* resetBtn = new QPushButton(tr("↺ 重置位置"));
    resetBtn->setStyleSheet(
        "QPushButton { background: #2a3a5c; color: #ccc; border: 1px solid #3a4a6c;"
        "  border-radius: 4px; padding: 5px 10px; font-size: 11px; }"
        "QPushButton:hover { background: #3a4a6c; }");
    connect(resetBtn, &QPushButton::clicked, this, &AvatarEditorDialog::onResetClicked);
    rightCol->addWidget(resetBtn);

    auto* centerBtn = new QPushButton(tr("⊞ 居中"));
    centerBtn->setStyleSheet(
        "QPushButton { background: #2a3a5c; color: #ccc; border: 1px solid #3a4a6c;"
        "  border-radius: 4px; padding: 5px 10px; font-size: 11px; }"
        "QPushButton:hover { background: #3a4a6c; }");
    connect(centerBtn, &QPushButton::clicked, this, &AvatarEditorDialog::onCenterClicked);
    rightCol->addWidget(centerBtn);

    rightCol->addStretch();

    topRow->addLayout(rightCol);
    mainLayout->addLayout(topRow);

    // Bottom buttons
    auto* btnBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    btnBox->button(QDialogButtonBox::Ok)->setText(tr("✓ 确认头像"));
    btnBox->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    btnBox->button(QDialogButtonBox::Ok)->setStyleSheet(
        "QPushButton { background: #667eea; color: #fff; border: none;"
        "  border-radius: 6px; padding: 7px 20px; font-weight: bold; }"
        "QPushButton:hover { background: #5a6fd6; }");
    btnBox->button(QDialogButtonBox::Cancel)->setStyleSheet(
        "QPushButton { background: #2a3a5c; color: #ccc; border: 1px solid #3a4a6c;"
        "  border-radius: 6px; padding: 7px 20px; }"
        "QPushButton:hover { background: #3a4a6c; }");
    connect(btnBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(btnBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    mainLayout->addWidget(btnBox);

    // Connect zoom slider
    connect(m_zoomSlider, &QSlider::valueChanged, this, &AvatarEditorDialog::onZoomChanged);

    // Calculate initial zoom to fit image in canvas
    if (!m_sourceImage.isNull()) {
        const double imgW = m_sourceImage.width();
        const double imgH = m_sourceImage.height();
        const double fitZoom = qMin(static_cast<double>(CanvasSize) / imgW,
                                    static_cast<double>(CanvasSize) / imgH);
        m_zoom = qBound(m_minZoom, fitZoom, m_maxZoom);
        m_zoomSlider->setValue(qRound(m_zoom * 100));
    }

    onCenterClicked();
}

AvatarEditorDialog::~AvatarEditorDialog() = default;

QPixmap AvatarEditorDialog::getCroppedPixmap() const
{
    if (m_sourceImage.isNull()) {
        return QPixmap();
    }

    // 导出固定像素分辨率，不混用屏幕缩放与图片坐标。
    const int hiSize = m_outputSize;
    QPixmap result(hiSize, hiSize);
    result.fill(Qt::transparent);

    QPainter painter(&result);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setRenderHint(QPainter::Antialiasing, true);

    // Calculate the visible region in the source image
    const double scale = m_zoom;
    const double srcW = m_sourceImage.width() * scale;
    const double srcH = m_sourceImage.height() * scale;

    // Position of the source image on the canvas (in canvas coordinates)
    const double imgX = (CanvasSize - srcW) / 2.0 + m_offset.x();
    const double imgY = (CanvasSize - srcH) / 2.0 + m_offset.y();

    // The circle center on the canvas
    const double cx = CanvasSize / 2.0;
    const double cy = CanvasSize / 2.0;
    const double radius = CanvasSize / 2.0;

    // Map canvas coordinates to source image coordinates
    // Canvas (cx, cy) maps to source image center
    // Source image occupies [imgX, imgX+srcW] x [imgY, imgY+srcH] on canvas
    const double srcCenterX = (cx - imgX) / scale;
    const double srcCenterY = (cy - imgY) / scale;
    const double srcRadius = radius / scale;

    // Draw the cropped circle at high resolution
    const QRectF srcRect(srcCenterX - srcRadius, srcCenterY - srcRadius,
                         srcRadius * 2, srcRadius * 2);

    // Use QPainterPath for circular clipping
    QPainterPath clipPath;
    clipPath.addEllipse(QRectF(0, 0, hiSize, hiSize));
    painter.setClipPath(clipPath);

    // Draw the source image scaled to the output size
    const QRectF targetRect(0, 0, hiSize, hiSize);
    painter.drawPixmap(targetRect, m_sourceImage, srcRect);

    painter.end();
    return result;
}

void AvatarEditorDialog::paintEvent(QPaintEvent* event)
{
    QDialog::paintEvent(event);

    if (m_sourceImage.isNull() || m_canvasLabel == nullptr) {
        return;
    }

    // Render the canvas
    QPixmap canvas(CanvasSize, CanvasSize);
    canvas.fill(QColor("#0d1117"));

    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setRenderHint(QPainter::Antialiasing, true);

    // Draw checkerboard pattern for transparency
    const int tileSize = 8;
    for (int y = 0; y < CanvasSize; y += tileSize) {
        for (int x = 0; x < CanvasSize; x += tileSize) {
            QColor c(((x / tileSize) + (y / tileSize)) % 2 == 0
                     ? QColor("#1a1a2e") : QColor("#16213e"));
            painter.fillRect(x, y, tileSize, tileSize, c);
        }
    }

    // Draw the source image
    const double scale = m_zoom;
    const double srcW = m_sourceImage.width() * scale;
    const double srcH = m_sourceImage.height() * scale;
    const double imgX = (CanvasSize - srcW) / 2.0 + m_offset.x();
    const double imgY = (CanvasSize - srcH) / 2.0 + m_offset.y();

    painter.drawPixmap(QRectF(imgX, imgY, srcW, srcH), m_sourceImage, m_sourceImage.rect());

    painter.end();

    // Apply circular mask with darkened outside
    QPixmap masked(CanvasSize, CanvasSize);
    masked.fill(Qt::transparent);
    {
        QPainter mp(&masked);
        mp.setRenderHint(QPainter::Antialiasing, true);

        // Draw darkened circle outside
        QPainterPath circlePath;
        circlePath.addEllipse(QRectF(0, 0, CanvasSize, CanvasSize));
        QPainterPath fullRect;
        fullRect.addRect(QRectF(0, 0, CanvasSize, CanvasSize));
        QPainterPath outsidePath = fullRect.subtracted(circlePath);

        mp.setClipPath(outsidePath);
        mp.drawPixmap(0, 0, canvas);
        mp.setClipping(false);

        // Darken outside area
        mp.fillRect(QRectF(0, 0, CanvasSize, CanvasSize), QColor(0, 0, 0, 120));

        // Draw the circle area (bright)
        mp.setClipPath(circlePath);
        mp.drawPixmap(0, 0, canvas);
        mp.setClipping(false);

        // Draw circle border
        mp.setPen(QPen(QColor(102, 126, 234, 180), 2, Qt::DashLine));
        mp.setBrush(Qt::NoBrush);
        mp.drawEllipse(QRectF(1, 1, CanvasSize - 2, CanvasSize - 2));

        mp.end();
    }

    m_canvasLabel->setPixmap(masked);

    // Update preview
    updatePreview();
}

void AvatarEditorDialog::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_canvasLabel != nullptr) {
        // Check if click is within canvas area
        const QRect canvasRect = m_canvasLabel->geometry();
        if (canvasRect.contains(event->pos())) {
            m_dragging = true;
            m_dragStart = event->pos();
            setCursor(Qt::ClosedHandCursor);
        }
    }
    QDialog::mousePressEvent(event);
}

void AvatarEditorDialog::mouseMoveEvent(QMouseEvent* event)
{
    if (m_dragging) {
        const QPoint delta = event->pos() - m_dragStart;
        m_dragStart = event->pos();
        m_offset += QPointF(delta.x(), delta.y());
        clampOffset();
        update();
    }
    QDialog::mouseMoveEvent(event);
}

void AvatarEditorDialog::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragging = false;
        unsetCursor();
    }
    QDialog::mouseReleaseEvent(event);
}

void AvatarEditorDialog::wheelEvent(QWheelEvent* event)
{
    const double delta = event->angleDelta().y() / 120.0;
    const double newZoom = m_zoom + delta * 0.1;
    m_zoom = qBound(m_minZoom, newZoom, m_maxZoom);
    m_zoomSlider->setValue(qRound(m_zoom * 100));
    clampOffset();
    update();
}

void AvatarEditorDialog::onZoomChanged(int value)
{
    m_zoom = value / 100.0;
    m_zoomValueLabel->setText(tr("缩放: %1%").arg(value));
    clampOffset();
    update();
}

void AvatarEditorDialog::onResetClicked()
{
    if (m_sourceImage.isNull()) {
        return;
    }
    const double imgW = m_sourceImage.width();
    const double imgH = m_sourceImage.height();
    const double fitZoom = qMin(static_cast<double>(CanvasSize) / imgW,
                                static_cast<double>(CanvasSize) / imgH);
    m_zoom = qBound(m_minZoom, fitZoom, m_maxZoom);
    m_zoomSlider->setValue(qRound(m_zoom * 100));
    m_offset = QPointF(0, 0);
    update();
}

void AvatarEditorDialog::onCenterClicked()
{
    m_offset = QPointF(0, 0);
    update();
}

void AvatarEditorDialog::updatePreview()
{
    if (m_sourceImage.isNull() || m_previewLabel == nullptr) {
        return;
    }

    // Generate a small preview
    const int prevSize = 70;
    const int dpr = qMax(1, static_cast<int>(qApp->devicePixelRatio()));
    QPixmap prev(prevSize * dpr, prevSize * dpr);
    prev.setDevicePixelRatio(dpr);
    prev.fill(Qt::transparent);

    QPainter painter(&prev);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setRenderHint(QPainter::Antialiasing, true);

    // Clip to circle
    QPainterPath clipPath;
    clipPath.addEllipse(QRectF(0, 0, prevSize, prevSize));
    painter.setClipPath(clipPath);

    // Map canvas coordinates to source image coordinates
    const double scale = m_zoom;
    const double srcW = m_sourceImage.width() * scale;
    const double srcH = m_sourceImage.height() * scale;
    const double imgX = (CanvasSize - srcW) / 2.0 + m_offset.x();
    const double imgY = (CanvasSize - srcH) / 2.0 + m_offset.y();

    const double cx = CanvasSize / 2.0;
    const double cy = CanvasSize / 2.0;
    const double radius = CanvasSize / 2.0;

    const double srcCenterX = (cx - imgX) / scale;
    const double srcCenterY = (cy - imgY) / scale;
    const double srcRadius = radius / scale;

    const QRectF srcRect(srcCenterX - srcRadius, srcCenterY - srcRadius,
                         srcRadius * 2, srcRadius * 2);
    const QRectF targetRect(0, 0, prevSize, prevSize);

    painter.drawPixmap(targetRect, m_sourceImage, srcRect);
    painter.end();

    m_previewLabel->setPixmap(prev);
}

void AvatarEditorDialog::clampOffset()
{
    if (m_sourceImage.isNull()) {
        return;
    }

    const double scale = m_zoom;
    const double srcW = m_sourceImage.width() * scale;
    const double srcH = m_sourceImage.height() * scale;

    // Ensure the circle area is always covered by the image
    const double halfImg = qMin(srcW, srcH) / 2.0;
    const double maxOffset = qMax(0.0, halfImg - CanvasSize / 2.0);

    m_offset.setX(qBound(-maxOffset, m_offset.x(), maxOffset));
    m_offset.setY(qBound(-maxOffset, m_offset.y(), maxOffset));
}
