/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "navrail.h"
#include "navrailbutton.h"
#include "src/widget/style.h"
#include <QVBoxLayout>
#include <QHash>
#include <QScrollArea>
#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>

struct NavRail::Priv
{
    QVBoxLayout* layout = nullptr;
    QVBoxLayout* top = nullptr;
    QVBoxLayout* bottom = nullptr;
    NavRailButton* toggle = nullptr;
    QList<NavRailButton*> buttons;
    bool collapsed = false;
    QGraphicsOpacityEffect* opacity = nullptr;
    QPropertyAnimation* fade = nullptr;
};
NavRail::NavRail(QWidget* parent) : QFrame(parent), d(std::make_unique<Priv>())
{
    setObjectName(QStringLiteral("navRail"));
    setAttribute(Qt::WA_StyledBackground);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    d->layout = new QVBoxLayout(this);
    d->layout->setSizeConstraint(QLayout::SetNoConstraint);
    d->layout->setContentsMargins(4, 8, 4, 8);
    d->layout->setSpacing(4);
    d->toggle = new NavRailButton(this);
    d->toggle->setActionId(QStringLiteral("toggle"));
    d->toggle->setCheckable(false);
    d->toggle->setToolTip(tr("折叠侧栏（Ctrl+\\）"));
    d->toggle->setAccessibleName(tr("折叠侧栏"));
    d->layout->addWidget(d->toggle, 0, Qt::AlignHCenter);
    connect(d->toggle, &QPushButton::clicked, this, [this] { emit collapseToggled(!d->collapsed); });
    auto separator = [this] {
        auto* line = new QFrame(this);
        line->setObjectName(QStringLiteral("navRailSeparator"));
        d->layout->addWidget(line);
    };
    separator();
    // 小窗口或大倍率时只滚动功能区，设置按钮始终吸底，不撑大主窗口。
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("navRailScroll"));
    scroll->setProperty("qtoxFixedScrollPolicies", true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setMinimumSize(0, 0);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* top = new QWidget(scroll);
    d->top = new QVBoxLayout(top);
    d->top->setContentsMargins(0, 0, 0, 0);
    d->top->setSpacing(4);
    d->top->setAlignment(Qt::AlignTop);
    scroll->setWidget(top);
    d->layout->addWidget(scroll, 1);
    separator();
    d->bottom = new QVBoxLayout;
    d->bottom->setContentsMargins(0, 0, 0, 0);
    d->bottom->setSpacing(4);
    d->layout->addLayout(d->bottom);
    setFixedWidth(qRound(kRailWidth * Style::uiScaleFactor()));
}
NavRail::~NavRail() = default;
void NavRail::addButton(NavRailButton* button, Anchor anchor)
{
    if (!button || buttonById(button->actionId())) return;
    d->buttons.append(button);
    (anchor == Anchor::Bottom ? d->bottom : d->top)->addWidget(button, 0, Qt::AlignHCenter);
    connect(button, &QPushButton::clicked, this, [this, button] { emit buttonClicked(button->actionId()); });
}
NavRailButton* NavRail::buttonById(const QString& id) const
{
    for (auto* button : d->buttons) if (button->actionId() == id) return button;
    return nullptr;
}
void NavRail::setButtonChecked(const QString& id, bool checked)
{
    if (auto* button = buttonById(id)) button->setChecked(checked);
}
bool NavRail::isButtonChecked(const QString& id) const
{
    const auto* button = buttonById(id);
    return button && button->isChecked();
}
void NavRail::setRailCollapsed(bool collapsed, bool immediate)
{
    if (d->collapsed == collapsed && !d->opacity) return;
    d->collapsed = collapsed;
    if (!d->opacity) {
        d->opacity = new QGraphicsOpacityEffect(this);
        d->opacity->setOpacity(1);
        setGraphicsEffect(d->opacity); // Qt 唯一持有特效，不手动重复释放。
        d->fade = new QPropertyAnimation(d->opacity, "opacity", this);
        d->fade->setDuration(160);
        connect(d->fade, &QPropertyAnimation::finished, this, [this] {
            if (!d->collapsed) d->opacity->setEnabled(false);
        });
    }
    d->fade->stop();
    const qreal target = collapsed ? 0 : 1;
    if (immediate || !isVisible()) {
        d->opacity->setOpacity(target);
        d->opacity->setEnabled(collapsed);
    } else {
        d->opacity->setEnabled(true);
        d->fade->setStartValue(d->opacity->opacity());
        d->fade->setEndValue(target);
        d->fade->start();
    }
}
void NavRail::setToggleVisible(bool visible) { d->toggle->setVisible(visible); }
NavRailButton* NavRail::toggleButton() const { return d->toggle; }
void NavRail::applyTheme(Style& style, const Settings& settings)
{
    Q_UNUSED(settings)
    // 默认主题的侧栏也是深底，图标明暗须按实际底色选择，不能只看主题名称。
    const bool darkRail = !Style::isLightColor(style.getColor(Style::ColorPalette::ThemeDark));
    setStyleSheet(style.getStylesheet(QStringLiteral("navRail/navRail.qss"), darkRail ? 1 : 0));
    const qreal scale = Style::uiScaleFactor();
    setFixedWidth(qRound(kRailWidth * scale));
    d->layout->setContentsMargins(qRound(4 * scale), qRound(8 * scale), qRound(4 * scale), qRound(8 * scale));
    for (auto* layout : {d->layout, d->top, d->bottom}) layout->setSpacing(qRound(4 * scale));
    const QHash<QString,QString> resources{{"toggle","nav_collapse"},{"addFriend","nav_add_friend"},
        {"conference","nav_group"},{"transfer","nav_transfer"},{"cabinet","nav_cabinet"},{"settings","nav_settings"}};
    for (auto* button : findChildren<NavRailButton*>()) {
        button->applyScale();
        button->setIndicatorColor(style.expandHandleColor());
        const auto stem=resources.value(button->actionId());
        if(stem.isEmpty())continue;
        for(bool hover:{false,true}){
            const auto name=QStringLiteral("navRail/icons/")+stem+(hover?QStringLiteral("_hover.svg"):QStringLiteral("_normal.svg"));
            if(!button->setIconSource(style.getImagePath(name,settings),hover))
                button->setIconSource(QStringLiteral(":/themes/")+(darkRail?QStringLiteral("dark/"):QStringLiteral("default/"))+name,hover);
        }
    }
}
