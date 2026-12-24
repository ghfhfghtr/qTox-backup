/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2017-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/widget/splitterrestorer.h"

#include <QtGlobal>

#include <QSplitter>

/**
 * @class SplitterRestorer
 * @brief Restore splitter from saved state and reset to default
 */

namespace {
/**
 * @brief The width of the default splitter handles.
 * By default, this property contains a value that depends on the user's
 * platform and style preferences.
 */
int defaultWidth = 0;

/**
 * @brief Width of left splitter size in percents.
 */
const int leftWidthPercent = 30;
} // namespace

SplitterRestorer::SplitterRestorer(QSplitter* splitter_, int leftWidthPx_)
    : splitter{splitter_}
    , leftWidthPx{leftWidthPx_}
{
    if (defaultWidth == 0) {
        defaultWidth = QSplitter().handleWidth();
    }
}

/**
 * @brief Restore splitter from state. And reset in case of error.
 * Set the splitter to a reasonable width by default and on first start
 * @param state State saved by QSplitter::saveState()
 * @param windowSize Widnow size (used to calculate splitter size)
 */
void SplitterRestorer::restore(const QByteArray& state, const QSize& windowSize)
{
    if (splitter->count() != 2) {
        return;
    }

    // 【自定义修改】固定宽度模式：每次启动强制应用左侧栏固定宽度，不再恢复/保存的过宽状态
    if (leftWidthPx >= 0) {
        splitter->setOrientation(Qt::Horizontal);
        splitter->setHandleWidth(defaultWidth);
        const int rightWidth = qMax(0, splitter->width() - leftWidthPx);
        splitter->setSizes({leftWidthPx, rightWidth});
        return;
    }

    const bool brokenSplitter = !splitter->restoreState(state)
                                || splitter->orientation() != Qt::Horizontal
                                || splitter->handleWidth() > defaultWidth;

    if (brokenSplitter) {
        splitter->setOrientation(Qt::Horizontal);
        splitter->setHandleWidth(defaultWidth);
        splitter->resize(windowSize);
        QList<int> sizes = splitter->sizes();
        sizes[0] = splitter->width() * leftWidthPercent / 100;
        sizes[1] = splitter->width() - sizes[0];
        splitter->setSizes(sizes);
    }
}
