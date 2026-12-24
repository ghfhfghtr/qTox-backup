#include "src/persistence/errorlogpath.h"
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "contentlayout.h"

#include "style.h"
#include "src/widget/tool/edgealignedseparator.h"

#include "src/persistence/settings.h"

#include <QFrame>
#include <QStyle>
#include <QStyleFactory>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#endif

ContentLayout::ContentLayout(Settings& settings_, Style& style_)
    : settings{settings_}
    , style{style_}
{
    init();
}

ContentLayout::ContentLayout(Settings& settings_, Style& style_, QWidget* parent)
    : QVBoxLayout(parent)
    , settings{settings_}
    , style{style_}
{
    init();
    applyThemePalette(parent);
}

ContentLayout::~ContentLayout()
{
    clear();

    mainHead->deleteLater();
    mainContent->deleteLater();
}

void ContentLayout::reloadTheme()
{
#ifndef Q_OS_MAC
    mainHead->setStyleSheet(style.getStylesheet("settings/mainHead.qss", settings));
    mainContent->setStyleSheet(style.getStylesheet("window/general.qss", settings));
#endif
    if (mainContent && mainContent->parentWidget())
        applyThemePalette(mainContent->parentWidget());
}

void ContentLayout::applyThemePalette(QWidget* w)
{
    if (!w) return;
    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor text = style.getColor(Style::ColorPalette::MainText);
    const bool light = Style::isLightColor(bg);
    const QColor disabled = light ? QColor(160, 160, 160) : QColor(100, 100, 100);
    const QColor placeholder = light ? QColor(150, 150, 150) : QColor(120, 120, 120);
    // tooltip 从主题色推导，不再硬编码
    const QColor tooltipBg = light ? bg.darker(110) : bg.lighter(130);
    const QColor tooltipText = light ? QColor(30, 30, 30) : QColor(230, 230, 230);

    QPalette palette = w->palette();
    palette.setBrush(QPalette::WindowText, text);
    palette.setBrush(QPalette::Button, bg);
    palette.setBrush(QPalette::Light, bg.lighter(120));
    palette.setBrush(QPalette::Midlight, bg.lighter(110));
    palette.setBrush(QPalette::Dark, bg.darker(130));
    palette.setBrush(QPalette::Mid, bg.darker(115));
    palette.setBrush(QPalette::Text, text);
    palette.setBrush(QPalette::BrightText, QColor(255, 255, 255));
    palette.setBrush(QPalette::ButtonText, text);
    palette.setBrush(QPalette::Base, bg);
    palette.setBrush(QPalette::Window, bg);
    palette.setBrush(QPalette::Shadow, light ? QColor(0, 0, 0) : QColor(0, 0, 0));
    palette.setBrush(QPalette::AlternateBase, Style::themedInputBackground(bg));
    palette.setBrush(QPalette::ToolTipBase, tooltipBg);
    palette.setBrush(QPalette::ToolTipText, tooltipText);
    palette.setBrush(QPalette::PlaceholderText, placeholder);

    palette.setBrush(QPalette::Disabled, QPalette::WindowText, disabled);
    palette.setBrush(QPalette::Disabled, QPalette::Text, disabled);
    palette.setBrush(QPalette::Disabled, QPalette::ButtonText, disabled);

    w->setPalette(palette);
}

void ContentLayout::clear() const
{
    QLayoutItem* item;
    while ((item = mainHead->layout()->takeAt(0)) != nullptr) {
        item->widget()->hide();
        item->widget()->setParent(nullptr);
        delete item;
    }

    while ((item = mainContent->layout()->takeAt(0)) != nullptr) {
        item->widget()->hide();
        item->widget()->setParent(nullptr);
        delete item;
    }
}

namespace {
#define CRASH_LOG_CL(msg) qtoxDiagnosticTrace("layout", "%s", msg)
} // namespace

void ContentLayout::init()
{
    CRASH_LOG_CL("init START");
    setContentsMargins(0, 0, 0, 0);
    setSpacing(0);

    mainHead = new QWidget();
    mainHead->setLayout(new QVBoxLayout);
    mainHead->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
    mainHead->layout()->setContentsMargins(0, 0, 0, 0);
    mainHead->layout()->setSpacing(0);
    mainHead->setMouseTracking(true);
    CRASH_LOG_CL("mainHead done");

    EdgeAlignedSeparator::apply(&mainHLine, style);

    mainContent = new QWidget();
    auto* mainContentLayout = new QVBoxLayout;
    QMargins m = mainContentLayout->contentsMargins();
    m.setLeft(0);
    m.setTop(0);
    m.setRight(0);
    mainContentLayout->setContentsMargins(m);
    mainContent->setLayout(mainContentLayout);
    // 必须用 Expanding 而不是 MinimumExpanding：后者把 sizeHint 当硬下限，
    // 里面的页面（如个人档案页的分组卡片）一旦算出比窗口更宽的 sizeHint，
    // 就会保持原宽不缩，窗口缩小后卡片被边缘盖住。
    // Expanding 允许控件缩到比 sizeHint 更小，配合页面内部的布局收缩。
    mainContent->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    CRASH_LOG_CL("mainContent done");

    if (QStyleFactory::keys().contains(settings.getStyle()) && settings.getStyle() != "None") {
        QStyle* qstyle = QStyleFactory::create(settings.getStyle());
        // Can't take ownership, because it gets used beyond the scope of this layout.
        // TODO(iphydf): Find out why.
        // qstyle->setParent(this);
        mainHead->setStyle(qstyle);
        mainContent->setStyle(qstyle);
    }

    connect(&style, &Style::themeReload, this, &ContentLayout::reloadTheme);

    reloadTheme();
    CRASH_LOG_CL("reloadTheme done");

    mainHLineLayout.setContentsMargins(0, 0, 0, 0);
    mainHLineLayout.setSpacing(0);
    mainHLineLayout.addWidget(&mainHLine);

    addWidget(mainHead);
    addLayout(&mainHLineLayout);
    addWidget(mainContent);
    CRASH_LOG_CL("init END");
}
