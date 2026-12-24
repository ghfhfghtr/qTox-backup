/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QColor>
#include <QImage>
#include <QPixmap>
#include <QString>

class QDebug;

/**
 * @brief 生成文字头像：彩色圆形背景 + 名字前两个字符/首字母
 * @param name  用户显示名，中文取前两个字，英文多词取两个词首字母，其余取前两个字符
 * @param size  图片尺寸（正方形像素）
 * @param seed  用于确定背景颜色的字节数（如 ToxPk），为空则用名字哈希
 * @return 带圆形白色文字的彩色 QPixmap
 */
QPixmap generateLetterAvatar(const QString& name, int size, const QByteArray& seed = QByteArray());

/**
 * @brief 把头像整体转为灰度，用于离线成员灰显（保留原尺寸与透明通道）
 * @param src 原头像
 * @return 灰度化后的 QPixmap；src 为空时原样返回
 */
QPixmap makeGrayscaleAvatar(const QPixmap& src);

class Identicon
{
    // The following constants change the appearance of the identicon
    // they have been choosen by trying to make the output look nice.
public:
    /**
     * Specifies how many rows of blocks the identicon should have
     */
    static constexpr int IDENTICON_ROWS = 5;
    /**
     * Specifies how many bytes should define the foreground color
     * must be smaller than 8, else there'll be overflows
     */
    static constexpr int IDENTICON_COLOR_BYTES = 6;

private:
    /**
     * Number of colors to use for the identicon
     */
    static constexpr int COLORS = 2;
    /**
     * Width from the center to the outside, for 5 columns it's 3, 6 -> 3, 7 -> 4
     */
    static constexpr int ACTIVE_COLS = (IDENTICON_ROWS + 1) / 2;

public:
    struct Matrix
    {
        template <typename T>
        using Data = std::array<std::array<T, IDENTICON_ROWS>, IDENTICON_ROWS>;

        std::array<QColor, COLORS> colors;
        Data<int> identicon;

        QImage toImage(int scaleFactor) const;
        static Matrix parse(std::array<QColor, COLORS> colors, const QString& str);
    };

    explicit Identicon(const QByteArray& data);
    QImage toImage(int scaleFactor = 1) const;
    Matrix toMatrix() const;
    static qreal bytesToColor(QByteArray bytes);

private:
    std::array<std::array<uint8_t, ACTIVE_COLS>, IDENTICON_ROWS> identiconColors;
    std::array<QColor, COLORS> colors;
};

bool operator==(const Identicon::Matrix& lhs, const Identicon::Matrix& rhs);
QDebug operator<<(QDebug debug, const Identicon::Matrix& matrix);
