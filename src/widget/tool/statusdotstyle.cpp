/*
 * statusdotstyle.cpp - 联系人状态灯绘制样式实现
 *
 * 颜色语义（集中在这里一处定义，好友列表/分组/联系人弹窗共用）：
 *   在线 = 绿色圆点
 *   离开 = 黄色圆点
 *   忙碌 = 红色圆点 + 中间一道横杠
 *   离线 = 灰色实心圆点
 * 离线改用灰色而非红色：红色专属于"忙碌"这一需要引起注意的状态，
 * 离线是常态安静状态，用灰色更符合直觉，也不会和忙碌混淆。
 */
#include "statusdotstyle.h"

#include <QPainter>
#include <QPen>

namespace StatusDot {

QColor colorFor(Status::Status status)
{
    switch (status) {
    case Status::Status::Online:
        return QColor(QStringLiteral("#00CC00"));
    case Status::Status::Away:
        return QColor(QStringLiteral("#FFFF00"));
    case Status::Status::Busy:
        return QColor(QStringLiteral("#FF0000"));
    case Status::Status::Offline:
        return QColor(QStringLiteral("#808080"));
    default:
        // 未知状态按离线处理：灰色实心，语义上最保守
        return QColor(QStringLiteral("#808080"));
    }
}

bool needsBar(Status::Status status)
{
    // 只有忙碌画横杠
    return status == Status::Status::Busy;
}

QImage render(int size, Status::Status status)
{
    if (size < 3) {
        size = 3;
    }

    QImage pm(size, size, QImage::Format_ARGB32_Premultiplied);
    pm.fill(Qt::transparent);

    QPainter painter(&pm);
    painter.setRenderHint(QPainter::Antialiasing);

    const QColor color = colorFor(status);
    const qreal inset = 0.5;
    const QRectF dot(inset, inset, size - 1.0, size - 1.0);

    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(dot);

    if (needsBar(status)) {
        // 中间一道横杠：宽度约为圆点直径的 60%，居中
        painter.setPen(QPen(Qt::white, qMax(1.0, size * 0.14)));
        const qreal barW = dot.width() * 0.58;
        const qreal y = dot.center().y();
        const qreal half = barW / 2.0;
        painter.drawLine(QPointF(dot.center().x() - half, y),
                         QPointF(dot.center().x() + half, y));
    }

    painter.end();
    return pm;
}

} // namespace StatusDot