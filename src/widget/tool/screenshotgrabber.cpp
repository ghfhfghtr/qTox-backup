/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "screenshotgrabber.h"

#include "screengrabberchooserrectitem.h"
#include "screengrabberoverlayitem.h"
#include "toolboxgraphicsitem.h"

#include "src/widget/widget.h"

#include <QApplication>
#include <QDebug>
#include <QGraphicsPixmapItem>
#include <QGraphicsRectItem>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QMouseEvent>
#include <QScreen>
#include <QTimer>

ScreenshotGrabber::ScreenshotGrabber(QObject* parent)
    : AbstractScreenshotGrabber(parent)
    , mKeysBlocked(false)
    , scene(nullptr)
    , mQToxVisible(true)
{
    window = new QGraphicsView(scene); // Top-level widget
    window->setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    window->setContentsMargins(0, 0, 0, 0);
    window->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    window->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    window->setFrameShape(QFrame::NoFrame);
    window->installEventFilter(this);
    pixRatio = QApplication::primaryScreen()->devicePixelRatio();

    // 【诊断日志】截图功能的系统/DPI 环境检测：一次性输出所有屏幕信息与 Qt 全局
    // DPI 属性，日志里可直接据此判断"桌面被缩小"是抓取缩放还是视口缩放导致。
    qDebug() << "[ScreenshotGrabber] 环境检测 BEGIN: pixRatio@构造=" << pixRatio
             << "highDpiScaling="
             << QGuiApplication::highDpiScaleFactorRoundingPolicy();
    qDebug() << "[ScreenshotGrabber] 环境检测 屏幕数量=" << QGuiApplication::screens().size();
    for (QScreen* s : QGuiApplication::screens()) {
        const bool isPrimary = (QGuiApplication::primaryScreen() == s);
        qDebug().noquote() << "[ScreenshotGrabber] 环境检测 screen:"
                           << "name=" << s->name()
                           << "geometry=" << s->geometry()
                           << "virtualGeom=" << s->virtualGeometry()
                           << "devicePixelRatio=" << s->devicePixelRatio()
                           << "logicalDpi=" << s->logicalDotsPerInchX() << "x"
                           << s->logicalDotsPerInchY()
                           << "physicalDpi=" << s->physicalDotsPerInchX() << "x"
                           << s->physicalDotsPerInchY()
                           << "isPrimary=" << isPrimary;
    }
    qDebug() << "[ScreenshotGrabber] 环境检测 QT_SCALE_FACTOR="
             << qEnvironmentVariable("QT_SCALE_FACTOR")
             << "QT_ENABLE_HIGHDPI_SCALING="
             << qEnvironmentVariable("QT_ENABLE_HIGHDPI_SCALING")
             << "QT_AUTO_SCREEN_SCALE_FACTOR="
             << qEnvironmentVariable("QT_AUTO_SCREEN_SCALE_FACTOR");
    qDebug() << "[ScreenshotGrabber] 环境检测 END";

    setupScene();
}

void ScreenshotGrabber::reInit()
{
    window->resetCachedContent();
    setupScene();
    showGrabber();
    mKeysBlocked = false;
}

ScreenshotGrabber::~ScreenshotGrabber()
{
    delete scene;
    delete window;
}

bool ScreenshotGrabber::eventFilter(QObject* object, QEvent* event)
{
    if (event->type() == QEvent::KeyPress)
        return handleKeyPress(static_cast<QKeyEvent*>(event));

    return QObject::eventFilter(object, event);
}

void ScreenshotGrabber::showGrabber()
{
    screenGrab = grabScreen();
    screenGrabDisplay->setPixmap(screenGrab);

    const QRect rec = QApplication::primaryScreen()->virtualGeometry();
    const QRect fullGrabbedRect = QRect(0, 0, rec.width(), rec.height());

    // 【自定义修复】完全放弃 fitInView 自动缩放：
    // fitInView() 会计算缩放系数把截图缩小再塞进视口（Qt::KeepAspectRatio），
    // 在 Win10 无边框窗口视口与桌面逻辑尺寸有几像素偏差时，画面被轻微缩小、
    // 视口四周露出一圈黑色边缘（深色主题透出视口背景）。这里改为：
    // 1) 截图像素已按 devicePixelRatio 归一化到逻辑桌面尺寸，变换保持恒等(1:1)，
    //    不做任何缩放、不给 fitInView 任何机会改写 transform；
    // 2) show() 后按真实视口尺寸与桌面尺寸的差值微调窗口几何，
    //    让视口精确等于桌面逻辑矩形，截图 1:1 铺满、四周绝无黑边。
    screenGrabDisplay->setPos(0, 0);
    screenGrabDisplay->setScale(1.0);
    screenGrabDisplay->setTransform(QTransform());
    scene->setSceneRect(fullGrabbedRect);
    overlay->setRect(fullGrabbedRect);
    // 不要在此处再按 pixRatio 手动缩放截图：grabScreen() 已归一化图像 devicePixelRatio，
    // QGraphicsPixmapItem 会按逻辑尺寸 1:1 铺满窗口。若叠加 fromScale(1/pixRatio)，
    // HiDPI 下（DPR>1）桌面会被二次缩小并露出黑/白边缘。

    window->setGeometry(rec);

    window->show();
    window->setFocus();
    window->grabKeyboard();

    // show() 之后视口尺寸才稳定；用真实视口与桌面的偏差反向修正窗口几何，
    // 使截屏严格 1:1，替换掉原来的 fitInView 缩放。
    const QSize viewportSize = window->viewport()->size();
    if (viewportSize != QSize(rec.width(), rec.height())) {
        const int dw = rec.width() - viewportSize.width();
        const int dh = rec.height() - viewportSize.height();
        window->setGeometry(rec.x(), rec.y(), rec.width() + dw, rec.height() + dh);
    }
    // 恒等变换，绝不缩放
    window->setTransform(QTransform());

    qDebug() << "[ScreenshotGrabber] showGrabber() logicalDesktop=" << rec
             << "grabPixmapSize=" << screenGrab.size()
             << "grabPixmapDPR=" << screenGrab.devicePixelRatioF()
             << "grabItemPos=" << screenGrabDisplay->pos()
             << "grabItemSceneSize=" << screenGrabDisplay->boundingRect().size()
             << "sceneRect=" << scene->sceneRect()
             << "windowGeometry=" << window->geometry()
             << "windowFrameGeometry=" << window->frameGeometry()
             << "viewportSize=" << viewportSize
             << "windowDPR=" << window->devicePixelRatioF();

    adjustTooltipPosition();
}

bool ScreenshotGrabber::handleKeyPress(QKeyEvent* event)
{
    if (mKeysBlocked)
        return false;

    if (event->key() == Qt::Key_Escape)
        reject();
    else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        acceptRegion();
    else if (event->key() == Qt::Key_Space) {
        mKeysBlocked = true;

        if (mQToxVisible)
            hideVisibleWindows();
        else
            restoreHiddenWindows();

        window->hide();
        QTimer::singleShot(350, this, &ScreenshotGrabber::reInit);
    } else
        return false;

    return true;
}

void ScreenshotGrabber::acceptRegion()
{
    QRect rect = chooserRect->chosenRect();
    if (rect.width() < 1 || rect.height() < 1)
        return;

    emit regionChosen(rect);

    // 【自定义修复】不要用主屏 DPR 猜测物理像素。直接用抓取图像的实际物理尺寸
    // 与逻辑桌面尺寸的比值做映射，可在多屏 / 异 DPR / 调整缩放后仍然精确 1:1，
    // 不可能再因为 DPR 计算偏差而把所选区域 / 结果图片缩小。
    const QRect rec = QApplication::primaryScreen()->virtualGeometry();
    const qreal pxPerDipW = (rec.width() > 0) ? qreal(screenGrab.width()) / rec.width() : 1.0;
    const qreal pxPerDipH = (rec.height() > 0) ? qreal(screenGrab.height()) / rec.height() : 1.0;
    rect = QRect(qFloor(rect.x() * pxPerDipW), qFloor(rect.y() * pxPerDipH),
                 qRound(rect.width() * pxPerDipW), qRound(rect.height() * pxPerDipH));

    const QPixmap pixmap = screenGrab.copy(rect);
    restoreHiddenWindows();

    qDebug() << "[ScreenshotGrabber] accepted device rect =" << rect
             << "pxPerDipW =" << pxPerDipW << "pxPerDipH =" << pxPerDipH
             << "result size =" << pixmap.size();

    emit screenshotTaken(pixmap);

    deleteLater();
}

void ScreenshotGrabber::setupScene()
{
    delete scene;
    scene = new QGraphicsScene;
    window->setScene(scene);

    overlay = new ScreenGrabberOverlayItem(this);
    helperToolbox = new ToolBoxGraphicsItem;

    screenGrabDisplay = scene->addPixmap(screenGrab);
    helperTooltip = scene->addText(QString());

    scene->addItem(overlay);
    chooserRect = new ScreenGrabberChooserRectItem(scene);
    scene->addItem(helperToolbox);

    helperToolbox->addToGroup(helperTooltip);
    helperTooltip->setDefaultTextColor(Qt::black);
    useNothingSelectedTooltip();

    connect(chooserRect, &ScreenGrabberChooserRectItem::doubleClicked, this,
            &ScreenshotGrabber::acceptRegion);
    connect(chooserRect, &ScreenGrabberChooserRectItem::regionChosen, this,
            &ScreenshotGrabber::chooseHelperTooltipText);
    connect(chooserRect, &ScreenGrabberChooserRectItem::regionChosen, overlay,
            &ScreenGrabberOverlayItem::setChosenRect);
}

void ScreenshotGrabber::useNothingSelectedTooltip()
{
    helperTooltip->setHtml(
        tr("点击并拖动以选择区域。按 %1 键"
           "隐藏/显示 qTox 窗口，或按 %2 取消。",
           "未选择区域时显示的帮助文本")
            .arg(QString("<b>%1</b>").arg(tr("空格", "[Space] key on the keyboard")),
                 QString("<b>%1</b>").arg(tr("Esc", "[Escape] key on the keyboard"))));
    adjustTooltipPosition();
}

void ScreenshotGrabber::useRegionSelectedTooltip()
{
    helperTooltip->setHtml(
        tr("按 %1 发送所选区域的截图，"
           "按 %2 隐藏/显示 qTox 窗口，或按 %3 取消。",
           "已选择区域时显示的帮助文本")
            .arg(QString("<b>%1</b>").arg(tr("回车", "[Enter] key on the keyboard")),
                 QString("<b>%1</b>").arg(tr("空格", "[Space] key on the keyboard")),
                 QString("<b>%1</b>").arg(tr("Esc", "[Escape] key on the keyboard"))));
    adjustTooltipPosition();
}

void ScreenshotGrabber::chooseHelperTooltipText(QRect rect)
{
    if (rect.size().isNull())
        useNothingSelectedTooltip();
    else
        useRegionSelectedTooltip();
}

/**
 * @internal
 * @brief Align the tooltip centered at top of screen with the mouse cursor.
 */
void ScreenshotGrabber::adjustTooltipPosition()
{
    const QRect rec = QApplication::primaryScreen()->virtualGeometry();
    const QRectF ttRect = helperToolbox->childrenBoundingRect();
    const int x = (rec.width() - ttRect.width()) / 2;
    const int y = 0;

    helperToolbox->setX(x);
    helperToolbox->setY(y);
}

void ScreenshotGrabber::reject()
{
    restoreHiddenWindows();
    deleteLater();
}

QPixmap ScreenshotGrabber::grabScreen() const
{
    QScreen* screen = QGuiApplication::primaryScreen();
    const QRect rec = screen->virtualGeometry();

    // Qt6: QScreen::grabWindow() 的偏移/尺寸参数为设备无关像素(DIP)，返回的
    // QPixmap 自带正确的 devicePixelRatio（高 DPI 屏幕上其物理尺寸自然更大）。
    // 若在此再乘 pixRatio，会把抓取范围二次放大并向右下偏移，超出实际桌面，
    // 导致画面被系统截取/看起来像缩小。这里直接按逻辑桌面矩形请求。
    QPixmap shot = screen->grabWindow(0, rec.x(), rec.y(), rec.width(), rec.height());

    // grabWindow() 返回的设备像素图其 devicePixelRatio 是否等于屏幕 DPR 随
    // Qt 版本/平台而异（Qt6 会设置，部分平台为 1.0）。这里按实际像素数归一化，保证
    // 图像的逻辑尺寸恰好等于逻辑桌面矩形：QGraphicsPixmapItem 会据此按 1:1 显示，
    // 无需任何手动缩放，避免 HiDPI（Windows 缩放 / Linux HiDPI）下桌面被再次缩小、
    // 四周露出黑/白空白的双平台问题。
    if (rec.width() > 0 && rec.height() > 0)
        shot.setDevicePixelRatio(static_cast<qreal>(shot.width()) / rec.width());

    qDebug() << "[ScreenshotGrabber] grabScreen() screen=" << screen->name()
             << "virtualGeometry=" << rec << "screenDPR=" << screen->devicePixelRatio()
             << "requestRect(dip)=" << QRect(rec.x(), rec.y(), rec.width(), rec.height())
             << "pixmapSize(dev)=" << shot.size()
             << "pixmapDPR=" << shot.devicePixelRatioF();
    return shot;
}

void ScreenshotGrabber::hideVisibleWindows()
{
    foreach (QWidget* w, qApp->topLevelWidgets()) {
        if (w != window && w->isVisible()) {
            mHiddenWindows << w;
            w->setVisible(false);
        }
    }

    mQToxVisible = false;
}

void ScreenshotGrabber::restoreHiddenWindows()
{
    foreach (QWidget* w, mHiddenWindows) {
        if (w != nullptr)
            w->setVisible(true);
    }

    mHiddenWindows.clear();
    mQToxVisible = true;
}

void ScreenshotGrabber::beginRectChooser(QGraphicsSceneMouseEvent* event)
{
    const QPointF pos = event->scenePos();
    chooserRect->setX(pos.x());
    chooserRect->setY(pos.y());
    chooserRect->beginResize(event->scenePos());
}
