#pragma once

#include <QColor>
#include <QFrame>

// 自绘圆角边框容器：不依赖 Qt 样式表（QSS），保证任何主题下边框都可见
class RoundedFrame : public QFrame
{
    Q_OBJECT
public:
    explicit RoundedFrame(QWidget* parent = nullptr);

    void setColors(const QColor& background, const QColor& border, int radius, int borderWidth = 1);
    bool usesGlassMaterial() const;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QColor m_background;
    QColor m_border;
    int m_radius = 8;
    int m_borderWidth = 1;
};
