/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericsettings.h"

#include <memory>

class Core;
class Settings;
class Style;
class IMessageBoxManager;

namespace Ui {
class AdvancedSettings;
}

class AdvancedForm : public GenericForm
{
    Q_OBJECT
public:
    AdvancedForm(Settings& settings, Style& style, IMessageBoxManager& messageBoxManager,
                 Core* core = nullptr);
    ~AdvancedForm() override;
    QString getFormName() final
    {
        return tr("网络");
    }
    void reloadTheme() override;

signals:
    void relayListRequested();

private slots:
    void on_resetButton_clicked();
    // Connection
    void on_cbEnableIPv6_stateChanged();
    void on_cbEnableUDP_stateChanged();
    void on_cbEnableTCPRelay_stateChanged();
    void on_cbEnableLanDiscovery_stateChanged();
    void on_proxyAddr_editingFinished();
    void on_proxyPort_valueChanged(int port);
    void on_proxyType_currentIndexChanged(int index);
    // 用当前代理设置重建底层连接并立即重连
    void on_proxyApplyButton_clicked();
    void on_toxReloaded(bool success, const QString& message);
    // Relay
    void on_btnRelayList_clicked();

public slots:
    void updateRelayStatus(int type);

private:
    bool validateProxyAddr();
    void retranslateUi();

private:
    std::unique_ptr<Ui::AdvancedSettings> bodyUI;
    Settings& settings;
    IMessageBoxManager& messageBoxManager;
    Style& style;
    Core* core = nullptr;
};
