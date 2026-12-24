/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2020 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/core/untrustedimage.h"
#include "imagepreviewwidget.h"

#include "src/model/exiftransform.h"

#include <QApplication>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QString>

namespace {
QPixmap pixmapFromFile(const QString& filename)
{
    static const QStringList previewExtensions = {
        "gif",  // Graphics Interchange Format
        "jpeg", // Joint Photographic Experts Group
        "jpg",  // Joint Photographic Experts Group
        "png",  // Portable Network Graphics
        "qoi",  // Quite OK Image Format
        "svg",  // Scalable Vector Graphics
        "webp", // WebP
    };

    if (!previewExtensions.contains(QFileInfo(filename).suffix().toLower())) {
        return {};
    }

    // 【防御】超大文件不做预览：避免 UI 线程长时间冻结与内存暴涨
    constexpr qint64 MaxPreviewFileSize = 32 * 1024 * 1024;
    const QFileInfo info(filename);
    if (!info.exists() || info.size() <= 0 || info.size() > MaxPreviewFileSize) {
        return {};
    }

    if (QFileInfo(filename).suffix().compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0) {
        QFile input(filename);
        if (!input.open(QIODevice::ReadOnly)) return {};
        const auto checked = UntrustedImage::decode(input.readAll());
        return QPixmap::fromImage(checked.scaled(QSize(1600, 1600), Qt::KeepAspectRatio,
                                                Qt::SmoothTransformation));
    }
    // 【防御】按比例缩小解码，避免全分辨率解码大图导致界面卡死数秒甚至崩溃
    const QSize maxSize(1600, 1600);

    QImageReader reader(filename);
    const QSize sourceSize = reader.size();
    if (!sourceSize.isValid() || sourceSize.width() <= 0 || sourceSize.height() <= 0) {
        return {};
    }
    if (sourceSize.width() > maxSize.width() || sourceSize.height() > maxSize.height()) {
        reader.setScaledSize(sourceSize.scaled(maxSize, Qt::KeepAspectRatio));
    }

    QImage image = reader.read();
    if (image.isNull()) {
        return {};
    }

    // 【防御】解码插件不支持按比例缩小时的回退（如某些 SVG 插件）
    if (image.width() > maxSize.width() || image.height() > maxSize.height()) {
        image = image.scaled(maxSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    // 读取原始字节用于 EXIF 方向解析（受上面大小上限约束）
    QByteArray imageFileData;
    QFile imageFile(filename);
    if (imageFile.open(QIODevice::ReadOnly)) {
        imageFileData = imageFile.readAll();
    }
    auto orientation = ExifTransform::getOrientation(imageFileData);
    image = ExifTransform::applyTransformation(image, orientation);

    return QPixmap::fromImage(image);
}

QPixmap scaleCropIntoSquare(const QPixmap& source, const int targetSize)
{
    QPixmap result;

    /* 最小尺寸不小于图标，避免小图被拉伸模糊 */
    if (source.width() < targetSize || source.height() < targetSize) {
        result = source;
    } else {
        result = source.scaled(targetSize, targetSize, Qt::KeepAspectRatioByExpanding,
                                Qt::SmoothTransformation);
    }

    /* 裁剪成正方形，保证不溢出矩形区域 */
    if (result.width() > targetSize) {
        return result.copy((result.width() - targetSize) / 2, 0, targetSize, targetSize);
    }
    if (result.height() > targetSize) {
        return result.copy(0, (result.height() - targetSize) / 2, targetSize, targetSize);
    }

    return result;
}

QString getToolTipDisplayingImage(const QPixmap& image)
{
    // 【防御】tooltip 里嵌入 base64 图片，限制预览尺寸，避免生成超大富文本导致崩溃
    constexpr int MaxToolTipWidth = 960;
    constexpr int MaxToolTipHeight = 720;

    const QRect desktopSize =
        QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->geometry() : QRect();
    const int maxPreviewWidth =
        desktopSize.isValid() ? qMin(desktopSize.width() / 2, MaxToolTipWidth) : MaxToolTipWidth;
    const int maxPreviewHeight =
        desktopSize.isValid() ? qMin(desktopSize.height() / 2, MaxToolTipHeight) : MaxToolTipHeight;
    const QPixmap previewImage = [&image, maxPreviewWidth, maxPreviewHeight]() {
        if (image.width() > maxPreviewWidth || image.height() > maxPreviewHeight) {
            return image.scaled(maxPreviewWidth, maxPreviewHeight, Qt::KeepAspectRatio,
                                Qt::SmoothTransformation);
        }
        return image;
    }();

    QByteArray imageData;
    QBuffer buffer(&imageData);
    buffer.open(QIODevice::WriteOnly);
    if (!previewImage.save(&buffer, "PNG")) {
        return {};
    }
    buffer.close();

    return "<img src=data:image/png;base64," + QString::fromUtf8(imageData.toBase64()) + "/>";
}

} // namespace

ImagePreviewButton::ImagePreviewButton(QWidget* parent)
    : QPushButton(parent)
{
    // 图片预览不是胶囊操作按钮，由本组件统一管理矩形圆角与缩放。
    setProperty("qtoxManagedGeometryStyle", true);
}

ImagePreviewButton::~ImagePreviewButton() = default;

void ImagePreviewButton::initialize(const QPixmap& image)
{
    previewImage = image.scaled(QSize(512, 512), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    auto desiredSize = qMin(width(), height());
    desiredSize = qMax(desiredSize, 4) - 4;

    auto croppedImage = scaleCropIntoSquare(image, desiredSize);
    setIcon(QIcon(croppedImage));
    setIconSize(croppedImage.size());
    setToolTip(getToolTipDisplayingImage(image));
    update();
}

void ImagePreviewButton::paintEvent(QPaintEvent* event)
{
    if (previewImage.isNull()) {
        QPushButton::paintEvent(event);
        return;
    }
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QRectF area = QRectF(rect()).adjusted(1, 1, -1, -1);
    const qreal radius = qMin<qreal>(6, area.height() / 6);
    QPainterPath clip;
    clip.addRoundedRect(area, radius, radius);
    painter.setClipPath(clip);
    // 居中等比填满，不拉伸图片，也不受普通按钮的胶囊圆角影响。
    QSizeF source = previewImage.size();
    source.scale(area.size(), Qt::KeepAspectRatioByExpanding);
    const QRectF target(area.center() - QPointF(source.width() / 2, source.height() / 2), source);
    painter.drawPixmap(target, previewImage, QRectF(previewImage.rect()));
}

void ImagePreviewButton::setIconFromFile(const QString& filename)
{
    initialize(pixmapFromFile(filename));
}

void ImagePreviewButton::setIconFromPixmap(const QPixmap& pixmap)
{
    initialize(pixmap);
}
