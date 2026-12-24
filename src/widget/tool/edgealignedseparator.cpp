/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "edgealignedseparator.h"
#include "src/widget/style.h"

#include <QEvent>
#include <QFrame>
#include <QSplitter>
#include <QSplitterHandle>
#include <QTimer>

namespace {
class SidebarBoundary final : public QObject
{
public:
    SidebarBoundary(QSplitterHandle* handle, Style& style) : QObject(handle), handle(handle), theme(style)
    {
        setObjectName(QStringLiteral("sidebarBoundaryController"));
        line = new QFrame(handle);
        line->setObjectName(QStringLiteral("sidebarBoundary"));
        line->setProperty("qtoxManagedGeometryStyle", true);
        line->setAttribute(Qt::WA_TransparentForMouseEvents);
        line->setAttribute(Qt::WA_ShowWithoutActivating);
        background = new QFrame(handle);
        background->setObjectName(QStringLiteral("sidebarSeamBackground"));
        background->setProperty("qtoxManagedGeometryStyle", true);
        background->setAttribute(Qt::WA_TransparentForMouseEvents);
        background->hide();
        handle->installEventFilter(this);
        connect(&theme, &Style::themeReload, this, [this] { refresh(); });
        refresh();
    }
    void setBackground(QWidget* surface, const QColor& top, const QColor& bottom)
    {
        if (source) source->removeEventFilter(this);
        source = surface;
        if (source) source->installEventFilter(this);
        background->setStyleSheet(QStringLiteral(
            "QFrame#sidebarSeamBackground { border: none; margin: 0; padding: 0;"
            " background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2); }")
                .arg(top.name(), bottom.name()));
        refresh();
    }
    void refresh()
    {
        // 极细把手的实际矩形会跨到两侧控件，边界以真实侧栏右缘定位。
        int seam = 0;
        if (auto* splitter = handle->splitter(); splitter && splitter->count() > 0) {
            auto* sidebar = splitter->widget(0);
            seam = qBound(0, sidebar->geometry().right() + 1 - handle->geometry().left(),
                          handle->width());
        }
        background->setGeometry(seam, 0, qMax(0, handle->width() - seam), handle->height());
        background->setVisible(source && source->isVisible());
        if (background->isVisible()) background->raise();
        line->setGeometry(seam, 0, 1, handle->height());
        const auto qss = theme.themeControlStyleSheet(QStringLiteral("sidebarBoundary"));
        if (line->styleSheet() != qss) line->setStyleSheet(qss);
        line->show();
        line->raise();
    }
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == source && event->type() == QEvent::Destroy) {
            source = nullptr;
            background->hide();
        }
        if (object == source && event->type() == QEvent::Hide) background->hide();
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show) refresh();
        return QObject::eventFilter(object, event);
    }
private:
    QSplitterHandle* handle;
    QFrame* line;
    QFrame* background;
    QPointer<QWidget> source;
    Style& theme;
};
}

void EdgeAlignedSeparator::applySidebarBoundary(QSplitter* splitter, Style& style)
{
    if (!splitter || splitter->count() < 2) return;
    auto* handle = splitter->handle(1);
    if (!handle) return;
    auto* existing = handle->findChild<QObject*>(QStringLiteral("sidebarBoundaryController"), Qt::FindDirectChildrenOnly);
    if (!existing) new SidebarBoundary(handle, style);
}

void EdgeAlignedSeparator::fillSidebarBackground(QSplitter* splitter, QWidget* surface,
                                                 const QColor& top, const QColor& bottom, Style& style)
{
    applySidebarBoundary(splitter, style);
    if (!splitter || splitter->count() < 2) return;
    auto* handle = splitter->handle(1);
    if (!handle) return;
    auto* controller = handle->findChild<QObject*>(QStringLiteral("sidebarBoundaryController"),
                                                  Qt::FindDirectChildrenOnly);
    if (controller) static_cast<SidebarBoundary*>(controller)->setBackground(surface, top, bottom);
}

void EdgeAlignedSeparator::apply(QFrame* frame, Style& style)
{
    if (frame && !frame->findChild<QObject*>(QStringLiteral("edgeSeparator"),
                                            Qt::FindDirectChildrenOnly)) {
        auto* component = new EdgeAlignedSeparator(frame, style);
        component->setObjectName(QStringLiteral("edgeSeparator"));
    }
}

EdgeAlignedSeparator::EdgeAlignedSeparator(QFrame* frame, Style& style)
    : QObject(frame), line(frame), theme(style)
{
    line->setFrameShape(QFrame::NoFrame);
    line->setFixedHeight(1);
    line->setContentsMargins(0, 0, 0, 0);
    line->setProperty("qtoxManagedGeometryStyle", true);
    watch(frame);
    connect(&theme, &Style::themeReload, this, [this] { updateColor(); });
    updateColor();
    sync();
}

EdgeAlignedSeparator::~EdgeAlignedSeparator()
{
    for (const auto& widget : watched) if (widget) widget->removeEventFilter(this);
    delete extension.data();
}

void EdgeAlignedSeparator::watch(QWidget* widget)
{
    for (const auto& existing : watched) if (existing == widget) return;
    watched.append(widget);
    widget->installEventFilter(this);
}

void EdgeAlignedSeparator::updateColor()
{
    if (!line) return;
    const QString qss = QStringLiteral("QFrame { background: %1; border: none; margin: 0; padding: 0; }")
        .arg(Style::themedBorder(theme.getColor(Style::ColorPalette::GroundBase)).name());
    if (line->styleSheet() != qss) line->setStyleSheet(qss);
    if (extension && extension->styleSheet() != qss) extension->setStyleSheet(qss);
}

void EdgeAlignedSeparator::sync()
{
    if (!line) return;
    QWidget* nextHandle = nullptr;
    QWidget* branch = line;
    for (auto* parent = line->parentWidget(); parent; branch = parent, parent = parent->parentWidget()) {
        watch(parent);
        auto* splitter = qobject_cast<QSplitter*>(parent);
        if (splitter && splitter->orientation() == Qt::Horizontal) {
            const int index = splitter->indexOf(branch);
            if (index > 0) nextHandle = splitter->handle(index);
            break;
        }
    }
    if (handle != nextHandle) {
        delete extension.data();
        handle = nextHandle;
        if (handle) {
            watch(handle);
            extension = new QFrame(handle);
            extension->setObjectName(QStringLiteral("headerSeparatorExtension"));
            extension->setAttribute(Qt::WA_TransparentForMouseEvents);
            extension->setAttribute(Qt::WA_ShowWithoutActivating);
            updateColor();
        }
    }
    if (extension && handle) {
        const int y = handle->mapFromGlobal(line->mapToGlobal(QPoint())).y();
        extension->setGeometry(0, y, handle->width(), line->height());
        extension->setVisible(line->isVisible());
        extension->raise();
    }
}

bool EdgeAlignedSeparator::eventFilter(QObject* object, QEvent* event)
{
    if (object == line && event->type() == QEvent::Hide && extension) extension->hide();
    switch (event->type()) {
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::Resize:
    case QEvent::Move:
    case QEvent::ParentChange:
    case QEvent::LayoutRequest:
        if (!pending) {
            pending = true;
            QTimer::singleShot(0, this, [this] { pending = false; sync(); });
        }
        break;
    default: break;
    }
    return QObject::eventFilter(object, event);
}
