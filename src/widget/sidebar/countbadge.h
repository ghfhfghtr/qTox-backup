/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QLabel>
#include <memory>
class Style;
class Settings;

// 分类标签和导航按钮共用的数字角标，不接管宿主的鼠标事件。
class CountBadge final : public QLabel
{
    Q_OBJECT
public:
    explicit CountBadge(QWidget* parent = nullptr);
    ~CountBadge() override;
    void attachTo(QWidget* host);
    void setCount(int count);
    int count() const;
    static int totalUnread(const QList<int>& counts);
    void reposition();
    void applyTheme(Style& style, const Settings& settings);
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
private:
    void schedulePosition();
    struct Priv;
    std::unique_ptr<Priv> d;
};
