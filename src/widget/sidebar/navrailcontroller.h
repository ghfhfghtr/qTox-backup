/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QObject>
#include <memory>
class NavRail;
class NavRailController final : public QObject
{
    Q_OBJECT
public:
    explicit NavRailController(NavRail* rail, QObject* parent = nullptr);
    ~NavRailController() override;
    void setActiveAction(const QString& id);
    QString activeAction() const;
    void setSettingsUpdateAvailable(bool available);
    bool settingsUpdateAvailable() const;
    void setTransferBadgeCount(int count);
    void setAddFriendEnabled(bool enabled);
    void retranslateUi();
signals:
    void settingsUpdateAvailableChanged(bool available);
    void addFriendRequested();
    void conferenceRequested();
    void transferRequested();
    void cabinetRequested();
    void settingsRequested();
private:
    struct Priv;
    std::unique_ptr<Priv> d;
};
