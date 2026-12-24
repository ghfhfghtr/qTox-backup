#pragma once

#include <QDialog>
#include <QMap>

class QFrame;
class QLabel;
class QPushButton;
class QRadioButton;
class QWidget;
class Settings;
class Style;
class ToggleSwitch;

class DisappearingMessagePopup : public QDialog
{
    Q_OBJECT
public:
    DisappearingMessagePopup(uint32_t friendId, Settings& settings, Style& style,
                             QWidget* parent = nullptr);

private slots:
    void onOKClicked();
    void reloadTheme();

private:
    void setupUi();
    void loadSettings();
    void saveSettings();

    // 鼠标拖拽移动弹窗
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void changeEvent(QEvent* event) override;

    uint32_t m_friendId;
    Settings& m_settings;
    Style& m_style;
    QPoint m_dragStartPos;
    bool m_dragging = false;

    QWidget* m_container = nullptr;
    QLabel* m_titleLabel = nullptr;
    QLabel* m_catLabel = nullptr;
    QLabel* m_catDesc = nullptr;
    QFrame* m_separator = nullptr;
    QLabel* m_timerLabel = nullptr;
    ToggleSwitch* m_masterToggle = nullptr;
    ToggleSwitch* m_afterReadToggle = nullptr;
    ToggleSwitch* m_afterSendToggle = nullptr;
    QRadioButton* m_timerNone = nullptr;
    QRadioButton* m_timer5min = nullptr;
    QRadioButton* m_timer1hour = nullptr;
    QRadioButton* m_timer12hours = nullptr;
    QRadioButton* m_timer1day = nullptr;
    QRadioButton* m_timer1week = nullptr;
    QRadioButton* m_timer2weeks = nullptr;
    QPushButton* m_okBtn = nullptr;
};
