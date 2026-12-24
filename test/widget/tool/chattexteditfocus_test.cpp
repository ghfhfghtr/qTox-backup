/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/tool/chattextedit.h"
#include "src/widget/windowgeometrycontroller.h"
#include <QApplication>
#include <QLineEdit>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QTest>

class TestChatTextEditFocus : public QObject
{
    Q_OBJECT
private slots:
    void inactiveAccountCannotTakeFocus();
    void automaticRestorePreservesOtherEditor();
    void notificationShowPreservesForegroundCursor();
};

void TestChatTextEditFocus::inactiveAccountCannotTakeFocus()
{
    QWidget first;
    QWidget second;
    auto* firstLayout = new QVBoxLayout(&first);
    auto* secondLayout = new QVBoxLayout(&second);
    auto* current = new ChatTextEdit(&first);
    auto* background = new ChatTextEdit(&second);
    firstLayout->addWidget(current);
    secondLayout->addWidget(background);
    first.show();
    second.show();
    QCoreApplication::processEvents();
    QApplication::setActiveWindow(&first);
    QVERIFY(current->requestInputFocus());
    current->setPlainText("abcd");
    auto cursor = current->textCursor();
    cursor.setPosition(2);
    current->setTextCursor(cursor);
    QVERIFY(!background->requestInputFocus());
    QCOMPARE(QApplication::focusWidget(), current);
    QCOMPARE(current->textCursor().position(), 2);
    QTest::keyClicks(QApplication::focusWidget(), "x");
    QCOMPARE(current->toPlainText(), QString("abxcd"));
    QVERIFY(background->toPlainText().isEmpty());
    // 用户手动切换账号后，另一个账号仍能正常获得输入焦点。
    QApplication::setActiveWindow(&second);
    QVERIFY(background->requestInputFocus());
    QVERIFY(!current->requestInputFocus());
    QCOMPARE(QApplication::focusWidget(), background);
}

void TestChatTextEditFocus::automaticRestorePreservesOtherEditor()
{
    QWidget window;
    auto* layout = new QVBoxLayout(&window);
    auto* search = new QLineEdit(&window);
    auto* chat = new ChatTextEdit(&window);
    layout->addWidget(search);
    layout->addWidget(chat);
    window.show();
    QCoreApplication::processEvents();
    QApplication::setActiveWindow(&window);
    search->setFocus();
    QVERIFY(!chat->requestInputFocus(true));
    QCOMPARE(QApplication::focusWidget(), search);
    QVERIFY(chat->requestInputFocus());
    QCOMPARE(QApplication::focusWidget(), chat);
    chat->hide();
    search->setFocus();
    QVERIFY(!chat->requestInputFocus());
    QCOMPARE(QApplication::focusWidget(), search);
}

void TestChatTextEditFocus::notificationShowPreservesForegroundCursor()
{
    QWidget currentWindow;
    auto* layout = new QVBoxLayout(&currentWindow);
    auto* input = new ChatTextEdit(&currentWindow);
    layout->addWidget(input);
    QWidget backgroundWindow;
    WindowGeometryController background(&backgroundWindow, nullptr);
    backgroundWindow.setGeometry(100, 120, 640, 520);
    background.onStartup(backgroundWindow.geometry());
    currentWindow.show();
    QCoreApplication::processEvents();
    QApplication::setActiveWindow(&currentWindow);
    QVERIFY(input->requestInputFocus());
    input->setPlainText("draft");
    auto cursor = input->textCursor();
    cursor.setPosition(2);
    input->setTextCursor(cursor);
    background.restoreForNotification();
    QCoreApplication::processEvents();
    QVERIFY(backgroundWindow.isVisible());
    QVERIFY(backgroundWindow.testAttribute(Qt::WA_ShowWithoutActivating));
    QCOMPARE(QApplication::activeWindow(), &currentWindow);
    QCOMPARE(QApplication::focusWidget(), input);
    QCOMPARE(input->textCursor().position(), 2);
    background.restoreAndActivate();
    QVERIFY(!backgroundWindow.testAttribute(Qt::WA_ShowWithoutActivating));
}

QTEST_MAIN(TestChatTextEditFocus)
#include "chattexteditfocus_test.moc"
