/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QPushButton>
#include <memory>

class NavRailButton final : public QPushButton
{
    Q_OBJECT
    Q_PROPERTY(QIcon normalIcon READ normalIcon WRITE setNormalIcon)
    Q_PROPERTY(QIcon hoverIcon READ hoverIcon WRITE setHoverIcon)
public:
    explicit NavRailButton(QWidget* parent = nullptr);
    ~NavRailButton() override;
    void setActionId(const QString& id);
    QString actionId() const;
    void setBadgeCount(int count);
    void setUpdateAvailable(bool available);
    bool isUpdateAvailable() const;
    void applyScale();
    void setIndicatorColor(const QColor& color);
    QIcon normalIcon() const;
    QIcon hoverIcon() const;
    void setNormalIcon(const QIcon& icon);
    void setHoverIcon(const QIcon& icon);
    bool setIconSource(const QString& path, bool hovered);
protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
private:
    void updateIcon();
    struct Priv;
    std::unique_ptr<Priv> d;
};
