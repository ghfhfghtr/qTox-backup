/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QFrame>
#include <memory>
class NavRailButton;
class Style;
class Settings;

class NavRail final : public QFrame
{
    Q_OBJECT
public:
    enum class Anchor { Top, Bottom };
    static constexpr int kRailWidth = 48;
    explicit NavRail(QWidget* parent = nullptr);
    ~NavRail() override;
    void addButton(NavRailButton* button, Anchor anchor = Anchor::Top);
    NavRailButton* buttonById(const QString& id) const;
    void setButtonChecked(const QString& id, bool checked);
    bool isButtonChecked(const QString& id) const;
    void setRailCollapsed(bool collapsed, bool immediate = false);
    void setToggleVisible(bool visible);
    void applyTheme(Style& style, const Settings& settings);
    NavRailButton* toggleButton() const;
signals:
    void buttonClicked(const QString& id);
    void collapseToggled(bool collapsed);
private:
    struct Priv;
    std::unique_ptr<Priv> d;
};
