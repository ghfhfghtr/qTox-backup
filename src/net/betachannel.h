/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QObject>
#include <QNetworkAccessManager>
#include <QUrl>
class Settings;
class BetaChannel final : public QObject
{
    Q_OBJECT
public:
    explicit BetaChannel(const Settings& settings, QObject* parent = nullptr);
    ~BetaChannel() override;
    bool enabled() const { return !token.isEmpty(); }
    bool busy() const { return pending; }
    QString campaignName() const { return campaign; }
    void join(const QString& code);
    void leave();
    void fetchManifest();
    void cancelPending();
signals:
    void busyChanged();
    void stateChanged();
    void joined();
    void error(const QString& message);
    void manifestReady(const QByteArray& envelope);
    void unavailable();
private:
    friend class TestBetaChannel;
    void discover(const QString& action, const QString& code = {});
    void request(const QString& action, const QString& code = {});
    bool save();
    const Settings& settings;
    QNetworkAccessManager network;
    QString preferencesPath, token, device, campaign;
    QUrl service;
    bool pending = false;
};
