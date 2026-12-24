/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "groupcreatedialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobilescroll.h"
#include <QGuiApplication>
#include <QScreen>
#endif

namespace Group {

bool NewGroupDialog::run(QWidget* parent, CreateOptions& options)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QObject::tr("创建新群聊"));

#ifdef Q_OS_ANDROID
    auto* rootLayout = new QVBoxLayout(&dlg);
    auto* scroll = new QScrollArea(&dlg);
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    scroll->setWidget(content);
    scroll->setFrameShape(QFrame::NoFrame);
    rootLayout->addWidget(scroll);
    MobileScroll::adapt(scroll);
#else
    auto* layout = new QVBoxLayout(&dlg);
#endif

    auto* nameEdit = new QLineEdit(QObject::tr("新建群聊"), &dlg);
    nameEdit->setObjectName(QStringLiteral("groupName"));
    nameEdit->setPlaceholderText(QObject::tr("请输入群组名称"));

    // 隐私类型：公开 / 私密
    auto* privacyBox = new QComboBox(&dlg);
    privacyBox->addItem(QObject::tr("公开（任何拿到群 ID 的人都能加入）"),
                        static_cast<int>(Privacy::Public));
    privacyBox->addItem(QObject::tr("私密（只能由群成员邀请加入）"),
                        static_cast<int>(Privacy::Private));
    privacyBox->setCurrentIndex(1); // 默认私密，更安全

    // 群密码：私密群建议设置
    auto* passwordEdit = new QLineEdit(&dlg);
    passwordEdit->setEchoMode(QLineEdit::Password);
    passwordEdit->setPlaceholderText(QObject::tr("可不填"));

    // 人数上限：0 表示不限制
    auto* limitSpin = new QSpinBox(&dlg);
    limitSpin->setRange(0, 1000);
    limitSpin->setSpecialValueText(QObject::tr("不限制"));
    limitSpin->setValue(0);

    auto* form = new QFormLayout;
#ifdef Q_OS_ANDROID
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
#endif
    form->addRow(QObject::tr("群组名称"), nameEdit);
    form->addRow(QObject::tr("群类型"), privacyBox);
    form->addRow(QObject::tr("群密码"), passwordEdit);
    form->addRow(QObject::tr("人数上限"), limitSpin);
    layout->addLayout(form);

    // 密码仅对私密群有意义，公开群下禁用并说明
    auto* hint = new QLabel(QObject::tr("提示：群类型在创建后不能更改，公开群随时可能被他人发现并加入，"
                                        "重要群聊建议选私密并设置密码。"),
                             &dlg);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    // 公开群时把密码输入置灰，避免用户以为设了密码
    QObject::connect(privacyBox, &QComboBox::currentIndexChanged, &dlg, [&, limitSpin](int idx) {
        const bool isPrivate = privacyBox->itemData(idx).toInt() == static_cast<int>(Privacy::Private);
        passwordEdit->setEnabled(isPrivate);
        limitSpin->setEnabled(true);
    });
    privacyBox->setCurrentIndex(1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText(QObject::tr("创建"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QObject::tr("取消"));
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
        QString error = PrivacySettings::validateName(nameEdit->text().trimmed());
        if (error.isEmpty() && passwordEdit->isEnabled())
            error = PrivacySettings::validatePassword(passwordEdit->text());
        if (!error.isEmpty()) {
            QMessageBox::warning(&dlg, QObject::tr("无法创建群组"), error);
            return;
        }
        dlg.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);

#ifdef Q_OS_ANDROID
    if (QScreen* screen = parent && parent->screen() ? parent->screen() : QGuiApplication::primaryScreen()) {
        const QSize available = screen->availableGeometry().size();
        dlg.setMaximumSize(available.width() - 24, available.height() - 24);
        dlg.resize(qMin(420, available.width() - 24), qMin(600, available.height() - 24));
    }
#endif
    if (dlg.exec() != QDialog::Accepted) {
        return false;
    }

    options.name = nameEdit->text().trimmed();
    options.privacy = static_cast<Privacy>(privacyBox->currentData().toInt());
    // 公开群不设密码：NGC 下公开群任何人可进，密码无意义
    options.password = (options.privacy == Privacy::Private) ? passwordEdit->text()
                                                             : QString();
    options.peerLimit = static_cast<uint16_t>(limitSpin->value());
    return true;
}

} // namespace Group
