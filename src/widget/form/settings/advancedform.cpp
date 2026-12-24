/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "advancedform.h"

#include "ui_advancedsettings.h"

#include "src/core/core.h"
#include "src/net/toxuri.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/widget/form/settingswidget.h"
#include "src/widget/style.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/tool/recursivesignalblocker.h"
#include "src/widget/translator.h"
#include "util/network.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QHostInfo>
#include <QLabel>
#include <QMessageBox>
#include <QMetaObject>
#include <QProcess>
#include <QPushButton>

/**
 * @class AdvancedForm
 *
 * 高级设置页：集中放置各项连接相关设置，并提供"重置设置"按钮。
 * 便携模式勾选框与调试分组已按需求移除。
 */

AdvancedForm::AdvancedForm(Settings& settings_, Style& style, IMessageBoxManager& messageBoxManager_,
                           Core* core_)
    : GenericForm(QPixmap(":/img/settings/general.png"), style)
    , bodyUI(std::make_unique<Ui::AdvancedSettings>())
    , settings{settings_}
    , messageBoxManager{messageBoxManager_}
    , style{style}
    , core{core_}
{
    bodyUI->setupUi(this);
#ifdef Q_OS_ANDROID
    for (auto* control : {static_cast<QWidget*>(bodyUI->proxyTypeLabel), static_cast<QWidget*>(bodyUI->proxyType),
                          static_cast<QWidget*>(bodyUI->proxyAddrLabel), static_cast<QWidget*>(bodyUI->proxyAddr),
                          static_cast<QWidget*>(bodyUI->proxyPortLabel), static_cast<QWidget*>(bodyUI->proxyPort),
                          static_cast<QWidget*>(bodyUI->proxyApplyButton)}) bodyUI->proxyLayout->removeWidget(control);
    bodyUI->proxyLayout->addWidget(bodyUI->proxyTypeLabel, 0, 0, 1, 4);
    bodyUI->proxyLayout->addWidget(bodyUI->proxyType, 1, 0, 1, 4);
    bodyUI->proxyLayout->addWidget(bodyUI->proxyAddrLabel, 2, 0, 1, 4);
    bodyUI->proxyLayout->addWidget(bodyUI->proxyAddr, 3, 0, 1, 4);
    bodyUI->proxyLayout->addWidget(bodyUI->proxyPortLabel, 4, 0, 1, 4);
    bodyUI->proxyLayout->addWidget(bodyUI->proxyPort, 5, 0, 1, 4);
    bodyUI->proxyLayout->addWidget(bodyUI->proxyApplyButton, 6, 0, 1, 4);
    for(auto* control:{static_cast<QWidget*>(bodyUI->proxyAddr),static_cast<QWidget*>(bodyUI->proxyPort),static_cast<QWidget*>(bodyUI->proxyType)}) {
        control->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        control->setFixedHeight(48);control->setProperty("qtoxManagedGeometryStyle",true);
    }
#endif

    // block all child signals during initialization
    const RecursiveSignalBlocker signalBlocker(this);

    bodyUI->resetButton->setCursor(Qt::PointingHandCursor);
    bodyUI->resetButton->setFixedHeight(32);
    bodyUI->proxyApplyButton->setCursor(Qt::PointingHandCursor);
    bodyUI->proxyApplyButton->setFixedHeight(32);

    bodyUI->cbEnableIPv6->setChecked(settings.getEnableIPv6());
    bodyUI->proxyAddr->setText(settings.getProxyAddr());
    const quint16 port = settings.getProxyPort();
    if (port > 0) {
        bodyUI->proxyPort->setValue(port);
    }
    validateProxyAddr();

    const int index = static_cast<int>(settings.getProxyType());
    bodyUI->proxyType->setCurrentIndex(index);
    on_proxyType_currentIndexChanged(index);
    const bool udpEnabled =
        !settings.getForceTCP() && (settings.getProxyType() == Settings::ProxyType::ptNone);
    bodyUI->cbEnableUDP->setChecked(udpEnabled);
    bodyUI->cbEnableLanDiscovery->setChecked(settings.getEnableLanDiscovery() && udpEnabled);
    bodyUI->cbEnableLanDiscovery->setEnabled(udpEnabled);
    bodyUI->cbEnableTCPRelay->setChecked(settings.getEnableTCPRelay());

    eventsInit();

    // 核心重建完成后回报结果（跨线程，队列连接）
    if (core != nullptr) {
        connect(core, &Core::toxReloaded, this, &AdvancedForm::on_toxReloaded);
    }

    retranslateUi();
    Translator::registerHandler([this] { retranslateUi(); }, this);
    updateRelayStatus(0);
    reloadTheme();
}

AdvancedForm::~AdvancedForm()
{
    Translator::unregister(this);
}

void AdvancedForm::reloadTheme()
{
    applySpinBoxTheming(style);

    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor text = Style::isLightColor(bg) ? QColor(30, 30, 30) : QColor(240, 240, 240);
    const QColor fill = Style::themedInputBackground(bg);
    const QColor border = Style::themedBorder(bg);
    const QColor action = style.getColor(Style::ColorPalette::Action);
    const QString pill =
        QStringLiteral("QPushButton { background-color: %1; color: %2;"
                       " border: 1px solid %3; border-radius: 6px; padding: 0 12px;"
                       " min-height: 22px; }"
                       "QPushButton:hover { border: 2px solid %4; }")
            .arg(fill.name(), text.name(), border.name(), action.name());
    bodyUI->resetButton->setStyleSheet(pill);
    bodyUI->btnRelayList->setStyleSheet(pill);
    bodyUI->proxyApplyButton->setStyleSheet(pill);

    // 圆点外观在 reloadTheme 后刷新为当前状态色
    const bool relayEnabled = bodyUI->cbEnableTCPRelay->isChecked();
    const QColor dotColor = relayEnabled ? QColor(0, 200, 0) : Qt::red;
    bodyUI->relayStatusDot->setStyleSheet(QStringLiteral(
        "QLabel { background-color: %1; border-radius: 7px; }").arg(dotColor.name()));
}

void AdvancedForm::on_resetButton_clicked()
{
    const QString title = tr("恢复默认设置");
    const bool result =
        messageBoxManager.askQuestion(title,
                                      tr("所有设置将恢复为默认值。您确定吗？"),
                                      tr("是"), tr("否"));

    if (!result)
        return;

    settings.resetToDefault();

    // resetToDefault() 只删除磁盘上的设置文件；这里把高级页各控件立即复位为
    // 默认值（各 stateChanged 槽会把改动写回内存并触发保存），保证 UI 立即可见，
    // 重启后再从干净的默认文件加载，与提示“重启后生效”保持一致。
    const struct { QCheckBox* box; bool value; } switches[] = {
        {bodyUI->cbEnableIPv6, true},
        {bodyUI->cbEnableUDP, true},
        {bodyUI->cbEnableLanDiscovery, true},
        {bodyUI->cbEnableTCPRelay, false},
    };
    for (const auto& entry : switches) {
        if (entry.box->isChecked() != entry.value) {
            entry.box->setChecked(entry.value);
        }
    }
    // 代理类型先回到“无”，随后的槽会复位 UDP/代理控件可用性
    bodyUI->proxyType->setCurrentIndex(static_cast<int>(ICoreSettings::ProxyType::ptNone));
    if (!bodyUI->proxyAddr->text().isEmpty()) {
        bodyUI->proxyAddr->clear();
    }
    if (bodyUI->proxyPort->value() != 0) {
        bodyUI->proxyPort->setValue(0);
    }

    messageBoxManager.showInfo(title, tr("更改将在重启后生效"));
}

void AdvancedForm::on_cbEnableIPv6_stateChanged()
{
    settings.setEnableIPv6(bodyUI->cbEnableIPv6->isChecked());
    // IPv6设置变化后仍需重新验证代理地址。
    validateProxyAddr();
}

void AdvancedForm::on_cbEnableUDP_stateChanged()
{
    const bool enableUdp = bodyUI->cbEnableUDP->isChecked();
    settings.setForceTCP(!enableUdp);
    const bool enableLanDiscovery = settings.getEnableLanDiscovery();
    bodyUI->cbEnableLanDiscovery->setEnabled(enableUdp);
    bodyUI->cbEnableLanDiscovery->setChecked(enableUdp && enableLanDiscovery);
}

void AdvancedForm::on_cbEnableTCPRelay_stateChanged()
{
    settings.setEnableTCPRelay(bodyUI->cbEnableTCPRelay->isChecked());
    updateRelayStatus(2);
}

void AdvancedForm::on_btnRelayList_clicked()
{
    emit relayListRequested();
}

void AdvancedForm::updateRelayStatus(int type)
{
    Q_UNUSED(type);
    const QColor dotColor = bodyUI->cbEnableTCPRelay->isChecked()
        ? QColor(0, 200, 0) : Qt::red;
    bodyUI->relayStatusDot->setStyleSheet(QStringLiteral(
        "QLabel { background-color: %1; border-radius: 7px; }").arg(dotColor.name()));
    const QString text = bodyUI->cbEnableTCPRelay->isChecked()
        ? tr("启用 TCP 中继：连接时会自动使用中继节点")
        : tr("未启用：仅使用 UDP 点对点连接");
    bodyUI->relayStatusText->setText(text);
}

void AdvancedForm::on_cbEnableLanDiscovery_stateChanged()
{
    settings.setEnableLanDiscovery(bodyUI->cbEnableLanDiscovery->isChecked());
}

void AdvancedForm::on_proxyAddr_editingFinished()
{
    const QString& addr = bodyUI->proxyAddr->text();
    if (validateProxyAddr()) {
        settings.setProxyAddr(addr);
    }
}

void AdvancedForm::on_proxyPort_valueChanged(int port)
{
    settings.setProxyPort(std::clamp(port, 1, 65535));
}

void AdvancedForm::on_proxyType_currentIndexChanged(int index)
{
    const auto proxytype = static_cast<Settings::ProxyType>(index);
    const bool proxyEnabled = proxytype != Settings::ProxyType::ptNone;

    bodyUI->proxyAddr->setEnabled(proxyEnabled);
    bodyUI->proxyPort->setEnabled(proxyEnabled);
    // enabling UDP and proxy can be a privacy issue
    bodyUI->cbEnableUDP->setEnabled(!proxyEnabled);
    bodyUI->cbEnableUDP->setChecked(!proxyEnabled);

    settings.setProxyType(proxytype);
}

bool AdvancedForm::validateProxyAddr()
{
    const QString addr = bodyUI->proxyAddr->text();
    if (!addr.isEmpty()) {
        // 界面仅检查地址格式，解析和连接交给核心线程，避免 DNS 超时冻结设置页。
        if (!NetworkUtil::isValidProxyAddress(addr)) {
            messageBoxManager.showError(tr("无效的代理地址"),
                                        tr("请输入代理设置的有效 IP 地址或主机名。"));
            return false;
        }
    }

    return true;
}

/**
 * @brief 用当前代理设置重建底层连接并立即重连
 * @note 代理只在创建底层实例时写入，保存设置本身不会让连接方式变化，
 *       所以这里让核心用新参数重建实例并重新引导网络。
 */
void AdvancedForm::on_proxyApplyButton_clicked()
{
    const auto proxyType = static_cast<Settings::ProxyType>(bodyUI->proxyType->currentIndex());
    const QString addr = bodyUI->proxyAddr->text().trimmed();

    if (proxyType != Settings::ProxyType::ptNone) {
        if (addr.isEmpty()) {
            messageBoxManager.showError(tr("无效的代理地址"), tr("请输入代理服务器的地址。"));
            return;
        }
        if (!validateProxyAddr()) {
            return;
        }
        if (bodyUI->proxyPort->value() <= 0) {
            messageBoxManager.showError(tr("无效的代理端口"), tr("请输入代理服务器的端口。"));
            return;
        }
    }

    // 把界面上的当前值写回设置
    settings.setProxyType(proxyType);
    settings.setProxyAddr(addr);
    settings.setProxyPort(std::clamp(bodyUI->proxyPort->value(), 1, 65535));

    if (core == nullptr) {
        messageBoxManager.showError(tr("无法应用设置"), tr("核心尚未就绪，请稍后重试。"));
        return;
    }

    bodyUI->proxyApplyButton->setEnabled(false);
    bodyUI->proxyApplyButton->setText(tr("正在应用…"));

    // 重建底层实例必须在核心线程执行
    QMetaObject::invokeMethod(core, &Core::reloadToxInstance, Qt::QueuedConnection);
}

/**
 * @brief 核心重建结束后的回调
 * @param success 是否成功
 * @param message 结果说明
 */
void AdvancedForm::on_toxReloaded(bool success, const QString& message)
{
    bodyUI->proxyApplyButton->setEnabled(true);
    bodyUI->proxyApplyButton->setText(tr("保存并立即生效"));

    if (success) {
        messageBoxManager.showInfo(tr("设置已生效"), message);
    } else {
        messageBoxManager.showError(tr("应用失败"), message);
    }
}

/**
 * @brief Retranslate all elements in the form.
 */
void AdvancedForm::retranslateUi()
{
    const int proxyType = bodyUI->proxyType->currentIndex();
    bodyUI->retranslateUi(this);
    bodyUI->proxyType->setCurrentIndex(proxyType);
}
