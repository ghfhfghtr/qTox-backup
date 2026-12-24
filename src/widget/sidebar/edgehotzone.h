/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QObject>
#include <functional>
#include <memory>
class QWidget;
class EdgeHotZone final : public QObject
{
    Q_OBJECT
public:
    explicit EdgeHotZone(QWidget* window, QObject* parent = nullptr);
    ~EdgeHotZone() override;
    void setEdge(Qt::Edge edge);
    void setThickness(int pixels);
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void setArmed(bool armed);
    void setGuard(std::function<bool()> guard);
signals:
    void entered();
private:
    void poll();
    struct Priv;
    std::unique_ptr<Priv> d;
};
