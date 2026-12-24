/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "imageviewer.h"
#include "src/widget/style.h"

#include "src/platform/folderopener.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollBar>
#include <QShowEvent>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>

namespace {
constexpr double kMinScale = 0.02;
constexpr double kMaxScale = 40.0;
constexpr double kZoomStep = 1.2;
} // namespace

/**
 * @brief Graphics view for the image: wheel zoom (centered on the mouse), drag panning, double-click toggles fit/original.
 */
class ImageGraphicsView : public QGraphicsView
{
public:
    explicit ImageGraphicsView(ImageViewer* owner_, QGraphicsScene* scene, QWidget* parent = nullptr)
        : QGraphicsView(scene, parent)
        , owner(owner_)
    {
        setDragMode(QGraphicsView::ScrollHandDrag);
        setTransformationAnchor(QGraphicsView::NoAnchor);
        setResizeAnchor(QGraphicsView::NoAnchor);
        setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setFrameShape(QFrame::NoFrame);
        setBackgroundBrush(QColor(0x1e, 0x1e, 0x1e));
    }

protected:
    void wheelEvent(QWheelEvent* event) override
    {
        if (event->modifiers().testFlag(Qt::ControlModifier) || true) {
            const double factor = event->angleDelta().y() > 0 ? kZoomStep : 1.0 / kZoomStep;
            owner->setScale(owner->scale * factor, event->position().toPoint());
            event->accept();
            return;
        }
        QGraphicsView::wheelEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (owner->fitMode) {
            owner->actualSize();
        } else {
            owner->fitToWindow();
        }
        event->accept();
    }

private:
    ImageViewer* owner;
};

ImageViewer::ImageViewer(const QString& filePath, QWidget* parent)
    : QDialog(parent)
    , sourcePath(filePath)
{
    sourcePixmap.load(filePath);
    if (sourcePixmap.isNull()) {
        setAttribute(Qt::WA_DeleteOnClose);
        return;
    }

    setWindowTitle(QFileInfo(filePath).fileName() + QStringLiteral("  —  ") + tr("图片查看器"));
    // Native window frame, allowing the user to freely drag and resize the window
    setWindowFlags(Qt::Window);
    setWindowModality(Qt::NonModal);
    setAttribute(Qt::WA_DeleteOnClose);
    resize(900, 680);
    setMinimumSize(360, 280);
    setStyleSheet(QStringLiteral("QDialog { background: #1e1e1e; }"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // === Graphics view ===
    scene = new QGraphicsScene(this);
    pixmapItem = scene->addPixmap(sourcePixmap);
    pixmapItem->setTransformationMode(Qt::SmoothTransformation);
    pixmapItem->setOffset(-sourcePixmap.width() / 2.0, -sourcePixmap.height() / 2.0);
    scene->setSceneRect(pixmapItem->boundingRect());

    view = new ImageGraphicsView(this, scene, this);
    root->addWidget(view, 1);

    // === Bottom toolbar ===
    auto* bar = new QWidget(this);
    bar->setFixedHeight(48);
    bar->setStyleSheet(QStringLiteral(
        "QWidget { background: #2b2b2b; }"
        "QToolButton { background: transparent; color: #e0e0e0; border: none;"
        "  border-radius: 6px; padding: 6px 8px; font-size: 16px; }"
        "QToolButton:hover { background: #3c3c3c; }"
        "QToolButton:pressed { background: #505050; }"
        "QLabel { color: #cfcfcf; font-size: 12px; }"));

    auto* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(12, 6, 12, 6);
    barLayout->setSpacing(4);

    auto makeBtn = [&](const QString& glyph, const QString& tip, void (ImageViewer::*slot)()) {
        auto* b = new QToolButton(bar);
        b->setText(glyph);
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QToolButton::clicked, this, slot);
        barLayout->addWidget(b);
        return b;
    };

    makeBtn(QStringLiteral("−"), tr("缩小 (-)"), &ImageViewer::zoomOut);
    zoomLabel = new QLabel(QStringLiteral("100%"), bar);
    zoomLabel->setAlignment(Qt::AlignCenter);
    zoomLabel->setFixedWidth(58);
    barLayout->addWidget(zoomLabel);
    makeBtn(QStringLiteral("+"), tr("放大 (+)"), &ImageViewer::zoomIn);

    barLayout->addSpacing(10);
    makeBtn(QStringLiteral("⤢"), tr("适应窗口 (Ctrl+0)"), &ImageViewer::fitToWindow);
    makeBtn(QStringLiteral("1:1"), tr("原始大小 (Ctrl+1)"), &ImageViewer::actualSize);

    barLayout->addSpacing(10);
    makeBtn(QStringLiteral("⟲"), tr("向左旋转"), &ImageViewer::rotateLeft);
    makeBtn(QStringLiteral("⟳"), tr("向右旋转"), &ImageViewer::rotateRight);

    barLayout->addStretch(1);

    makeBtn(QStringLiteral("复制"), tr("复制到剪贴板 (Ctrl+C)"), &ImageViewer::copyToClipboard);
    makeBtn(QStringLiteral("保存"), tr("另存为... (Ctrl+S)"),          &ImageViewer::saveAs);
    makeBtn(QStringLiteral("打开"), tr("在文件夹中显示"),              &ImageViewer::showInFolder);

    root->addWidget(bar, 0);

    // Center on the screen
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QRect avail = screen->availableGeometry();
        move(avail.x() + (avail.width() - width()) / 2,
             avail.y() + (avail.height() - height()) / 2);
    }
}

ImageViewer::~ImageViewer() = default;

void ImageViewer::showEvent(QShowEvent* event)
{
    Style::scaleUiTree(this);
    QDialog::showEvent(event);
    // Fit to window size on first show
    fitToWindow();
}

void ImageViewer::resizeEvent(QResizeEvent* event)
{
    QDialog::resizeEvent(event);
    if (fitMode) {
        fitToWindow();
    }
}

void ImageViewer::applyTransform()
{
    if (view == nullptr) {
        return;
    }
    QTransform t;
    t.rotate(rotation);
    t.scale(scale, scale);
    view->setTransform(t);
    updateZoomLabel();
}

void ImageViewer::updateZoomLabel()
{
    if (zoomLabel != nullptr) {
        zoomLabel->setText(QString::number(qRound(scale * 100.0)) + QStringLiteral("%"));
    }
}

void ImageViewer::setScale(double newScale, const QPoint& viewportAnchor)
{
    newScale = qBound(kMinScale, newScale, kMaxScale);
    if (qFuzzyCompare(newScale, scale)) {
        return;
    }
    fitMode = false;
    // Remember the scene coordinates of the anchor point, keep that point fixed after scaling (zoom centered on the mouse)
    const QPointF sceneAnchor = view->mapToScene(viewportAnchor);
    scale = newScale;
    applyTransform();
    const QPointF newViewportPos = view->mapFromScene(sceneAnchor);
    const QPointF delta = newViewportPos - QPointF(viewportAnchor);
    view->horizontalScrollBar()->setValue(
        view->horizontalScrollBar()->value() + static_cast<int>(delta.x()));
    view->verticalScrollBar()->setValue(
        view->verticalScrollBar()->value() + static_cast<int>(delta.y()));
}

void ImageViewer::zoomIn()
{
    if (!view) return;
    setScale(scale * kZoomStep, view->viewport()->rect().center());
}

void ImageViewer::zoomOut()
{
    if (!view) return;
    setScale(scale / kZoomStep, view->viewport()->rect().center());
}

void ImageViewer::fitToWindow()
{
    if (view == nullptr || pixmapItem == nullptr) {
        return;
    }
    fitMode = true;
    view->setTransform(QTransform().rotate(rotation));
    view->fitInView(pixmapItem, Qt::KeepAspectRatio);
    // Derive the current scale from the fitInView result to show the percentage
    scale = view->transform().m11();
    if (scale < 0) {
        scale = -scale;
    }
    // m11 may be 0 when rotated by 90/270 degrees, fall back to m12
    if (qFuzzyIsNull(scale)) {
        scale = qAbs(view->transform().m12());
    }
    updateZoomLabel();
}

void ImageViewer::actualSize()
{
    if (!view || !pixmapItem) return;
    fitMode = false;
    scale = 1.0;
    applyTransform();
    view->centerOn(pixmapItem);
}

void ImageViewer::rotateLeft()
{
    rotation = (rotation - 90) % 360;
    if (fitMode) {
        fitToWindow();
    } else {
        applyTransform();
    }
}

void ImageViewer::rotateRight()
{
    rotation = (rotation + 90) % 360;
    if (fitMode) {
        fitToWindow();
    } else {
        applyTransform();
    }
}

void ImageViewer::saveAs()
{
    const QFileInfo info(sourcePath);
    const QString target = QFileDialog::getSaveFileName(
        this, tr("保存图片为..."), info.fileName(),
        tr("图片 (*.png *.jpg *.jpeg *.bmp *.webp);;所有文件 (*)"));
    if (target.isEmpty()) {
        return;
    }
    // Save the current (including rotation) image
    QTransform t;
    t.rotate(rotation);
    const QPixmap out = sourcePixmap.transformed(t, Qt::SmoothTransformation);
    out.save(target);
}

void ImageViewer::copyToClipboard()
{
    QTransform t;
    t.rotate(rotation);
    QApplication::clipboard()->setPixmap(sourcePixmap.transformed(t, Qt::SmoothTransformation));
}

void ImageViewer::showInFolder()
{
#if defined(Q_OS_WIN)
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,"), QDir::toNativeSeparators(sourcePath)});
#else
    // 【自定义】打开目录统一走公用组件，Linux/debian 多后端兜底
    Platform::openFolder(QFileInfo(sourcePath).absolutePath());
#endif
}

void ImageViewer::keyPressEvent(QKeyEvent* event)
{
    const bool ctrl = event->modifiers().testFlag(Qt::ControlModifier);
    switch (event->key()) {
    case Qt::Key_Escape:
        reject();
        return;
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        zoomIn();
        return;
    case Qt::Key_Minus:
    case Qt::Key_Underscore:
        zoomOut();
        return;
    case Qt::Key_0:
        if (ctrl) {
            fitToWindow();
            return;
        }
        break;
    case Qt::Key_1:
        if (ctrl) {
            actualSize();
            return;
        }
        break;
    case Qt::Key_Left:
        rotateLeft();
        return;
    case Qt::Key_Right:
        rotateRight();
        return;
    case Qt::Key_S:
        if (ctrl) {
            saveAs();
            return;
        }
        break;
    case Qt::Key_C:
        if (ctrl) {
            copyToClipboard();
            return;
        }
        break;
    default:
        break;
    }
    QDialog::keyPressEvent(event);
}
