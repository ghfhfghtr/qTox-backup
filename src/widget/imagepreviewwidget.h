/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2020 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QPixmap>
#include <QPushButton>
#include <QString>

class QMouseEvent;

class ImagePreviewButton : public QPushButton
{
    Q_OBJECT
public:
    explicit ImagePreviewButton(QWidget* parent = nullptr);
    ~ImagePreviewButton() override;
    ImagePreviewButton(const ImagePreviewButton&) = delete;
    ImagePreviewButton& operator=(const ImagePreviewButton&) = delete;
    ImagePreviewButton(ImagePreviewButton&&) = delete;
    ImagePreviewButton& operator=(ImagePreviewButton&&) = delete;

    void setIconFromFile(const QString& filename);
    void setIconFromPixmap(const QPixmap& pixmap);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void initialize(const QPixmap& image);
    QPixmap previewImage;
};
