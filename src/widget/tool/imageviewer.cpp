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
#include <QMimeData>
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
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobiledocumentlocation.h"
#include <QCoreApplication>
#include <QGridLayout>
#include <QJniObject>
#include <QTemporaryDir>
#include <QTimer>
#endif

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
#ifdef Q_OS_ANDROID
    // Keep one Android surface while the system document activity is open.
    if (parent) {
        setWindowFlags(Qt::Widget);
        setMinimumSize(0, 0);
        setGeometry(parent->rect());
        parent->installEventFilter(this);
    } else {
        setWindowFlags(Qt::Window);
    }
#else
    setWindowFlags(Qt::Window);
    resize(900, 680);
    setMinimumSize(360, 280);
#endif
    setWindowModality(Qt::NonModal);
    setAttribute(Qt::WA_DeleteOnClose);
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
#ifdef Q_OS_ANDROID
    bar->setFixedHeight(108);
#else
    bar->setFixedHeight(48);
#endif
    bar->setStyleSheet(QStringLiteral(
        "QWidget { background: #2b2b2b; }"
        "QToolButton { background: transparent; color: #e0e0e0; border: none;"
        "  border-radius: 6px; padding: 6px 8px; font-size: 16px; }"
        "QToolButton:hover { background: #3c3c3c; }"
        "QToolButton:pressed { background: #505050; }"
        "QLabel { color: #cfcfcf; font-size: 12px; }"));

#ifdef Q_OS_ANDROID
    auto* barLayout = new QGridLayout(bar);
    barLayout->setContentsMargins(8, 4, 8, 4);
    barLayout->setSpacing(2);
    auto mobileButton = [&](const QString& text, const QString& label, int row, int column, void (ImageViewer::*slot)()) {
        auto* button = new QToolButton(bar);button->setText(text);button->setToolTip(label);
        button->setAccessibleName(label);button->setMinimumSize(44,44);
        button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        connect(button,&QToolButton::clicked,this,slot);barLayout->addWidget(button,row,column);
    };
    mobileButton(QStringLiteral("−"),tr("缩小"),0,0,&ImageViewer::zoomOut);
    zoomLabel = new QLabel(QStringLiteral("100%"),bar);zoomLabel->setAlignment(Qt::AlignCenter);
    barLayout->addWidget(zoomLabel,0,1);
    mobileButton(QStringLiteral("+"),tr("放大"),0,2,&ImageViewer::zoomIn);
    mobileButton(QStringLiteral("⤢"),tr("适应窗口"),0,3,&ImageViewer::fitToWindow);
    mobileButton(QStringLiteral("1:1"),tr("原始大小"),0,4,&ImageViewer::actualSize);
    auto* close=new QToolButton(bar);close->setText(tr("关闭"));close->setMinimumSize(44,44);
    connect(close,&QToolButton::clicked,this,&QDialog::close);barLayout->addWidget(close,0,5);
    mobileButton(QStringLiteral("⟲"),tr("向左旋转"),1,0,&ImageViewer::rotateLeft);
    mobileButton(QStringLiteral("⟳"),tr("向右旋转"),1,1,&ImageViewer::rotateRight);
    mobileButton(tr("复制"),tr("复制图片"),1,2,&ImageViewer::copyToClipboard);
    mobileButton(tr("保存"),tr("保存图片"),1,3,&ImageViewer::saveAs);
    mobileButton(tr("位置"),tr("打开文件位置"),1,4,&ImageViewer::showInFolder);
    for(int column=0;column<6;++column)barLayout->setColumnStretch(column,1);
    mobileFeedback=new QLabel(this);mobileFeedback->setAlignment(Qt::AlignCenter);
    mobileFeedback->setStyleSheet(QStringLiteral("background:#2b2b2b;color:#ffffff;padding:5px;"));
    mobileFeedback->hide();root->insertWidget(0,mobileFeedback);
#else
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
#endif

    root->addWidget(bar, 0);

#ifndef Q_OS_ANDROID
    // Center on the screen
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QRect avail = screen->availableGeometry();
        move(avail.x() + (avail.width() - width()) / 2,
             avail.y() + (avail.height() - height()) / 2);
    }
#endif
}

ImageViewer::~ImageViewer() = default;

#ifdef Q_OS_ANDROID
bool ImageViewer::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QDialog::eventFilter(watched, event);
}
#endif

void ImageViewer::showEvent(QShowEvent* event)
{
#ifndef Q_OS_ANDROID
    Style::scaleUiTree(this);
#endif
    QDialog::showEvent(event);
#ifdef Q_OS_ANDROID
    if (parentWidget()) {
        setGeometry(parentWidget()->rect());
        QTimer::singleShot(0, this, [this] {
            if (parentWidget()) { setGeometry(parentWidget()->rect()); raise(); }
        });
    }
#endif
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
#ifdef Q_OS_ANDROID
    QTransform transform;transform.rotate(rotation);
    const QImage output=sourcePixmap.transformed(transform,Qt::SmoothTransformation).toImage();
    QTemporaryDir stage;if(!stage.isValid()){showMobileFeedback(tr("保存失败"));return;}
    const QString path=stage.filePath(QStringLiteral("image.png"));
    if(!output.save(path,"PNG")){showMobileFeedback(tr("保存失败"));return;}
    const QJniObject context{QNativeInterface::QAndroidApplication::context()};
    const QJniObject data=QJniObject::fromString(path);
    const QJniObject result=QJniObject::callStaticObjectMethod("io/github/qtox/android/MobilePlatform","saveImageToPictures",
        "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;",context.object(),data.object<jstring>());
    if(!result.isValid()){showMobileFeedback(tr("保存失败"));return;}
    const QString failure=result.toString();showMobileFeedback(failure.isEmpty()?tr("已保存至 图片/qTox"):tr("保存失败：%1").arg(failure));
    return;
#endif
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
#ifdef Q_OS_ANDROID
    const QMimeData* copied=QApplication::clipboard()->mimeData();
    showMobileFeedback(copied && copied->hasImage()?tr("图片已复制"):tr("复制失败，请重试"));
#endif
}

#ifdef Q_OS_ANDROID
void ImageViewer::showMobileFeedback(const QString& message)
{
    if(!mobileFeedback)return;mobileFeedback->setText(message);mobileFeedback->show();
    QTimer::singleShot(3500,mobileFeedback,[label=mobileFeedback]{label->hide();});
}
#endif

void ImageViewer::showInFolder()
{
#if defined(Q_OS_ANDROID)
    MobileDocumentLocation::open(sourcePath);
#elif defined(Q_OS_WIN)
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
