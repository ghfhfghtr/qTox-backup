/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2017-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

class QSize;
class QSplitter;
class QByteArray;

class SplitterRestorer
{
public:
    // 【自定义修改】leftWidthPx >= 0 时每次启动强制固定左侧栏宽度（像素），忽略保存的状态
    explicit SplitterRestorer(QSplitter* splitter_, int leftWidthPx = -1);
    void restore(const QByteArray& state, const QSize& windowSize);

private:
    QSplitter* splitter;
    int leftWidthPx;
};
