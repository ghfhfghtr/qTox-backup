/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "navrailcontroller.h"
#include "navrail.h"
#include "navrailactions.h"
#include "navrailbutton.h"
#include <QPointer>
struct NavRailController::Priv { QPointer<NavRail> rail; QString active; bool update = false; };
NavRailController::NavRailController(NavRail* rail, QObject* parent)
    : QObject(parent), d(std::make_unique<Priv>())
{
    d->rail = rail;
    if (!rail) return;
    for (const auto& definition : NavRailActions::standardActions()) {
        auto* button = new NavRailButton(rail);
        button->setActionId(definition.id);
        rail->addButton(button, definition.pinnedBottom ? NavRail::Anchor::Bottom : NavRail::Anchor::Top);
    }
    retranslateUi();
    connect(rail, &NavRail::buttonClicked, this, [this](const QString& id) {
        const bool alreadyActive = id == d->active;
        // 勾选态由实际打开的页面决定，点击本身不擅自改变业务状态。
        setActiveAction(d->active);
        if (alreadyActive) return;
        if (id == NavRailActions::AddFriend) emit addFriendRequested();
        else if (id == NavRailActions::Conference) emit conferenceRequested();
        else if (id == NavRailActions::Transfer) emit transferRequested();
        else if (id == NavRailActions::Cabinet) emit cabinetRequested();
        else if (id == NavRailActions::Settings) emit settingsRequested();
    });
}
NavRailController::~NavRailController() = default;
void NavRailController::setActiveAction(const QString& id)
{
    d->active = id;
    if (d->rail)
        for (const auto& definition : NavRailActions::standardActions())
            d->rail->setButtonChecked(definition.id, definition.id == id);
}
QString NavRailController::activeAction() const { return d->active; }
void NavRailController::setSettingsUpdateAvailable(bool available)
{
    const bool changed = d->update != available;
    d->update = available;
    if (d->rail) if (auto* b = d->rail->buttonById(NavRailActions::Settings)) b->setUpdateAvailable(available);
    if (changed) emit settingsUpdateAvailableChanged(available);
}
bool NavRailController::settingsUpdateAvailable() const { return d->update; }
void NavRailController::setTransferBadgeCount(int count)
{
    if (d->rail) if (auto* b = d->rail->buttonById(NavRailActions::Transfer)) b->setBadgeCount(count);
}
void NavRailController::setAddFriendEnabled(bool enabled)
{
    if (d->rail) if (auto* b = d->rail->buttonById(NavRailActions::AddFriend)) b->setEnabled(enabled);
}
void NavRailController::retranslateUi()
{
    if (!d->rail) return;
    for (const auto& definition : NavRailActions::standardActions()) {
        if (auto* button = d->rail->buttonById(definition.id)) {
            button->setToolTip(definition.tooltip);
            button->setAccessibleName(definition.accessibleName);
        }
    }
}
