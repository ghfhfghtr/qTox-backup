/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/tool/combopopupfilter.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QListView>
#include <QMainWindow>
#include <QTest>
#include <QVBoxLayout>

class TestComboPopupFilter : public QObject
{
    Q_OBJECT
private slots:
    void ordinaryWindowsAreNotPopups();
    void realComboPopupHasExactOwner();
    void showingMainWindowDoesNotQueueGeometryChanges();
};

void TestComboPopupFilter::ordinaryWindowsAreNotPopups()
{
    QDialog login;
    QComboBox profile(&login);
    profile.addItems({"A", "B"});
    profile.view(); // 创建下拉列表，复现旧过滤器会误命中的条件。
    QVERIFY(ComboPopupDownFilter::popupOwner(&login) == nullptr);
    QMainWindow main;
    QListView friends(&main);
    QVERIFY(ComboPopupDownFilter::popupOwner(&main) == nullptr);
    QWidget unrelated(&profile, Qt::Popup);
    QListView unrelatedView(&unrelated);
    unrelatedView.setModel(profile.model());
    QVERIFY(ComboPopupDownFilter::popupOwner(&unrelated) == nullptr);
}

void TestComboPopupFilter::realComboPopupHasExactOwner()
{
    QComboBox combo;
    combo.addItems({"A", "B"});
    QCOMPARE(ComboPopupDownFilter::popupOwner(combo.view()->window()), &combo);
}

void TestComboPopupFilter::showingMainWindowDoesNotQueueGeometryChanges()
{
    ComboPopupDownFilter filter;
    qApp->installEventFilter(&filter);
    QMainWindow main;
    auto* body = new QWidget;
    auto* layout = new QVBoxLayout(body);
    auto* combo = new QComboBox;
    combo->addItems({"A", "B"});
    combo->view();
    layout->addWidget(combo);
    layout->addWidget(new QListView);
    main.setCentralWidget(body);
    main.resize(1030, 731);
    main.show();
    const QRect expected(main.pos(), main.size());
    QTest::qWait(80);
    QCOMPARE(QRect(main.pos(), main.size()), expected);
    main.hide();
    main.show();
    QTest::qWait(80);
    QCOMPARE(QRect(main.pos(), main.size()), expected);
    qApp->removeEventFilter(&filter);
}

QTEST_MAIN(TestComboPopupFilter)
#include "combopopupfilter_test.moc"
