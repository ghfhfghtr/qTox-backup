/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QWidget>
#include <QPalette>
class QStackedWidget; class QComboBox; class QLineEdit; class QCheckBox;
class QLabel;
class QPushButton; class QProgressBar; class QScrollArea;
// 手机账号页面：只负责触屏布局，账号创建和解密仍使用现有 Profile 流程。
class MobileLoginForm final : public QWidget {
    Q_OBJECT
public:
    explicit MobileLoginForm(const QPalette& colors, QWidget* parent=nullptr);
    void applyColors(const QPalette& colors);
    QStackedWidget* pages;
    QComboBox* profiles;
    QLineEdit *password, *newName, *newPassword, *confirmation;
    QCheckBox* autoLogin;
    QPushButton *login, *create, *importProfile, *loginTab, *registerTab;
    QProgressBar* strength;
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
private:
    void revealFocus();
    QScrollArea* scroll;
    QLabel* brandMark=nullptr;
    QWidget* formPanel=nullptr;
    bool firstShow=true;
};
