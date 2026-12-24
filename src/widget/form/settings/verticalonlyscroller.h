/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QScrollArea>
#include <QTabWidget>

class QResizeEvent;
class QShowEvent;

class VerticalOnlyScroller : public QScrollArea
{
    Q_OBJECT
public:
    explicit VerticalOnlyScroller(QWidget* parent = nullptr);
    QRect contentColumn(QWidget* relativeTo);

protected:
    void resizeEvent(QResizeEvent* event) final;
    void showEvent(QShowEvent* event) final;

private:
    /// 外层右留白清零后，为内容布局补回右侧留白，使卡片不贴住滚动条
    void reserveContentRightPadding();
};

// 设置页的标签栏和所有页面共用同一内容列。
class SettingsTabWidget final : public QTabWidget
{
public:
    explicit SettingsTabWidget(QWidget* parent = nullptr);
protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    void alignTabs();
    bool aligning = false;
};
