/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/tool/composerheightcontroller.h"
#include "src/widget/tool/chattextedit.h"
#include "src/widget/style.h"
#include "src/core/toxpk.h"
#include "src/core/conferenceid.h"
#include <QApplication>
#include <QCursor>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QSplitter>
#include <QSplitterHandle>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QtTest>

namespace {
struct Composer {
    QWidget host;
    QSplitter* splitter = new QSplitter(Qt::Vertical, &host);
    QWidget* foot = new QWidget;
    QWidget* container = new QWidget;
    QWidget* reply = new QWidget;
    ChatTextEdit* editor = new ChatTextEdit;
    ComposerHeightController* controller;
    Composer(Style& style, const QString& directory,
             const ChatId& conversation = ToxPk(QByteArray(ToxPk::size, 'p')),
             const ToxPk& account = ToxPk(QByteArray(ToxPk::size, 'a')))
    {
        host.resize(620, 700);
        auto* layout = new QVBoxLayout(&host);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(splitter);
        splitter->addWidget(new QWidget);
        splitter->addWidget(foot);
        splitter->setHandleWidth(0);
        splitter->setChildrenCollapsible(false);
        auto* footer = new QVBoxLayout(foot);
        footer->setContentsMargins(0, 0, 6, 6);
        footer->setSpacing(0);
        reply->setFixedHeight(40);
        reply->hide();
        footer->addWidget(reply);
        auto* input = new QVBoxLayout(container);
        input->setContentsMargins(0, 0, 0, 0);
        input->addWidget(editor);
        footer->addWidget(container, 1);
        splitter->setSizes({640, 50});
        controller = new ComposerHeightController(&host, splitter, container, editor, reply, style,
                                                 directory, account, conversation);
        host.show();
        QCoreApplication::processEvents();
    }
    int height() const { return splitter->sizes().value(1); }
    QPushButton* button() const { return host.findChild<QPushButton*>(QStringLiteral("composerExpandButton")); }
};
}

class TestComposerHeight : public QObject
{
    Q_OBJECT
private slots:
    void singleLineIsVerticallyCentered();
    void textGrowsWrapsAndShrinks();
    void expandPersistsPerConversation();
    void accountsAndConversationTypesAreIsolated();
    void oldGlobalPreferenceDoesNotExpandOtherChats();
    void replyAndWindowResizeDoNotChangePreference();
    void hoverAndDragRules();
    void scaledLayoutPreservesWindowSize();
    void themedArrowScales();
};

void TestComposerHeight::textGrowsWrapsAndShrinks()
{
    QTemporaryDir directory;
    Style style;
    Composer composer(style, directory.path());
    QTest::qWait(30);
    const int base = composer.height();
    composer.editor->setPlainText(QStringLiteral("一\n二"));
    QTRY_VERIFY(composer.height() > base);
    const int twoLines = composer.height();
    composer.editor->setPlainText(QStringLiteral("一\n二\n三"));
    QTRY_VERIFY(composer.height() > twoLines);
    composer.editor->clear();
    QTRY_COMPARE(composer.height(), base);
    composer.editor->setPlainText(QString(350, QChar('x')));
    QTRY_VERIFY(composer.height() > base);
    composer.host.resize(260, 700);
    QTest::qWait(30);
    QVERIFY(composer.height() > base);
    composer.editor->setPlainText(QString(5000, QChar('x')));
    QTest::qWait(30);
    QVERIFY(composer.height() < composer.host.height() * .65);
    composer.editor->clear();
    QTRY_COMPARE(composer.height(), base);
}

void TestComposerHeight::expandPersistsPerConversation()
{
    QTemporaryDir directory;
    Style style;
    int expandedHeight = 0;
    {
        Composer first(style, directory.path()), second(style, directory.path());
        Composer other(style, directory.path(), ToxPk(QByteArray(ToxPk::size, 'q')));
        const int otherHeight = other.height();
        const int base = first.height();
        first.button()->click();
        QTRY_VERIFY(first.controller->isExpanded() && second.controller->isExpanded());
        QVERIFY(!other.controller->isExpanded());
        QCOMPARE(other.height(), otherHeight);
        QTRY_VERIFY(first.height() > base);
        expandedHeight = first.height();
        first.editor->setPlainText(QStringLiteral("一\n二\n三"));
        first.editor->clear();
        QTRY_COMPARE(first.height(), expandedHeight);
    }
    Composer restarted(style, directory.path());
    Composer otherRestarted(style, directory.path(), ToxPk(QByteArray(ToxPk::size, 'q')));
    QVERIFY(restarted.controller->isExpanded());
    QVERIFY(!otherRestarted.controller->isExpanded());
    QTRY_COMPARE(restarted.height(), expandedHeight);
    restarted.button()->click();
    QVERIFY(!restarted.controller->isExpanded());
    QTRY_VERIFY(restarted.height() < expandedHeight);
    otherRestarted.button()->click();
    QVERIFY(otherRestarted.controller->isExpanded());
    QVERIFY(!restarted.controller->isExpanded());
    Composer firstAgain(style, directory.path());
    Composer otherAgain(style, directory.path(), ToxPk(QByteArray(ToxPk::size, 'q')));
    QVERIFY(!firstAgain.controller->isExpanded());
    QVERIFY(otherAgain.controller->isExpanded());
}

void TestComposerHeight::accountsAndConversationTypesAreIsolated()
{
    QTemporaryDir directory;
    Style style;
    const ToxPk peer(QByteArray(ToxPk::size, 'p'));
    const ConferenceId group(peer.getByteArray());
    const ToxPk otherAccount(QByteArray(ToxPk::size, 'z'));
    Composer friendChat(style, directory.path(), peer);
    Composer groupChat(style, directory.path(), group);
    Composer secondAccount(style, directory.path(), peer, otherAccount);
    groupChat.button()->click();
    QVERIFY(groupChat.controller->isExpanded());
    QVERIFY(!friendChat.controller->isExpanded());
    QVERIFY(!secondAccount.controller->isExpanded());
    secondAccount.button()->click();
    QVERIFY(secondAccount.controller->isExpanded());
    QVERIFY(!friendChat.controller->isExpanded());
    Composer groupRestarted(style, directory.path(), group);
    Composer accountRestarted(style, directory.path(), peer, otherAccount);
    QVERIFY(groupRestarted.controller->isExpanded());
    QVERIFY(accountRestarted.controller->isExpanded());
    groupRestarted.button()->click();
    QVERIFY(!groupChat.controller->isExpanded());
    QVERIFY(secondAccount.controller->isExpanded());
}

void TestComposerHeight::oldGlobalPreferenceDoesNotExpandOtherChats()
{
    QTemporaryDir directory;
    Style style;
    QSettings saved(directory.filePath("inputheight.ini"), QSettings::IniFormat);
    saved.setValue("expanded", true);
    saved.setValue("pinned", true);
    saved.setValue("height", 300);
    saved.sync();
    Composer first(style, directory.path());
    Composer other(style, directory.path(), ToxPk(QByteArray(ToxPk::size, 'q')));
    QVERIFY(!first.controller->isExpanded());
    QVERIFY(!other.controller->isExpanded());
    first.button()->click();
    QVERIFY(first.controller->isExpanded());
    QVERIFY(!other.controller->isExpanded());
    Composer newChat(style, directory.path(), ToxPk(QByteArray(ToxPk::size, 'n')));
    QVERIFY(!newChat.controller->isExpanded());
}

void TestComposerHeight::replyAndWindowResizeDoNotChangePreference()
{
    QTemporaryDir directory;
    Style style;
    Composer composer(style, directory.path());
    composer.button()->click();
    QTest::qWait(30);
    const int expanded = composer.height();
    composer.reply->show();
    QTRY_VERIFY(composer.height() > expanded);
    composer.reply->hide();
    QTRY_COMPARE(composer.height(), expanded);
    composer.host.resize(620, 350);
    QTest::qWait(30);
    QVERIFY(composer.controller->isExpanded());
    QVERIFY(composer.splitter->sizes().value(0) >= 60);
    composer.host.resize(620, 700);
    QTRY_COMPARE(composer.height(), expanded);
}

void TestComposerHeight::hoverAndDragRules()
{
    QTemporaryDir directory;
    Style style;
    Composer composer(style, directory.path());
    QCursor::setPos(composer.host.mapToGlobal(QPoint(10, 10)));
    QTRY_VERIFY(!composer.button()->isVisible());
    const QPoint top = composer.container->mapToGlobal(QPoint(composer.container->width()/2, 0));
    QCursor::setPos(top);
    QTRY_VERIFY(composer.button()->isVisible());
    QCursor::setPos(composer.host.mapToGlobal(QPoint(10, 10)));
    QTRY_VERIFY(!composer.button()->isVisible());
    const int before = composer.height();
    auto* handle = composer.splitter->handle(1);
    QTest::mousePress(handle, Qt::LeftButton);
    QTest::mouseMove(handle, QPoint(10, -100));
    QTest::mouseRelease(handle, Qt::LeftButton);
    QCOMPARE(composer.height(), before);
}

void TestComposerHeight::scaledLayoutPreservesWindowSize()
{
    QTemporaryDir directory;
    Style style;
    Composer composer(style, directory.path());
    const QSize windowSize = composer.host.size();
    composer.button()->click();
    for (int level : {1, 6, 1}) {
        style.setUiScale(level);
        QFont font = composer.editor->font();
        font.setPixelSize(qRound(14 * Style::uiScaleFactor()));
        composer.editor->setMessageFont(font);
        QTest::qWait(30);
        QVERIFY(composer.controller->isExpanded());
        QCOMPARE(composer.host.size(), windowSize);
        QVERIFY(composer.splitter->sizes().value(0) >= 60);
    }
}

void TestComposerHeight::themedArrowScales()
{
    Style style;
    QPushButton button;
    for (int theme = 0; theme < 7; ++theme) {
        style.setThemeColor(theme, theme);
        for (int level : {1, 6}) {
            style.setUiScale(level);
            style.applyComposerExpandButton(&button, false);
            const QImage up = button.icon().pixmap(button.iconSize()).toImage();
            style.applyComposerExpandButton(&button, true);
            const QImage down = button.icon().pixmap(button.iconSize()).toImage();
            QVERIFY(!up.isNull());
            QVERIFY(up != down);
            QCOMPARE(button.width(), qRound(28 * Style::uiScaleFactor()));
            QVERIFY(button.mask().isEmpty());
        }
    }
    style.setUiScale(1);
}

void TestComposerHeight::singleLineIsVerticallyCentered()
{
    Style style;
    for (int level : {1, 6}) {
        style.setUiScale(level);
        ChatTextEdit editor;
        QFont font = editor.font();
        font.setPixelSize(qRound(16 * Style::uiScaleFactor()));
        editor.setMessageFont(font);
        editor.resize(500, qRound(44 * Style::uiScaleFactor()));
        editor.show();
        QCoreApplication::processEvents();
        const auto centered = [&] {
            const QRect cursor = editor.cursorRect();
            const int middle = editor.viewport()->mapTo(&editor, cursor.center()).y();
            return qAbs(middle - editor.height() / 2) <= 3;
        };
        QTRY_VERIFY(centered());
        editor.setPlainText(QStringLiteral("测试"));
        QTRY_VERIFY(centered());
        editor.setPlainText(QStringLiteral("第一行\n第二行"));
        editor.clear();
        QTRY_VERIFY(centered());
    }
    style.setUiScale(1);
}

QTEST_MAIN(TestComposerHeight)
#include "composerheight_test.moc"
