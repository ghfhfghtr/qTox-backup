/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "popupwindowshape.h"
#include "src/widget/style.h"
#include "src/widget/windowgeometrycontroller.h"

#include <QDialog>
#include <QEvent>
#include <QGraphicsEffect>
#include <QMenu>
#include <QPainter>
#include <QImage>
#include <QPainterPath>
#include <QRegion>
#include <QScopedValueRollback>
#include <QTimer>
#include <QVariant>
#include <QWidget>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPushButton>
#include <QWindow>

namespace {
// 对整窗（包括子控件）统一裁剪，防止表情面板、转发内容等方形子控件填回四角。
// 不扩大绘制边界，不包装/移动控件，也不影响原窗口的输入事件。
class PopupCornerClip final : public QGraphicsEffect
{
public:
    explicit PopupCornerClip(QObject* parent) : QGraphicsEffect(parent) {}
    void setRadius(int value)
    {
        if (corner == value) return;
        corner = value;
        update();
    }
    void setBorder(const QColor& color, int width, bool gradient)
    {
        if (borderColor == color && borderWidth == width && referenceGradient == gradient) return;
        borderColor = color;
        referenceGradient = gradient;
        borderWidth = width;
        update();
    }
protected:
    void draw(QPainter* painter) override
    {
        QPoint offset;
        const QPixmap source = sourcePixmap(Qt::LogicalCoordinates, &offset, NoPad);
        if (source.isNull()) return;
        const qreal dpr = source.devicePixelRatioF();
        const QRectF area(QPointF(offset), QSizeF(source.width() / dpr, source.height() / dpr));
        if (mask.size() != source.size() || maskDpr != dpr || maskCorner != corner) {
            mask = QImage(source.size(), QImage::Format_ARGB32_Premultiplied);
            mask.setDevicePixelRatio(dpr);
            mask.fill(Qt::transparent);
            QPainter edge(&mask);
            edge.setRenderHint(QPainter::Antialiasing, true);
            edge.setPen(Qt::NoPen);
            edge.setBrush(Qt::white);
            edge.drawRoundedRect(QRectF(QPointF(), area.size()), corner, corner);
            maskDpr = dpr;
            maskCorner = corner;
        }
        QImage rounded = source.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        rounded.setDevicePixelRatio(dpr);
        {
            QPainter content(&rounded);
            content.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            content.drawImage(QPointF(), mask);
        }
        painter->save();
        painter->setCompositionMode(QPainter::CompositionMode_Source);
        painter->fillRect(area, Qt::transparent);
        painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->drawImage(offset, rounded);
        if (borderWidth > 0) {
            const qreal inset = borderWidth / 2.0;
            painter->setPen(QPen(referenceGradient ? Style::darkOutlinePaintBrush(area) : QBrush(borderColor), borderWidth));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(area.adjusted(inset, inset, -inset, -inset),
                                     qMax(0.0, corner - inset), qMax(0.0, corner - inset));
        }
        painter->restore();
    }
private:
    QImage mask;
    qreal maskDpr = 0;
    int maskCorner = -1;
    int corner = 0;
    QColor borderColor;
    int borderWidth = 0;
    bool referenceGradient = false;
};
}

bool PopupWindowShape::accepts(const QWidget* window)
{
    if (!window || !window->isWindow()) return false;
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    if (window->property("qtoxLinuxTitleOnlyFrame").toBool()) return true;
#endif
    if (window->property("qtoxPreserveWindowGeometry").toBool()
        || window->inherits("LoginScreen") || window->inherits("ContentDialog")
        || window->inherits("ImageViewer") || window->inherits("MediaPreviewDialog")
        || qobject_cast<const QFileDialog*>(window) || window->isFullScreen()) return false;
    const auto type = window->windowType();
    if (qobject_cast<const QMenu*>(window) || type == Qt::Popup || type == Qt::ToolTip)
        return true;
    return qobject_cast<const QDialog*>(window)
        || (type == Qt::Tool && window->windowFlags().testFlag(Qt::FramelessWindowHint));
}

int PopupWindowShape::radius()
{
    return qMax(1, qRound(Style::uiStyleRadius() * Style::uiScaleFactor()));
}

void PopupWindowShape::apply(QWidget* window, Style& style)
{
    if (!accepts(window)) return;
    auto* component = dynamic_cast<PopupWindowShape*>(
        window->property("qtoxPopupWindowShape").value<QObject*>());
    if (!component) {
        component = new PopupWindowShape(window, style);
        window->setProperty("qtoxPopupWindowShape", QVariant::fromValue<QObject*>(component));
    }
    // Qt 提示框可跨主题对象复用，必须重新绑定仍存活的主题。
    if (component->theme != &style) {
        component->theme = &style;
        connect(&style, &Style::themeReload, component, [component] {
            component->sync(); component->scheduleSync();
        });
    }
    component->sync();
    component->scheduleSync();
}

PopupWindowShape::PopupWindowShape(QWidget* window, Style& style)
    : QObject(window), target(window), theme(&style), transparentRoot(window->testAttribute(Qt::WA_TranslucentBackground))
{
    linuxMainFrame = window->property("qtoxLinuxTitleOnlyFrame").toBool();
    const bool needsTitleBar = qobject_cast<QDialog*>(window) || linuxMainFrame;
    if (needsTitleBar && !window->windowFlags().testFlag(Qt::FramelessWindowHint)) {
        // 应用对话框共用自绘标题栏，保留标题、拖动、关闭及模态行为。
        window->setWindowFlag(Qt::FramelessWindowHint, true);
        if (auto* dialog = qobject_cast<QDialog*>(window)) dialog->setSizeGripEnabled(true);
        originalMargins = window->contentsMargins();
        titleBar = new QWidget(window);
        titleBar->setObjectName(QStringLiteral("qtoxPopupTitleBar"));
        auto* layout = new QHBoxLayout(titleBar);
        layout->setContentsMargins(12, 2, 6, 2);
        auto* title = new QLabel(window->windowTitle(), titleBar);
        title->setObjectName(QStringLiteral("qtoxPopupTitle"));
        title->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(title, 1);
        const auto makeButton = [this, &layout](const QString& text, const QString& name,
                                                const QString& accessible) {
            auto* button = new QPushButton(text, titleBar);
            button->setObjectName(name);
            button->setAccessibleName(accessible);
            button->setAutoDefault(false);
            button->setFocusPolicy(Qt::NoFocus);
            button->setCursor(Qt::PointingHandCursor);
            layout->addWidget(button);
            return button;
        };
        if (linuxMainFrame) {
            minimizeButton = makeButton(QString::fromUtf8("−"), QStringLiteral("qtoxPopupMinimize"), tr("最小化"));
            maximizeButton = makeButton(QString::fromUtf8("□"), QStringLiteral("qtoxPopupMaximize"), tr("最大化"));
            connect(minimizeButton, &QPushButton::clicked, window, &QWidget::showMinimized);
            connect(maximizeButton, &QPushButton::clicked, window, [window] {
                window->isMaximized() ? window->showNormal() : window->showMaximized();
            });
        }
        closeButton = makeButton(QString::fromUtf8("×"), QStringLiteral("qtoxPopupClose"), tr("关闭"));
        connect(closeButton, &QPushButton::clicked, window, &QWidget::close);
        titleBar->installEventFilter(this);
        titleBar->show();
    }
    // 原生菜单和下拉容器也必须无系统边框，Windows 才会启用逐像素透明合成。
    // 保留 Popup/ToolTip 类型与输入行为，禁用系统矩形阴影，圆角由共用合成层负责。
    if (window->windowFlags().testFlag(Qt::FramelessWindowHint)
        || window->windowType() == Qt::Popup || window->windowType() == Qt::ToolTip) {
        const auto flags = window->windowFlags()
            | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint;
        if (flags != window->windowFlags()) window->setWindowFlags(flags);
    }
    window->installEventFilter(this);
    if (linuxMainFrame) {
        const std::array<Qt::Edges, 8> edges{{Qt::TopEdge, Qt::BottomEdge, Qt::LeftEdge, Qt::RightEdge,
            Qt::TopEdge | Qt::LeftEdge, Qt::TopEdge | Qt::RightEdge,
            Qt::BottomEdge | Qt::LeftEdge, Qt::BottomEdge | Qt::RightEdge}};
        for (size_t i = 0; i < edges.size(); ++i) {
            auto* grip = new QWidget(window);
            grip->setObjectName(QStringLiteral("qtoxWindowResizeGrip"));
            grip->setProperty("qtoxResizeEdges", int(edges[i]));
            grip->setAttribute(Qt::WA_NoSystemBackground);
            grip->setStyleSheet(QStringLiteral("QWidget#qtoxWindowResizeGrip { background: transparent; border: none; }"));
            grip->setCursor(i < 2 ? Qt::SizeVerCursor : i < 4 ? Qt::SizeHorCursor
                : (i == 4 || i == 7) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
            grip->installEventFilter(this);
            resizeGrips[i] = grip;
        }
    }
    connect(&style, &Style::themeReload, this, [this] { sync(); scheduleSync(); });
}

void PopupWindowShape::syncResizeGrips()
{
    if (!linuxMainFrame || !target) return;
    const bool normal = !target->isMaximized() && !target->isFullScreen() && !target->isMinimized();
    const int edge = qMax(4, qRound(6 * Style::uiScaleFactor()));
    const int corner = qMin(qMin(target->width(), target->height()) / 2, edge * 2);
    const int w = target->width(), h = target->height();
    const std::array<QRect, 8> areas{{QRect(corner, 0, w - 2 * corner, edge),
        QRect(corner, h - edge, w - 2 * corner, edge),
        QRect(0, corner, edge, h - 2 * corner), QRect(w - edge, corner, edge, h - 2 * corner),
        QRect(0, 0, corner, corner), QRect(w - corner, 0, corner, corner),
        QRect(0, h - corner, corner, corner), QRect(w - corner, h - corner, corner, corner)}};
    for (size_t i = 0; i < resizeGrips.size(); ++i) {
        auto* grip = resizeGrips[i].data();
        if (!grip) continue;
        const Qt::Edges edges = Qt::Edges(grip->property("qtoxResizeEdges").toInt());
        const bool horizontal = edges.testFlag(Qt::LeftEdge) || edges.testFlag(Qt::RightEdge);
        const bool vertical = edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge);
        const bool enabled = normal
            && (!horizontal || target->minimumWidth() < target->maximumWidth())
            && (!vertical || target->minimumHeight() < target->maximumHeight());
        grip->setGeometry(areas[i]);
        grip->setVisible(enabled);
        if (enabled) grip->raise();
    }
}

void PopupWindowShape::finishResize()
{
    if (!activeResizeGrip) return;
    if (QWidget::mouseGrabber() == activeResizeGrip) activeResizeGrip->releaseMouse();
    activeResizeGrip.clear();
    resizingEdges = {};
    if (target) {
        if (auto* controller = target->findChild<WindowGeometryController*>()) controller->onUserResizeEnd();
    }
}

void PopupWindowShape::sync()
{
    if (!target || !theme || updating || !accepts(target)) return;
#ifdef Q_OS_ANDROID
    if (!target->isVisible()) return;
#endif
    const QScopedValueRollback<bool> guard(updating, true);
    if (!qobject_cast<QMenu*>(target) && target->windowType() != Qt::ToolTip
        && !target->inherits("QComboBoxPrivateContainer"))
        Style::ensureReadableControls(target);
    if (titleBar) {
        const qreal scale = Style::uiScaleFactor();
        const int height = qRound(32 * scale);
        target->setContentsMargins(originalMargins.left(), originalMargins.top() + height,
                                   originalMargins.right(), originalMargins.bottom());
        titleBar->setGeometry(0, 0, target->width(), height);
        titleBar->raise();
        Style::setScaledFont(titleBar, Style::getFont(Style::Font::Medium));
        const QColor background = theme->getColor(Style::ColorPalette::GroundBase);
        const QString titleStyle = Style::scaleStyleSheet(QStringLiteral(
            "QWidget#qtoxPopupTitleBar { background: %1; border: none; border-bottom: 1px solid %2; }"
            "QLabel { color: %3; background: transparent; border: none; }")
            .arg(Style::themedInputBackground(background).name(), Style::themedBorder(background).name(),
                 theme->getColor(Style::ColorPalette::MainText).name()), scale);
        if (titleBar->styleSheet() != titleStyle) titleBar->setStyleSheet(titleStyle);
        titleBar->layout()->setContentsMargins(qRound(12 * scale), qRound(2 * scale),
                                               qRound(6 * scale), qRound(2 * scale));
        for (auto* button : {minimizeButton.data(), maximizeButton.data(), closeButton.data()}) {
            if (button) button->setFixedSize(qRound(24 * scale), qRound(24 * scale));
        }
        auto* title = titleBar->findChild<QLabel*>(QStringLiteral("qtoxPopupTitle"));
        if (title) title->setText(target->windowTitle());
        QPalette palette = target->palette();
        palette.setColor(QPalette::Window, theme->getColor(Style::ColorPalette::GroundBase));
        palette.setColor(QPalette::WindowText, theme->getColor(Style::ColorPalette::MainText));
        palette.setColor(QPalette::Text, theme->getColor(Style::ColorPalette::MainText));
        target->setPalette(palette);
    }
    syncResizeGrips();
    // 在 Polish/首次显示前启用透明表面；主题样式仍负责绘制不透明的窗口内部。
    // 轮廓遮罩同时限制绘制及命中区域，不能只画一个圆角边框。
    target->setAttribute(Qt::WA_TranslucentBackground, true);
    // 已有透明外壳须保留子面板外的透明边距，不能填回矩形底色。
    target->setAttribute(Qt::WA_NoSystemBackground, transparentRoot);
    // 普通弹窗仍绘制不透明内容，由共用合成层裁圆。
    target->setAutoFillBackground(!transparentRoot);
    const QSize size = target->size();
    if (size.isEmpty()) return;
    const int corner = linuxMainFrame && (target->isMaximized() || target->isFullScreen())
        ? 0 : qMin(radius(), qMin(size.width(), size.height()) / 2);
    auto* effect = dynamic_cast<PopupCornerClip*>(target->graphicsEffect());
    if (!target->graphicsEffect()) {
        effect = new PopupCornerClip(target);
        target->setGraphicsEffect(effect);
    }
    // 保留调用方已有的特殊效果；现有弹窗的阴影在子面板上，仍可正常保留。
    if (effect) {
        effect->setRadius(corner);
        // 最后合成轮廓，防止标题或子控件把窗体边线盖住。
        effect->setBorder(Style::themedBorder(theme->getColor(Style::ColorPalette::GroundBase)),
                           titleBar ? qMax(1, qRound(Style::uiScaleFactor())) : 0, theme->isDarkTheme());
    }
    // 实际窗口区域与绘制轮廓一致；无合成或原生菜单底板也不能露出黑色直角。
    QPainterPath outline;
    outline.addRoundedRect(QRectF(target->rect()), corner, corner);
    const QRegion region(outline.toFillPolygon().toPolygon());
    if (target->mask() != region) target->setMask(region);
    lastSize = size;
    lastRadius = corner;
}

void PopupWindowShape::scheduleSync()
{
    if (pending || !target) return;
#ifdef Q_OS_ANDROID
    if (!target->isVisible()) return;
#endif
    pending = true;
    QTimer::singleShot(0, this, [this] { pending = false; sync(); });
}

bool PopupWindowShape::eventFilter(QObject* watched, QEvent* event)
{
    auto* grip = qobject_cast<QWidget*>(watched);
    if (target && grip && grip->property("qtoxResizeEdges").isValid()) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton && !target->isMaximized() && !target->isFullScreen()) {
                const Qt::Edges edges = Qt::Edges(grip->property("qtoxResizeEdges").toInt());
                if (target->windowHandle() && target->windowHandle()->startSystemResize(edges)) return true;
                // 无窗口管理器或平台不支持原生拖边时，仍保留同样的八方向交互。
                activeResizeGrip = grip;
                resizingEdges = edges;
                resizeStartGeometry = target->geometry();
                resizeStartPosition = mouse->globalPosition().toPoint();
                if (auto* controller = target->findChild<WindowGeometryController*>()) controller->onUserResizeBegin();
                grip->grabMouse();
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && activeResizeGrip == grip) {
            const QPoint delta = static_cast<QMouseEvent*>(event)->globalPosition().toPoint() - resizeStartPosition;
            QRect area = resizeStartGeometry;
            if (resizingEdges.testFlag(Qt::LeftEdge)) {
                const int width = qBound(target->minimumWidth(), area.width() - delta.x(), target->maximumWidth());
                area.setLeft(area.right() - width + 1);
            } else if (resizingEdges.testFlag(Qt::RightEdge)) {
                area.setWidth(qBound(target->minimumWidth(), area.width() + delta.x(), target->maximumWidth()));
            }
            if (resizingEdges.testFlag(Qt::TopEdge)) {
                const int height = qBound(target->minimumHeight(), area.height() - delta.y(), target->maximumHeight());
                area.setTop(area.bottom() - height + 1);
            } else if (resizingEdges.testFlag(Qt::BottomEdge)) {
                area.setHeight(qBound(target->minimumHeight(), area.height() + delta.y(), target->maximumHeight()));
            }
            target->setGeometry(area);
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && activeResizeGrip == grip) {
            finishResize();
            return true;
        }
        return QObject::eventFilter(watched, event);
    }
    if (watched == titleBar && target) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton) {
                dragOffset = mouse->globalPosition().toPoint() - target->pos();
                dragging = !(target->windowHandle() && target->windowHandle()->startSystemMove());
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && dragging) {
            target->move(static_cast<QMouseEvent*>(event)->globalPosition().toPoint() - dragOffset);
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease) {
            dragging = false;
        }
        return QObject::eventFilter(watched, event);
    }
#ifdef Q_OS_ANDROID
    // 字体会被 QSS 与可读性组件分别解析，不能由字体事件再反向重设整窗字体。
    if (event->type() == QEvent::FontChange) return QObject::eventFilter(watched,event);
#endif
    if (watched != target) return QObject::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::Hide:
    case QEvent::WindowDeactivate:
        finishResize();
        dragging = false;
        break;
    case QEvent::WindowStateChange:
        finishResize();
        dragging = false;
        sync();
        scheduleSync();
        break;
    case QEvent::Polish:
    case QEvent::Show:
    case QEvent::Resize:
    case QEvent::StyleChange:
    case QEvent::FontChange:
    case QEvent::ScreenChangeInternal:
    case QEvent::WinIdChange:
        sync();
        scheduleSync(); // Qt 的提示框/下拉框可能在本次事件后重新设置原生轮廓。
        break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}
