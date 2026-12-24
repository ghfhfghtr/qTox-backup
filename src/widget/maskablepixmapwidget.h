/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QLabel>
#include "src/model/status.h"

class MaskablePixmapWidget final : public QLabel
{
    Q_OBJECT
public:
    MaskablePixmapWidget(QWidget* parent, QSize size, QString maskName_ = QString());
    ~MaskablePixmapWidget() override;
    void autopickBackground();
    void setClickable(bool clickable_);
    void setPixmap(const QPixmap& pmap);
    QPixmap getPixmap() const;
    void setSize(QSize size);
    void setStatusIndicator(Status::Status status);

signals:
    void clicked();

protected:
    void mousePressEvent(QMouseEvent* event) final;
    void paintEvent(QPaintEvent* event) final;
    void resizeEvent(QResizeEvent* event) final;

private:
    void updatePixmap();

private:
    QPixmap mask, unscaled;
    QSize renderedLogicalSize;
    bool pixmapDirty = true;
    QPixmap* renderTarget;
    QString maskName;
    bool clickable;
};
