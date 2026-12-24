/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QGroupBox>
class UpdateCheck;
class Style;
class QLabel;
class QLineEdit;
class QPushButton;
class BetaAccessCard final : public QGroupBox
{
    Q_OBJECT
public:
    BetaAccessCard(UpdateCheck& updates, Style& style, QWidget* parent = nullptr);
private:
    void refresh();
    UpdateCheck& updates;
    Style& style;
    QLabel* status;
    QWidget* entry;
    QLineEdit* code;
    QPushButton* confirm;
    QPushButton* leave;
};
