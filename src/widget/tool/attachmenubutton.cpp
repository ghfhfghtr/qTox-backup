#include "attachmenubutton.h"
#include "src/widget/tool/chatcontrolappearance.h"

#include "src/persistence/settings.h"
#include "src/widget/style.h"

#include <QAction>
#include <QCursor>
#include <QEvent>
#include <QFile>
#include <QIcon>
#include <QKeySequence>
#include <QMenu>
#include <QScreen>

namespace {

const QString BUTTON_STYLE_PATH = QStringLiteral("chatForm/buttons.qss");

} // namespace

AttachMenuButton::AttachMenuButton(Settings& settings_, Style& style_, QWidget* parent)
    : QPushButton(parent)
    , settings(settings_)
    , style(style_)
    , menu(new QMenu(this))
    , screenshotAction(nullptr)
    , attachAction(nullptr)
    , filesAction(nullptr)
    , folderAction(nullptr)
{
    setObjectName(QStringLiteral("attachButton"));
    setAttribute(Qt::WA_LayoutUsesWidgetRect); // 与输入区其他按钮一致
    setFixedSize(36, 36);
    setCursor(Qt::PointingHandCursor);
    ChatControlAppearance::applyIcon(this, style, settings, QStringLiteral("fileButton.svg"), 22, 32);

    // 菜单第一层：截图 / 附件（附件带二级菜单）
    screenshotAction = menu->addAction(QString());
    screenshotAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_J));
    screenshotAction->setShortcutContext(Qt::WindowShortcut);
    screenshotAction->setAutoRepeat(false);
    // 菜单关闭时也能触发；只注册到当前聊天，隐藏会话不抢占其他窗口。
    (parent ? parent : this)->addAction(screenshotAction);
    menu->setToolTipsVisible(true);
    attachAction = menu->addAction(QString());
    QMenu* attachMenu = new QMenu(menu);
    attachMenu->installEventFilter(this);
    style.applyThemeToMenu(attachMenu);
    filesAction = attachMenu->addAction(QString());
    folderAction = attachMenu->addAction(QString());
    attachAction->setMenu(attachMenu);

    connect(screenshotAction, &QAction::triggered, this, &AttachMenuButton::screenshotRequested);
    connect(filesAction, &QAction::triggered, this, &AttachMenuButton::attachFilesRequested);
    connect(folderAction, &QAction::triggered, this, &AttachMenuButton::attachFolderRequested);
#ifdef Q_OS_ANDROID
    screenshotAction->setEnabled(false);screenshotAction->setVisible(false);
    (parent ? parent : this)->removeAction(screenshotAction);
    connect(this,&QPushButton::clicked,this,&AttachMenuButton::attachFilesRequested);
#else
    connect(this, &QPushButton::clicked, this, &AttachMenuButton::showMenuUpward);
#endif

    applyStyle();
    retranslate();
}

void AttachMenuButton::applyStyle()
{
    setStyleSheet(style.getStylesheet(BUTTON_STYLE_PATH, settings));
    setOnline(property("online").toString() != QStringLiteral("false"));
    style.applyThemeToMenu(menu);
    if (attachAction && attachAction->menu()) {
        style.applyThemeToMenu(attachAction->menu());
    }
}

void AttachMenuButton::setOnline(bool online)
{
    setProperty("online", online ? "true" : "false");
    ChatControlAppearance::applyIcon(this, style, settings, online ? QStringLiteral("fileButton.svg") : QStringLiteral("fileButtonOff.svg"), 22, 32);
}

void AttachMenuButton::retranslate()
{
#ifdef Q_OS_ANDROID
    setToolTip(tr("发送文件"));return;
#endif
    const QString shortcut = screenshotAction->shortcut().toString(QKeySequence::NativeText);
    setToolTip(tr("附件；截图（%1）").arg(shortcut));
    screenshotAction->setText(tr("截图"));
    screenshotAction->setToolTip(tr("截图（%1）").arg(shortcut));
    attachAction->setText(tr("附件"));
    filesAction->setText(tr("发送文件"));
    folderAction->setText(tr("发送文件夹"));
}

bool AttachMenuButton::eventFilter(QObject* watched, QEvent* event)
{
    if (attachAction && watched == attachAction->menu() && event->type() == QEvent::Show) {
        QMenu* subMenu = attachAction->menu();
        subMenu->adjustSize();
        const QSize subSz = subMenu->size();
        int x = menu->x() - subSz.width();
        int y = subMenu->y();
        if (QScreen* scr = screen()) {
            const QRect geo = scr->availableGeometry();
            x = qBound(geo.left(), x, geo.right() - subSz.width() + 1);
            y = qBound(geo.top(), y, geo.bottom() - subSz.height() + 1);
        }
        subMenu->move(x, y);
    }
    return QPushButton::eventFilter(watched, event);
}

void AttachMenuButton::showMenuUpward()
{
    // 任何主题下菜单都保持清晰可读
    style.applyThemeToMenu(menu);
    if (attachAction && attachAction->menu()) {
        style.applyThemeToMenu(attachAction->menu());
    }

    // 先量好尺寸再定位：菜单底边贴按钮顶边、右边对齐按钮右边向内展开
    menu->adjustSize();
    const QSize sz = menu->size();
    QPoint pos = mapToGlobal(QPoint(width() - sz.width(), -sz.height()));

    // 钳制在当前屏幕可用区域内：左右不越界，上方空间不够就贴屏幕顶边
    if (QScreen* scr = screen()) {
        const QRect geo = scr->availableGeometry();
        pos.setX(qBound(geo.left(), pos.x(), geo.right() - sz.width() + 1));
        pos.setY(qBound(geo.top(), pos.y(), geo.bottom() - sz.height() + 1));
    }

    menu->popup(pos);
}
