/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sidebarcontainer.h"
#include "src/widget/style.h"
#include <QEvent>
#include <QHBoxLayout>
#include <QMargins>
#include <QPointer>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QSplitter>
#include <QStyle>
#include <QVBoxLayout>

struct SidebarContainer::Priv
{
    QPointer<QWidget> host;
    QPointer<QSplitter> splitter;
    QPointer<NavRail> rail;
    QPointer<QPushButton> expand;
    QPointer<QWidget> panel, profileAvatar, avatarHead;
    QPointer<QBoxLayout> originalProfileLayout, avatarLayout;
    QMargins profileMargins;
    int profileIndex = 0;
    QSize profileAvatarBaseSize;
    bool avatarOnly = false;
    QPropertyAnimation* animation = nullptr;
    bool collapsed = false, notifiedCollapsed = false, applying = false, moving = false;
    int width = kRailWidth, panelWidth = kPanelWidth;
    qreal scale = 1;
};
SidebarContainer::SidebarContainer(QWidget* host, QSplitter* splitter, QObject* parent)
    : QObject(parent), d(std::make_unique<Priv>())
{
    d->host = host;
    d->splitter = splitter;
    d->scale = Style::uiScaleFactor();
    d->width = qRound(kRailWidth * d->scale);
    d->animation = new QPropertyAnimation(this, "sidebarWidth", this);
    d->animation->setDuration(kCollapseMs);
    d->animation->setEasingCurve(QEasingCurve::InOutCubic);
    connect(d->animation, &QPropertyAnimation::finished, this, &SidebarContainer::finishTransition);
    if (host) {
        host->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
        host->setMinimumWidth(d->width + qRound(kAvatarPanelWidth * d->scale));
        if (host->layout()) host->layout()->setSizeConstraint(QLayout::SetNoConstraint);
        host->installEventFilter(this);
        d->panel = host->findChild<QWidget*>("statusPanel");
        if (d->panel) {
            d->panel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
            d->panel->setMinimumWidth(qRound(kAvatarPanelWidth * d->scale));
            if (d->panel->layout()) d->panel->layout()->setSizeConstraint(QLayout::SetNoConstraint);
        }
    }
    if (splitter) {
        splitter->setCollapsible(0, false);
        if (splitter->count() > 1) splitter->setCollapsible(1, false);
        connect(splitter, &QSplitter::splitterMoved, this, [this](int, int) {
            if (d->moving || d->applying || !d->host) return;
            updatePanelWidth();
            emit panelWidthChanged(d->panelWidth);
        });
    }
}
SidebarContainer::~SidebarContainer() = default;
void SidebarContainer::setRail(NavRail* rail)
{
    if (d->rail) disconnect(d->rail, nullptr, this, nullptr);
    d->rail = rail;
    if (!rail) return;
    connect(rail, &NavRail::collapseToggled, this, [this](bool collapsed) { setCollapsed(collapsed); });
    // 展开入口靠近顶部头像，头像布局预留按钮空间，避免互相遮挡。
    if (!d->expand && d->host) {
        auto* panel = d->host->findChild<QWidget*>("statusPanel");
        if (panel) {
            auto* button = new QPushButton(panel);
            button->setProperty("qtoxManagedGeometryStyle", true);
            button->setObjectName("expandNavRail");
            button->setToolTip(tr("展开导航栏"));
            button->setAccessibleName(tr("展开导航栏"));
            button->setCursor(Qt::PointingHandCursor);
            button->hide();
            d->expand = button;
            panel->installEventFilter(this);
            positionExpandButton();
            connect(button, &QPushButton::clicked, this, [this] { setCollapsed(false); });
        }
    }
}
NavRail* SidebarContainer::rail() const { return d->rail; }
bool SidebarContainer::isCollapsed() const { return d->collapsed; }
int SidebarContainer::sidebarWidth() const { return d->width; }
int SidebarContainer::expandedWidth() const { return d->panelWidth + qRound(kRailWidth * d->scale); }
void SidebarContainer::setPanelWidth(int width)
{
    d->panelWidth = qMax(qRound(kAvatarPanelWidth * d->scale), width);
    updateAvatarMode();
}
bool SidebarContainer::isAvatarOnly() const { return d->avatarOnly; }
void SidebarContainer::setProfileAvatar(QWidget* avatar, QBoxLayout* originalLayout)
{
    if (!avatar || !originalLayout || !d->panel || d->avatarHead) return;
    d->profileAvatar = avatar;
    d->profileAvatarBaseSize = avatar->size();
    avatar->setFixedSize(d->profileAvatarBaseSize * d->scale);
    d->originalProfileLayout = originalLayout;
    d->profileMargins = originalLayout->contentsMargins();
    if (avatar->parentWidget()) avatar->parentWidget()->installEventFilter(this);
    avatar->installEventFilter(this);
    d->profileIndex = originalLayout->indexOf(avatar);
    d->avatarHead = new QWidget(d->panel);
    d->avatarHead->setObjectName(QStringLiteral("avatarOnlyProfileHead"));
    d->avatarHead->installEventFilter(this);
    d->avatarLayout = new QHBoxLayout(d->avatarHead);
    d->avatarLayout->setContentsMargins(0, 0, 0, 0);
    d->avatarHead->setFixedHeight(qRound(kAvatarPanelWidth * d->scale));
    if (auto* layout = qobject_cast<QVBoxLayout*>(d->panel->layout())) layout->insertWidget(0, d->avatarHead);
    d->avatarHead->hide();
    if (d->avatarOnly) {
        originalLayout->removeWidget(avatar);
        d->avatarLayout->addWidget(avatar, 0, Qt::AlignCenter);
        d->avatarHead->show();
        avatar->show();
    }
    positionExpandButton();
}
void SidebarContainer::updateAvatarMode()
{
    const bool enabled = d->avatarOnly ? d->panelWidth < qRound(144 * d->scale)
                                       : d->panelWidth <= qRound(112 * d->scale);
    if (enabled == d->avatarOnly) return;
    d->avatarOnly = enabled;
    if (d->host) {
        for (const auto* name : {"statusHead", "searchContactsContainer", "chatListTabsContainer"})
            if (auto* widget = d->host->findChild<QWidget*>(QString::fromLatin1(name))) widget->setVisible(!enabled);
    }
    if (d->avatarHead && d->profileAvatar && d->originalProfileLayout) {
        if (enabled) {
            d->originalProfileLayout->removeWidget(d->profileAvatar);
            d->avatarLayout->addWidget(d->profileAvatar, 0, Qt::AlignCenter);
        } else {
            d->avatarLayout->removeWidget(d->profileAvatar);
            d->originalProfileLayout->insertWidget(d->profileIndex, d->profileAvatar);
        }
        d->avatarHead->setVisible(enabled);
        d->profileAvatar->show();
    }
    emit avatarOnlyChanged(enabled);
    positionExpandButton();
}
void SidebarContainer::updatePanelWidth()
{
    if (!d->host) return;
    d->panelWidth = qMax(qRound(kAvatarPanelWidth * d->scale), d->host->width() - d->width);
    updateAvatarMode();
}
void SidebarContainer::setSidebarWidth(int width) { applyWidth(width); }
void SidebarContainer::toggleCollapsed() { setCollapsed(!d->collapsed); }
void SidebarContainer::setCollapsed(bool collapsed, bool immediate)
{
    if (!d->host || !d->splitter || !d->rail || (d->collapsed == collapsed && !immediate)) return;
    d->animation->stop();
    if (!d->moving && d->host->isVisible())
        updatePanelWidth();
    d->collapsed = collapsed;
    d->moving = true;
    d->host->show();
    d->rail->show();
    d->rail->setRailCollapsed(collapsed, immediate);
    if (d->expand) {
        positionExpandButton();
        d->expand->setVisible(collapsed);
        d->expand->raise();
    }
    const int target = collapsed ? 0 : qRound(kRailWidth * d->scale);
    if (immediate) { applyWidth(target); finishTransition(); return; }
    d->animation->setStartValue(d->width);
    d->animation->setEndValue(target);
    d->animation->start();
}
void SidebarContainer::applyWidth(int width)
{
    if (!d->host || !d->splitter || !d->rail || d->applying) return;
    d->applying = true;
    d->width = qMax(0, width);
    d->rail->setMinimumWidth(0);
    d->rail->setMaximumWidth(d->width);
    d->host->setMaximumWidth(QWIDGETSIZE_MAX);
    d->host->setMinimumWidth(d->width + qRound(kAvatarPanelWidth * d->scale));
    d->panelWidth = qMax(d->panelWidth, qRound(kAvatarPanelWidth * d->scale));
    const int total = d->panelWidth + d->width;
    d->splitter->setSizes({total, qMax(0, d->splitter->width() - total - d->splitter->handleWidth())});
    d->applying = false;
    updateAvatarMode();
}
void SidebarContainer::finishTransition()
{
    d->moving = false;
    if (d->rail) d->rail->setVisible(!d->collapsed);
    if (d->notifiedCollapsed != d->collapsed) {
        d->notifiedCollapsed = d->collapsed;
        emit collapsedChanged(d->collapsed);
    }
}
void SidebarContainer::applyTheme(Style& style, const Settings& settings)
{
    d->applying = true;
    if (d->rail) d->rail->applyTheme(style, settings);
    const qreal newScale = Style::uiScaleFactor();
    if (d->avatarOnly) d->panelWidth = qRound(d->panelWidth * newScale / d->scale);
    d->scale = newScale;
    if (d->panel) d->panel->setMinimumWidth(qRound(kAvatarPanelWidth * d->scale));
    if (d->avatarHead) d->avatarHead->setFixedHeight(qRound(kAvatarPanelWidth * d->scale));
    if (d->profileAvatar) d->profileAvatar->setFixedSize(d->profileAvatarBaseSize * d->scale);
    if (d->expand) {
        d->expand->setFixedSize(qRound(15 * d->scale), qRound(18 * d->scale));
        d->expand->clearMask();
        d->expand->setIcon(style.disclosureIcon(false, qRound(11 * d->scale), d->expand->devicePixelRatioF(), false, true));
        d->expand->setIconSize(QSize(qRound(11 * d->scale), qRound(11 * d->scale)));
        positionExpandButton();
        d->expand->setStyleSheet(QStringLiteral(
            "QPushButton, QPushButton:hover, QPushButton:pressed, QPushButton:focus {"
            " background: transparent; border: none; outline: none; padding: 0; margin: 0; }"));
    }
    d->applying = false;
    applyWidth(d->collapsed ? 0 : qRound(kRailWidth * d->scale));
    if (d->rail) d->rail->setVisible(!d->collapsed);
}
void SidebarContainer::positionExpandButton()
{
    if (!d->expand || !d->expand->parentWidget()) return;
    auto* panel = d->expand->parentWidget();
    const int gap = qRound(4 * d->scale);
    const int reserved = d->collapsed ? d->expand->width() + gap : 0;
    if (d->originalProfileLayout) {
        const auto margins = d->profileMargins;
        d->originalProfileLayout->setContentsMargins(margins.left() + reserved,
            margins.top(), margins.right(), margins.bottom());
    }
    if (d->avatarLayout) d->avatarLayout->setContentsMargins(reserved, 0, 0, 0);

    // 使用头像的实际布局坐标；窄侧栏和缩放后也保持同一行、间距明确。
    QRect anchor;
    if (d->profileAvatar) {
        anchor = QRect(d->profileAvatar->mapTo(panel, QPoint()), d->profileAvatar->size());
    } else if (auto* head = panel->findChild<QWidget*>(QStringLiteral("statusHead"))) {
        anchor = QRect(head->mapTo(panel, QPoint()), head->size());
    }
    const int x = anchor.isValid() ? anchor.left() - d->expand->width() - gap : 0;
    const int y = anchor.isValid() ? anchor.top() + (anchor.height() - d->expand->height()) / 2 : gap;
    d->expand->move(qBound(0, x, qMax(0, panel->width() - d->expand->width())),
                    qBound(0, y, qMax(0, panel->height() - d->expand->height())));
}
bool SidebarContainer::eventFilter(QObject* watched, QEvent* event)
{
    const bool avatarLayoutEvent = d->profileAvatar
        && (watched == d->profileAvatar || watched == d->profileAvatar->parentWidget()
            || watched == d->avatarHead);
    if (d->expand && (watched == d->expand->parentWidget() || avatarLayoutEvent)
        && (event->type() == QEvent::Resize || event->type() == QEvent::Move
            || event->type() == QEvent::Show || event->type() == QEvent::LayoutRequest))
        positionExpandButton();
    if (watched == d->host && event->type() == QEvent::Resize && d->host->isVisible() && !d->moving && !d->applying)
        updatePanelWidth();
    return QObject::eventFilter(watched, event);
}
