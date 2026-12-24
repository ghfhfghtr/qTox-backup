/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "composerheightcontroller.h"
#include "chattextedit.h"
#include "src/widget/style.h"
#include "src/persistence/errorlogpath.h"
#include "src/core/toxpk.h"
#include "src/core/conferenceid.h"
#include <QCryptographicHash>
#include <QCursor>
#include <QDir>
#include <QEvent>
#include <QFontMetrics>
#include <QLayout>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QSplitterHandle>
#include <QScopedValueRollback>

namespace {
QList<ComposerHeightController*> controllers;
}

ComposerHeightController::ComposerHeightController(QWidget* host_, QSplitter* splitter_,
    QWidget* container_, ChatTextEdit* editor_, QWidget* replyBar_, Style& style_,
    const QString& appDataDirectory, const ToxPk& account, const ChatId& conversation)
    : QObject(host_), host(host_), container(container_), replyBar(replyBar_),
      splitter(splitter_), editor(editor_), style(style_),
      preferencesPath(QDir(appDataDirectory).filePath(QStringLiteral("inputheight.ini")))
{
    // 账号、会话类型及永久标识共同隔离，重命名或群编号变化不影响记忆。
    const QByteArray kind = dynamic_cast<const ToxPk*>(&conversation) ? "friend/"
        : dynamic_cast<const ConferenceId*>(&conversation) ? "group/" : "chat/";
    const QByteArray scope = account.getByteArray() + '/' + kind + conversation.getByteArray();
    preferenceKey = QStringLiteral("conversations/%1/expanded").arg(
        QString::fromLatin1(QCryptographicHash::hash(scope, QCryptographicHash::Sha256).toHex()));
    QSettings preferences(preferencesPath, QSettings::IniFormat);
    // 不继承旧的全局展开值，否则所有尚未设置的会话仍会一起展开。
    expanded = preferences.value(preferenceKey, false).toBool();
    controllers.append(this);
    button = new QPushButton(host);
    button->setObjectName(QStringLiteral("composerExpandButton"));
    button->setFocusPolicy(Qt::NoFocus);
    button->setCursor(Qt::PointingHandCursor);
    button->hide();
    connect(button, &QPushButton::clicked, this, &ComposerHeightController::toggleExpanded);
    for (QWidget* widget : {host.data(), container.data(), replyBar.data(),
                            static_cast<QWidget*>(splitter.data()), static_cast<QWidget*>(editor.data())})
        widget->installEventFilter(this);
    // 隐藏分隔条仍可能有隐式拖拽热区；统一吞掉其鼠标操作。
    if (auto* handle = splitter->handle(1)) {
        handle->setCursor(Qt::ArrowCursor);
        handle->installEventFilter(this);
    }
    connect(editor, &ChatTextEdit::contentHeightChanged, this, [this](int height) {
        contentHeight = height;
        if (!updating) refresh();
    });
    connect(&style, &Style::themeReload, this, [this] {
        style.applyComposerExpandButton(button, expanded);
        queueRefresh();
    });
    hoverTimer.setInterval(100);
    connect(&hoverTimer, &QTimer::timeout, this, &ComposerHeightController::updateHover);
    if (host->isVisible()) hoverTimer.start();
    style.applyComposerExpandButton(button, expanded);
    editor->forceResizeToContent();
    queueRefresh();
}

ComposerHeightController::~ComposerHeightController()
{
    controllers.removeAll(this);
}

void ComposerHeightController::queueRefresh()
{
    if (queued) return;
    queued = true;
    QTimer::singleShot(0, this, [this] { queued = false; refresh(); });
}

void ComposerHeightController::refresh()
{
    QWidget* currentHost = host.data();
    QWidget* currentContainer = container.data();
    QWidget* currentReply = replyBar.data();
    QSplitter* currentSplitter = splitter.data();
    ChatTextEdit* currentEditor = editor.data();
    QPushButton* currentButton = button.data();
    if (updating || !currentHost || !currentContainer || !currentReply || !currentSplitter
        || !currentEditor || !currentButton || !currentHost->isVisible()) return;
    const QScopedValueRollback<bool> guard(updating, true);
    const qreal scale = Style::uiScaleFactor();
    const int line = QFontMetrics(currentEditor->font()).lineSpacing();
    const int base = qMax(currentContainer->minimumHeight(), currentEditor->minimumHeight());
    const int singleLine = currentEditor->minimumHeight() + 2;
#ifdef Q_OS_ANDROID
    const int textHeight = base + qBound(0, contentHeight - singleLine, line * 3);
#else
    const int textHeight = expanded ? qMax(base + line * 8, qRound(200 * scale))
                                    : base + qMax(0, contentHeight - singleLine);
#endif
    const int reply = currentReply->isHidden() ? 0
        : (currentReply->height() > 0 ? currentReply->height() : currentReply->sizeHint().height());
    QWidget* footer = currentSplitter->widget(1);
    if (!footer || !footer->layout()) return;
    const auto margins = footer->layout()->contentsMargins();
    const int desired = textHeight + reply + margins.top() + margins.bottom();
    const auto sizes = currentSplitter->sizes();
    if (sizes.size() == 2) {
        const int total = sizes[0] + sizes[1];
        // 小窗口优先保留消息区，偏好本身不因临时空间不足被覆盖。
        const int maximum = qMax(base + reply, qMin(qRound(total * .6), total - qRound(60 * scale)));
        const int target = qBound(base + reply, desired, maximum);
        if (sizes[1] != target) currentSplitter->setSizes({qMax(0, total - target), target});
    }
    const QPoint center = currentContainer->mapTo(currentHost, QPoint(currentContainer->width() / 2, 0));
    currentButton->move(qBound(0, center.x() - currentButton->width() / 2, qMax(0, currentHost->width() - currentButton->width())),
                       qBound(0, center.y() - currentButton->height() + 1, qMax(0, currentHost->height() - currentButton->height())));
    currentButton->raise();
    updateHover();
}

void ComposerHeightController::updateHover()
{
#ifdef Q_OS_ANDROID
    if(button)button->hide();return;
#endif
    QWidget* currentHost = host.data();
    QWidget* currentContainer = container.data();
    QPushButton* currentButton = button.data();
    if (!currentHost || !currentContainer || !currentButton) return;
    const QPoint center = currentContainer->mapTo(currentHost, QPoint(currentContainer->width() / 2, 0));
    const qreal scale = Style::uiScaleFactor();
    const int width = qRound(96 * scale);
    const int topExtent = qRound(36 * scale);
    const int bottomExtent = qRound(16 * scale);
    const QRect area(center.x() - width / 2, center.y() - topExtent, width, topExtent + bottomExtent);
    currentButton->setVisible(currentHost->isVisible() && area.contains(currentHost->mapFromGlobal(QCursor::pos())));
}

void ComposerHeightController::toggleExpanded()
{
    const bool next = !expanded;
    QSettings preferences(preferencesPath, QSettings::IniFormat);
    preferences.setValue(preferenceKey, next);
    preferences.remove(QStringLiteral("expanded"));
    preferences.remove(QStringLiteral("pinned"));
    preferences.remove(QStringLiteral("height"));
    preferences.sync();
    qtoxDiagnosticEvent("输入框", "切换展开状态", QStringLiteral("会话=%1 展开=%2 保存成功=%3")
        .arg(preferenceKey.section(QLatin1Char('/'), 1, 1).left(12))
        .arg(next).arg(preferences.status() == QSettings::NoError), 1000,
        preferences.status() != QSettings::NoError);
    for (auto* controller : controllers) {
        if (controller->preferencesPath != preferencesPath || controller->preferenceKey != preferenceKey) continue;
        controller->expanded = next;
        controller->style.applyComposerExpandButton(controller->button, next);
        controller->refresh();
    }
}

bool ComposerHeightController::eventFilter(QObject* watched, QEvent* event)
{
    if (splitter && watched == splitter->handle(1)
        && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove
            || event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick)) return true;
    if (watched == host && event->type() == QEvent::Show) hoverTimer.start();
    if (watched == host && event->type() == QEvent::Hide) {
        hoverTimer.stop();
        if (button) button->hide();
    }
    if (watched == replyBar && (event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
        refresh();
        return QObject::eventFilter(watched, event);
    }
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show
        || event->type() == QEvent::Hide || event->type() == QEvent::LayoutRequest) queueRefresh();
    return QObject::eventFilter(watched, event);
}
