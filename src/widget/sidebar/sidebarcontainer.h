/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QObject>
#include <memory>
#include "navrail.h"
class QWidget;
class QSplitter;
class Style;
class Settings;
class QBoxLayout;

// 只控制 .ui 容器，不重新创建、搬动或销毁聊天列表和状态面板。
class SidebarContainer final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int sidebarWidth READ sidebarWidth WRITE setSidebarWidth)
public:
    static constexpr int kPanelWidth = 260;
    static constexpr int kAvatarPanelWidth = 64;
    static constexpr int kRailWidth = NavRail::kRailWidth;
    static constexpr int kTotalWidth = kPanelWidth + kRailWidth;
    static constexpr int kCollapseMs = 240;
    static constexpr int kHotZonePx = 6;
    SidebarContainer(QWidget* host, QSplitter* splitter, QObject* parent = nullptr);
    ~SidebarContainer() override;
    void setRail(NavRail* rail);
    NavRail* rail() const;
    bool isCollapsed() const;
    void setCollapsed(bool collapsed, bool immediate = false);
    void toggleCollapsed();
    void applyTheme(Style& style, const Settings& settings);
    int sidebarWidth() const;
    void setSidebarWidth(int width);
    int expandedWidth() const;
    void setPanelWidth(int width);
    void setProfileAvatar(QWidget* avatar, QBoxLayout* originalLayout);
    bool isAvatarOnly() const;
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
signals:
    void collapsedChanged(bool collapsed);
    void panelWidthChanged(int width);
    void avatarOnlyChanged(bool enabled);
private:
    void applyWidth(int width);
    void finishTransition();
    void positionExpandButton();
    void updateAvatarMode();
    void updatePanelWidth();
    struct Priv;
    std::unique_ptr<Priv> d;
};
