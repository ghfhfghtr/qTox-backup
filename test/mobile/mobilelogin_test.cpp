/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/mobile/mobileloginform.h"
#include <QtTest>
#include "src/widget/mobile/mobileaccountbutton.h"
#include "src/persistence/smileypack.h"
#include "src/persistence/ismileysettings.h"
#include "src/widget/mobile/mobileemojipicker.h"
#include "src/widget/mobile/mobileholdbutton.h"
#include "src/widget/mobile/mobilenavigationbutton.h"
#include "src/widget/mobile/mobilekeyboardavoidance.h"
#include "src/widget/mobile/mobilescroll.h"
#include "src/widget/mobile/mobiledialogbuttons.h"
#include "src/widget/mobile/mobilecontacts.h"
#include "src/core/bootstrapdnscache.h"
#include "src/net/bootstrapaddress.h"
#include "src/widget/style.h"
#include "src/platform/camera/mobileframerotation.h"
#include <QListWidget>
#include <QListView>
#include "src/widget/mobile/mobilefileexport.h"
#include "src/widget/mobile/mobilecombopopup.h"
#include <QTemporaryDir>
#include <QDialog>
#include "src/widget/tool/firstframereveal.h"
#include "src/persistence/profilelockset.h"
#include "src/widget/mobile/mobilesettings.h"
#include <QVBoxLayout>
#include "src/widget/mobile/mobilelayout.h"
#include <QComboBox>
#include <QFontDatabase>
#include <QLineEdit>
#include <QSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollEvent>
#include <QScrollBar>
#include <QStackedWidget>
void qtoxDiagnosticEvent(const QString&, const QString&, const QString&, int, bool) {}
// The standalone mobile layout test does not link the full application style.
void Style::applyInvitationBannerStyle(QPushButton*) {}
class EmptySmileySettings:public QObject,public ISmileySettings {
 Q_OBJECT
public:
 QString getSmileyPack()const override{return QStringLiteral("/missing-mobile-smileys/emoticons.xml");}
 SIGNAL_IMPL(EmptySmileySettings,smileyPackChanged,const QString& name)
};
class MobileLoginTest:public QObject {
 Q_OBJECT
private slots:
 void longPagesAndListsScroll(){
  QScrollArea page;auto* content=new QWidget;auto* column=new QVBoxLayout(content);
  for(int i=0;i<25;++i){auto* button=new QPushButton(QString::number(i));button->setMinimumHeight(44);column->addWidget(button);}
  page.setWidget(content);MobileScroll::adapt(&page);page.resize(360,300);page.show();QTest::qWait(30);
  QVERIFY(QScroller::hasScroller(page.viewport()));QVERIFY(page.verticalScrollBar()->maximum()>500);
  QScroller::scroller(page.viewport())->scrollTo(QPointF(0,page.verticalScrollBar()->maximum()),0);QTest::qWait(30);
  QVERIFY(page.verticalScrollBar()->value()>0);QSignalSpy clicked(qobject_cast<QPushButton*>(column->itemAt(24)->widget()),&QPushButton::clicked);
  QTest::mouseClick(column->itemAt(24)->widget(),Qt::LeftButton);QCOMPARE(clicked.count(),1);
  MobileScroll::adapt(&page);QCOMPARE(page.findChildren<QScroller*>().size(),1);
  QListWidget list;for(int i=0;i<80;++i)list.addItem(QString::number(i));MobileScroll::adapt(&list);list.resize(360,200);list.show();QTest::qWait(30);
  QCOMPARE(list.verticalScrollMode(),QAbstractItemView::ScrollPerPixel);QVERIFY(list.verticalScrollBar()->maximum()>0);
  QScroller::scroller(list.viewport())->scrollTo(QPointF(0,list.verticalScrollBar()->maximum()),0);QTest::qWait(30);QVERIFY(list.verticalScrollBar()->value()>0);
 }
 void dialogButtonsAndFloatingControlsStayInside(){
  QDialog dialog;dialog.resize(300,180);auto* box=new QVBoxLayout(&dialog);auto* button=new QPushButton(QStringLiteral("确认"));box->addWidget(button);
  button->setMinimumSize(220,90);MobileDialogButtons::adapt(button);dialog.show();QTest::qWait(20);
  QVERIFY2(button->height()>=36,qPrintable(QStringLiteral("button=%1x%2 min=%3 max=%4 hint=%5").arg(button->width()).arg(button->height()).arg(button->minimumHeight()).arg(button->maximumHeight()).arg(button->sizeHint().height())));QVERIFY(button->height()<=48);QVERIFY(button->width()<=160);
  QDialog forward; forward.resize(300, 400); auto* vertical=new QVBoxLayout(&forward);
  vertical->addStretch(); auto* row=new QHBoxLayout;
  for (const QString& text : {QStringLiteral("All"), QStringLiteral("Clear selection"), QStringLiteral("Next")}) {
   auto* item=new QPushButton(text); item->setStyleSheet(QStringLiteral("QPushButton { min-height: 60px; padding: 12px; }")); row->addWidget(item);
  }
  auto* footer=MobileDialogButtons::wrapRow(row); vertical->addWidget(footer);
  MobileDialogButtons::prepare(&forward); forward.show(); QTest::qWait(30);
  for (auto* item:footer->findChildren<QPushButton*>()) {
   QVERIFY2(footer->rect().contains(QRect(item->mapTo(footer,QPoint()),item->size())),"button clipped by footer");
   QVERIFY(item->height()>=36 && item->height()<=48);
  }
  QWidget owner;owner.resize(320,200);QWidget viewport(&owner);viewport.setGeometry(0,0,320,200);QPushButton back(&owner);back.setFixedSize(70,70);
  MobileScroll::placeFloatingButton(&owner,&viewport,&back,8);QVERIFY(viewport.geometry().contains(back.geometry()));QCOMPARE(back.geometry().right(),311);QCOMPARE(back.geometry().bottom(),191);
 }
 void mobileNavigationAndKeyboard(){
  MobileNavigationButton back;back.show();QSignalSpy clicked(&back,&QPushButton::clicked);
  QTest::mouseClick(&back,Qt::LeftButton,Qt::NoModifier,QPoint(3,22));QCOMPARE(clicked.count(),1);QCOMPARE(back.size(),QSize(44,44));
  QCOMPARE(MobileKeyboardAvoidance::overlap(800,QRectF(0,500,400,300),true),300);
  QCOMPARE(MobileKeyboardAvoidance::overlap(500,QRectF(0,500,400,300),true),0);
  QCOMPARE(MobileKeyboardAvoidance::overlap(800,QRectF(0,500,400,300),false),0);
 }
 void holdToTalkReleaseAndCancel(){
  MobileHoldButton hold;hold.resize(240,52);hold.show();int starts=0,ends=0;bool send=true;
  hold.begin=[&]{++starts;};hold.finish=[&](bool accepted){++ends;send=accepted;};
  QTest::mousePress(&hold,Qt::LeftButton);QVERIFY(hold.holding());QTest::qWait(420);QTest::mouseRelease(&hold,Qt::LeftButton);QCOMPARE(starts,1);QCOMPARE(ends,1);QVERIFY(send);QVERIFY(!hold.holding());
  QTest::mousePress(&hold,Qt::LeftButton);QTest::mouseRelease(&hold,Qt::LeftButton);QVERIFY(!send);QCOMPARE(ends,2);
  QTest::mousePress(&hold,Qt::LeftButton);QTest::qWait(420);QTest::mouseRelease(&hold,Qt::LeftButton,Qt::NoModifier,QPoint(100,-80));QVERIFY(!send);QCOMPARE(ends,3);
  QTest::mousePress(&hold,Qt::LeftButton);hold.hide();QVERIFY(!hold.holding());QVERIFY(!send);QCOMPARE(ends,4);
 }
 void actionMenuUsesThemePalette(){
  QWidget root;root.resize(390,700);QPushButton anchor(&root);anchor.setGeometry(300,0,44,44);QPalette colors;colors.setColor(QPalette::Base,QColor("#251c3d"));colors.setColor(QPalette::Text,QColor("#ded4f0"));colors.setColor(QPalette::Highlight,QColor("#63b8c0"));anchor.setPalette(colors);root.show();
  MobileComboPopup::openActions(&anchor,{QStringLiteral("添加好友")},[](int){});QTest::qWait(10);
  auto* list=root.findChild<QListView*>(QStringLiteral("mobileComboList"));QVERIFY(list);QCOMPARE(list->palette().color(QPalette::Text),colors.color(QPalette::Text));QCOMPARE(list->palette().color(QPalette::Base),colors.color(QPalette::Base));
 }
 void darkActionMenuRepairsUnreadableText(){
  QWidget root;root.resize(390,700);QPushButton anchor(&root);anchor.setGeometry(20,20,44,44);
  QPalette colors;colors.setColor(QPalette::Base,QColor("#08111e"));colors.setColor(QPalette::Text,QColor("#10151b"));colors.setColor(QPalette::Highlight,QColor("#327bce"));anchor.setPalette(colors);root.show();
  MobileComboPopup::openActions(&anchor,{QStringLiteral("创建分组")},[](int){});QTest::qWait(10);
  auto* list=root.findChild<QListView*>(QStringLiteral("mobileComboList"));QVERIFY(list);
  QVERIFY(list->palette().color(QPalette::Text).lightnessF()-list->palette().color(QPalette::Base).lightnessF()>0.4);
 }
 void missingSmileyResourcesKeepMessages(){
  EmptySmileySettings settings;SmileyPack pack(settings);
  for(const auto& message:{QStringLiteral("hello world"),QStringLiteral("乡村风格"),QStringLiteral("中文 English 😀 <b> &amp;")})QCOMPARE(pack.smileyfied(message),message);
 }
 void phoneEmojiInsertsWithoutDesktopResources(){
  QWidget root;root.resize(390,700);QPushButton anchor(&root);anchor.setGeometry(30,640,44,44);root.show();QString selected;
  MobileEmojiPicker::open(&anchor,root.palette(),[&](const QString& value){selected=value;});
  QPushButton* emoji=nullptr;for(auto* button:root.findChildren<QPushButton*>())if(button->text()==QStringLiteral("😀"))emoji=button;
  QVERIFY(emoji);emoji->click();QCOMPARE(selected,QStringLiteral("😀"));
 }
 void filterButtonsKeepCapsuleCorners(){
  MobileContacts contacts;contacts.resize(390,700);QPalette colors;colors.setColor(QPalette::Window,QColor("#101522"));colors.setColor(QPalette::Base,QColor("#252e40"));colors.setColor(QPalette::Text,Qt::white);colors.setColor(QPalette::Highlight,QColor("#29a0a0"));colors.setColor(QPalette::HighlightedText,Qt::white);contacts.applyColors(colors);contacts.show();QTest::qWait(30);
  QPushButton* selected=nullptr;for(auto* button:contacts.findChildren<QPushButton*>())if(button->isChecked())selected=button;
  QVERIFY(selected);QVERIFY(selected->height()<=40);const auto image=selected->grab().toImage();
  QVERIFY(image.pixelColor(0,0)!=image.pixelColor(image.width()/2,3));
 }
 void contactFilterOrderAndSelection(){
  MobileContacts contacts;contacts.resize(390,700);contacts.show();QTest::qWait(20);
  QVector<QPushButton*> filters;for(auto* b:contacts.findChildren<QPushButton*>())if(b->isCheckable())filters.push_back(b);
  std::sort(filters.begin(),filters.end(),[&](auto* a,auto* b){return a->mapTo(&contacts,QPoint()).x()<b->mapTo(&contacts,QPoint()).x();});
  QCOMPARE(filters.size(),3);QVERIFY(filters[0]->isChecked());for(auto* b:filters)QVERIFY(b->parentWidget()->rect().contains(b->geometry()));QCOMPARE(filters[0]->text(),QStringLiteral("好友"));QCOMPARE(filters[1]->text(),QStringLiteral("群组"));QCOMPARE(filters[2]->text(),QStringLiteral("全部"));
  contacts.setFilter(2);QVERIFY(filters[1]->isChecked());contacts.setFilter(1);QVERIFY(filters[0]->isChecked());
 }
 void mobileAvatarFitsAndRemainsClickable(){
  MobileAccountButton avatar;avatar.avatar=QPixmap(80,40);avatar.avatar.fill(Qt::green);avatar.statusColor=Qt::red;avatar.background=Qt::black;avatar.show();QTest::qWait(10);
  QCOMPARE(avatar.size(),QSize(44,44));QSignalSpy clicked(&avatar,&QPushButton::clicked);QTest::mouseClick(&avatar,Qt::LeftButton);QCOMPARE(clicked.count(),1);
  const auto image=avatar.grab().toImage();QVERIFY(image.pixelColor(35,35).red()>180);
 }
 void mobileInputsStayUniformAfterDesktopStyles(){
  QWidget page;auto* layout=new QHBoxLayout(&page);auto* address=new QLineEdit(&page);auto* port=new QSpinBox(&page);layout->addWidget(address);layout->addWidget(port);
  page.setStyleSheet(QStringLiteral("QLineEdit{min-height:70px;padding:20px;}QAbstractSpinBox{min-height:20px;padding:0;}"));
  MobileSettings::applyInputMetrics(&page,QApplication::palette());page.resize(390,180);page.show();QTest::qWait(20);
  QCOMPARE(address->height(),port->height());QVERIFY(address->height()<=52);QVERIFY(port->findChild<QLineEdit*>());QVERIFY(port->findChild<QLineEdit*>()->height()<port->height());
  const int expectedHeight=address->height();
  page.setStyleSheet(QStringLiteral("QLineEdit,QAbstractSpinBox { min-height:8px; max-height:12px; border: 2px solid red; }"));
  QTest::qWait(20);QCOMPARE(address->height(),expectedHeight);QCOMPARE(port->height(),expectedHeight);
 }
 void mobileDetailCapsulesKeepShapeAcrossThemes(){
  QWidget page;auto* layout=new QHBoxLayout(&page);auto* button=new QPushButton(QStringLiteral("免打扰"),&page);layout->addWidget(button);page.resize(260,100);
  const QStringList colors{QStringLiteral("#10121e"),QStringLiteral("#f5f6f7"),QStringLiteral("#1b153a"),QStringLiteral("#2a100e"),QStringLiteral("#031b19")};
  for(const auto& color:colors){button->setStyleSheet(QStringLiteral("QPushButton{background:%1;border:1px solid #8899aa;border-radius:3px;}").arg(color));MobileSettings::applyCapsuleButtonMetrics(button);page.show();QTest::qWait(10);QCOMPARE(button->height(),44);QVERIFY(button->styleSheet().contains(QStringLiteral("border-radius: 22px")));QVERIFY(button->geometry().bottom()<=page.rect().bottom());}
 }
 void actionMenuShowsFourChineseCharacters(){
  QWidget root;root.resize(390,700);QPushButton anchor(&root);anchor.setGeometry(320,10,44,44);root.show();
  MobileComboPopup::openActions(&anchor,{QStringLiteral("添加好友"),QStringLiteral("创建群组")},[](int){});QTest::qWait(20);
  auto* list=root.findChild<QListView*>(QStringLiteral("mobileComboList"));QVERIFY(list);
  QVERIFY(list->viewport()->width()>=list->fontMetrics().horizontalAdvance(QStringLiteral("添加好友"))+24);
 }
 void initTestCase(){QFontDatabase::addApplicationFont(QStringLiteral("C:/Windows/Fonts/msyh.ttc"));qApp->setFont(QFont(QStringLiteral("Microsoft YaHei"),10));}
 void responsive_data(){QTest::addColumn<QSize>("screen");QTest::newRow("small")<<QSize(320,560);QTest::newRow("phone")<<QSize(390,844);QTest::newRow("landscape")<<QSize(844,390);QTest::newRow("keyboard")<<QSize(390,300);}
 void responsive(){
  QFETCH(QSize,screen);QPalette colors;colors.setColor(QPalette::Window,QColor("#f7f8fa"));colors.setColor(QPalette::Base,QColor("#eceff1"));colors.setColor(QPalette::WindowText,QColor("#202428"));colors.setColor(QPalette::Highlight,QColor("#347e60"));
  MobileLoginForm form(colors);form.resize(screen);form.show();QTest::qWait(50);
  auto* scroll=form.findChild<QScrollArea*>();QVERIFY(scroll);QCOMPARE(form.size(),screen);QCOMPARE(scroll->horizontalScrollBar()->maximum(),0);
  QVERIFY(form.findChild<QLabel*>(QStringLiteral("mobileBrandMark")));QVERIFY(!form.findChild<QLabel*>(QStringLiteral("mobileBrandMark"))->pixmap().isNull());QVERIFY(form.loginTab->width()>screen.width()/3 || screen.width()>600);
  QVERIFY(form.create->height()>=44);QVERIFY(form.findChild<QLabel*>(QStringLiteral("mobileBrand"))->mapTo(scroll->viewport(),QPoint()).y()<screen.height()/2);QCOMPARE(form.newPassword->echoMode(),QLineEdit::Password);
  const int left=form.loginTab->mapTo(&form,form.loginTab->rect().center()).x();const int right=form.registerTab->mapTo(&form,form.registerTab->rect().center()).x();QVERIFY(qAbs((left+right)/2-scroll->viewport()->mapTo(&form,scroll->viewport()->rect().center()).x())<=2);
  form.loginTab->click();QCOMPARE(form.pages->currentIndex(),1);QVERIFY(form.loginTab->isChecked());
  form.profiles->addItem(QStringLiteral("测试账号"));form.password->setText(QStringLiteral("test-password"));
  QSignalSpy submitted(form.login,&QPushButton::clicked);form.login->click();QCOMPARE(submitted.count(),1);
  form.registerTab->click();QCOMPARE(form.pages->currentIndex(),0);form.confirmation->setFocus();QTest::qWait(50);
  scroll->ensureWidgetVisible(form.confirmation,16,24);QVERIFY(scroll->viewport()->rect().contains(form.confirmation->mapTo(scroll->viewport(),form.confirmation->rect().center())));
  if(screen==QSize(390,844)){scroll->verticalScrollBar()->setValue(0);QVERIFY(form.grab().save("C:/qtox_Build/maintenance/android-apk/mobile-login-preview.png"));}
 }
 void emojiTracksAnchor(){
  QWidget window;window.resize(390,800);QPushButton anchor(&window);anchor.setGeometry(10,420,44,44);window.show();
  MobileEmojiPicker::open(&anchor,QApplication::palette(),[](const QString&){});QTest::qWait(20);
  auto* overlay=window.findChild<QWidget*>(QStringLiteral("mobileComboOverlay"));QVERIFY(overlay);
  MobilePopupSurface* panel=nullptr;for(auto* child:overlay->findChildren<QWidget*>())if(auto* surface=dynamic_cast<MobilePopupSurface*>(child)){panel=surface;break;}QVERIFY(panel);
  QCOMPARE(panel->geometry().bottom()+1,anchor.y());
  anchor.move(10,700);QTest::qWait(30);QCOMPARE(panel->geometry().bottom()+1,anchor.y());
 }
 void keyboardResizeKeepsHorizontalLayout(){
  MobileLoginForm form(QApplication::palette());form.resize(390,844);form.show();QTest::qWait(30);
  auto* scroll=form.findChild<QScrollArea*>();QVERIFY(scroll);
  const int beforeWidth=scroll->viewport()->width();const int beforeX=form.password->mapTo(&form,QPoint()).x();const int fieldWidth=form.password->width();
  form.resize(390,420);QTest::qWait(40);
  QCOMPARE(scroll->viewport()->width(),beforeWidth);QCOMPARE(form.password->mapTo(&form,QPoint()).x(),beforeX);QCOMPARE(form.password->width(),fieldWidth);
  form.resize(390,844);QTest::qWait(30);QCOMPARE(form.password->mapTo(&form,QPoint()).x(),beforeX);
 }
 void contacts(){
  MobileContacts view;view.setFilter(0);view.resize(390,700);view.applyColors(QApplication::palette());
  MobileContacts::Entry friendRow;friendRow.key=QStringLiteral("f:one");friendRow.name=QStringLiteral("Alice");friendRow.subtitle=QStringLiteral("在线");friendRow.unread=3;
  MobileContacts::Entry groupRow;groupRow.key=QStringLiteral("g:one");groupRow.name=QStringLiteral("讨论组");groupRow.group=true;groupRow.conversation=true;
  view.setEntries({friendRow,groupRow});view.show();QTest::qWait(40);
  auto* list=view.findChild<QListWidget*>();QVERIFY(list);QCOMPARE(list->count(),2);QVERIFY(list->visualItemRect(list->item(0)).height()>=76);
  QSignalSpy opened(&view,&MobileContacts::activated);QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,list->visualItemRect(list->item(0)).center());QCOMPARE(opened.count(),1);QCOMPARE(opened.at(0).at(0).toString(),QStringLiteral("f:one"));
  view.setFriendsOnly(true);QCOMPARE(list->count(),1);auto* search=view.findChild<QLineEdit*>();search->setText(QStringLiteral("不存在"));QCOMPARE(list->count(),0);search->clear();QCOMPARE(list->count(),1);
  view.setEntries({groupRow});QCOMPARE(list->count(),0);view.setFriendsOnly(false);QCOMPARE(list->count(),1);
  friendRow.unread=0;view.setEntries({friendRow,groupRow});QCOMPARE(list->count(),1);
  view.setFriendsOnly(true);QCOMPARE(list->count(),1);QCOMPARE(list->item(0)->text(),QStringLiteral("Alice"));
  friendRow.conversation=true;friendRow.activity=100;view.setEntries({friendRow,groupRow});view.setFriendsOnly(false);QCOMPARE(list->count(),2);
 }

 void contactLongPressAndInvitations(){
  MobileContacts view;view.setFilter(0);view.resize(390,700);view.applyColors(QApplication::palette());
  MobileContacts::Entry row;row.key=QStringLiteral("f:one");row.name=QStringLiteral("Alice");row.conversation=true;row.statusColor=QColor("#00cc00");
  view.setEntries({row});view.setInvitations(2,1);view.show();QTest::qWait(40);
  auto* list=view.findChild<QListWidget*>();QVERIFY(list);QCOMPARE(list->count(),1);
  QCOMPARE(list->item(0)->data(Qt::UserRole+6).value<QColor>(),QColor("#00cc00"));
  QSignalSpy held(&view,&MobileContacts::held);QSignalSpy opened(&view,&MobileContacts::activated);
  const QPoint point=list->visualItemRect(list->item(0)).center();
  QTest::mousePress(list->viewport(),Qt::LeftButton,Qt::NoModifier,point);QTest::qWait(700);
  QTest::mouseRelease(list->viewport(),Qt::LeftButton,Qt::NoModifier,point);
  QCOMPARE(held.count(),1);QCOMPARE(opened.count(),0);QCOMPARE(held.at(0).at(0).toString(),QStringLiteral("f:one"));
  QPushButton* invite=nullptr;for(auto* button:view.findChildren<QPushButton*>())if(button->text().contains(QStringLiteral("新群聊邀请")))invite=button;
  QVERIFY(invite);QVERIFY(invite->isVisible());QSignalSpy chosen(&view,&MobileContacts::groupInvitationsClicked);invite->click();QCOMPARE(chosen.count(),1);
 }

 void bootstrapAddressSentinels(){
  QVERIFY(normalizedBootstrapAddress(QStringLiteral("NONE")).isEmpty());
  QVERIFY(normalizedBootstrapAddress(QStringLiteral(" none ")).isEmpty());
  QVERIFY(normalizedBootstrapAddress(QStringLiteral("-")).isEmpty());
  QCOMPARE(normalizedBootstrapAddress(QStringLiteral(" 2001:db8::1 ")),QStringLiteral("2001:db8::1"));
 }
 void bootstrapDnsCacheExpires(){
  BootstrapDnsCache cache;
  cache.insert(QStringLiteral("node"),QStringLiteral("192.0.2.1"),1000);
  QCOMPARE(cache.lookup(QStringLiteral("node"),1000+BootstrapDnsCache::lifetimeMs-1),QStringLiteral("192.0.2.1"));
  QVERIFY(cache.lookup(QStringLiteral("node"),1000+BootstrapDnsCache::lifetimeMs).isEmpty());
  cache.insert(QStringLiteral("node"),QStringLiteral("192.0.2.2"),400000);
  QCOMPARE(cache.lookup(QStringLiteral("node"),400001),QStringLiteral("192.0.2.2"));
  QVERIFY(cache.lookup(QStringLiteral("node"),399999).isEmpty());
 }
 void pullDownDoesNotOpenMenu(){
  MobileContacts view;view.resize(390,700);MobileContacts::Entry row;row.key=QStringLiteral("f:one");row.name=QStringLiteral("Alice");row.conversation=true;view.setEntries({row});view.show();QTest::qWait(20);
  auto* list=view.findChild<QListWidget*>();QVERIFY(list);QSignalSpy opened(&view,&MobileContacts::activated);
  QTest::mousePress(list->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(30,20));
  QTest::mouseMove(list->viewport(),QPoint(32,120),10);
  QTest::mouseRelease(list->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(32,120));
  QCOMPARE(opened.count(),0);
 }
 void draggingCancelsHeldMenu(){
  MobileContacts view;view.resize(390,700);MobileContacts::Entry row;row.key=QStringLiteral("f:one");row.name=QStringLiteral("Alice");row.conversation=true;view.setEntries({row});view.show();QTest::qWait(20);
  auto* list=view.findChild<QListWidget*>();QVERIFY(list);QSignalSpy held(&view,&MobileContacts::held);
  QObject::connect(&view,&MobileContacts::held,&view,[&view](const QString&,const QPoint&){auto* overlay=new QWidget(&view);overlay->setObjectName(QStringLiteral("mobileComboOverlay"));overlay->show();});
  QTest::mousePress(list->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(40,25));QTest::qWait(650);QCOMPARE(held.count(),1);
  auto* overlay=view.findChild<QWidget*>(QStringLiteral("mobileComboOverlay"),Qt::FindDirectChildrenOnly);QVERIFY(overlay);QVERIFY(overlay->isVisible());
  QTest::mouseMove(list->viewport(),QPoint(42,115),10);QVERIFY(!overlay->isVisible());
  QTest::mouseRelease(list->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(42,115));
 }
 void overscrollDoesNotOpenMenu(){
  MobileContacts view;view.resize(390,700);MobileContacts::Entry row;row.key=QStringLiteral("f:one");row.name=QStringLiteral("Alice");row.conversation=true;view.setEntries({row});view.show();QTest::qWait(20);
  auto* list=view.findChild<QListWidget*>();QVERIFY(list);QSignalSpy opened(&view,&MobileContacts::activated);
  QScrollEvent update(QPointF(0,0),QPointF(0,-45),QScrollEvent::ScrollUpdated);QApplication::sendEvent(list->viewport(),&update);
  QScrollEvent finish(QPointF(0,0),QPointF(0,0),QScrollEvent::ScrollFinished);QApplication::sendEvent(list->viewport(),&finish);
  QCOMPARE(opened.count(),0);
 }
 void contactGroupsVisible(){
  MobileContacts view;view.resize(390,700);view.setFriendsOnly(true);
  MobileContacts::Entry row;row.key=QStringLiteral("f:one");row.name=QStringLiteral("Alice");row.circleId=3;
  view.setGroups({{3,QStringLiteral("家人")},{4,QStringLiteral("同事")}});view.setEntries({row});view.show();QTest::qWait(20);
  auto* list=view.findChild<QListWidget*>();QVERIFY(list);QCOMPARE(list->count(),3);
  QCOMPARE(list->item(0)->text(),QStringLiteral("家人"));QCOMPARE(list->item(1)->text(),QStringLiteral("Alice"));QCOMPARE(list->item(2)->text(),QStringLiteral("同事"));
  QVERIFY(!(list->item(0)->flags() & Qt::ItemIsSelectable));
 }
 void groupCollapseAndTouchDrag(){
  MobileContacts view;view.resize(390,700);view.setFriendsOnly(true);
  MobileContacts::Entry row;row.key=QStringLiteral("f:one");row.name=QStringLiteral("Alice");row.circleId=3;
  view.setGroups({{3,QStringLiteral("家人")},{4,QStringLiteral("同事")}});view.setEntries({row});view.show();QTest::qWait(20);
  auto* list=view.findChild<QListWidget*>();QVERIFY(list);QCOMPARE(list->count(),3);
  QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,list->visualItemRect(list->item(0)).center());QCOMPARE(list->count(),2);
  QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,list->visualItemRect(list->item(0)).center());QCOMPARE(list->count(),3);
  auto* device=new QPointingDevice(QStringLiteral("test touch"),1,QInputDevice::DeviceType::TouchScreen,QPointingDevice::PointerType::Finger,QInputDevice::Capability::Position,1,0,QString(),QPointingDeviceUniqueId(),&view);
  QSignalSpy dropped(&view,&MobileContacts::friendDropped);QSignalSpy held(&view,&MobileContacts::held);
  const QPoint from=list->visualItemRect(list->item(1)).center();const QPoint to=list->visualItemRect(list->item(2)).center();
  auto touch=QTest::touchEvent(list->viewport(),device,false);
  touch.press(0,from).commit();QTest::qWait(650);touch.move(0,to).commit();touch.release(0,to).commit();
  QCOMPARE(dropped.count(),1);QCOMPARE(dropped.at(0).at(0).toString(),QStringLiteral("f:one"));QCOMPARE(dropped.at(0).at(1).toInt(),4);QCOMPARE(held.count(),0);
 }
 void touchScrollAndPullStaySeparate(){
  MobileContacts view;view.resize(390,400);view.setFriendsOnly(true);QVector<MobileContacts::Entry> rows;
  for(int i=0;i<20;++i){MobileContacts::Entry row;row.key=QStringLiteral("f:%1").arg(i);row.name=QString::number(i);rows.push_back(row);}
  view.setEntries(rows);view.show();QTest::qWait(20);auto* list=view.findChild<QListWidget*>();QVERIFY(list);
  auto* device=new QPointingDevice(QStringLiteral("test touch"),1,QInputDevice::DeviceType::TouchScreen,QPointingDevice::PointerType::Finger,QInputDevice::Capability::Position,1,0,QString(),QPointingDeviceUniqueId(),&view);
  QSignalSpy held(&view,&MobileContacts::held);QSignalSpy opened(&view,&MobileContacts::activated);
  QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(350,10));opened.clear();
  auto touch=QTest::touchEvent(list->viewport(),device,false);touch.press(0,QPoint(50,250)).commit();QTest::qWait(30);touch.move(0,QPoint(50,80)).commit();QTest::qWait(30);touch.release(0,QPoint(50,80)).commit();QTest::qWait(20);
  QVERIFY(list->verticalScrollBar()->value()>0);QCOMPARE(held.count(),0);QCOMPARE(opened.count(),0);
  list->verticalScrollBar()->setValue(0);touch.press(0,QPoint(50,40)).commit();QTest::qWait(30);touch.move(0,QPoint(50,150)).commit();QTest::qWait(30);touch.release(0,QPoint(50,150)).commit();QTest::qWait(20);
  QCOMPARE(opened.count(),0);QCOMPARE(held.count(),0);
 }
 void emptyListPullDoesNotOpenMenu(){
  MobileContacts view;view.resize(390,500);view.setFriendsOnly(true);
  MobileContacts::Entry row;row.key=QStringLiteral("f:one");row.name=QStringLiteral("Alice");row.online=true;
  view.setEntries({row});view.setFilter(2);view.show();QTest::qWait(20);
  auto* list=view.findChild<QListWidget*>();QVERIFY(list);QCOMPARE(list->count(),0);QVERIFY(list->isVisible());
  QSignalSpy opened(&view,&MobileContacts::activated);
  QTest::mousePress(list->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(30,20));
  QTest::mouseMove(list->viewport(),QPoint(32,120),10);
  QTest::mouseRelease(list->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(32,120));
  QCOMPARE(opened.count(),0);view.setFilter(0);QCOMPARE(list->count(),1);
 }
 void contactAvailabilityAndSorting(){
  MobileContacts view;view.resize(390,500);view.setFriendsOnly(true);
  MobileContacts::Entry first;first.key=QStringLiteral("f:one");first.name=QStringLiteral("Alice");first.online=true;first.activity=1;
  MobileContacts::Entry second;second.key=QStringLiteral("f:two");second.name=QStringLiteral("Bob");second.online=false;second.activity=9;
  view.setEntries({first,second});view.show();QTest::qWait(20);auto* list=view.findChild<QListWidget*>();QVERIFY(list);
  view.setFilter(1);QCOMPARE(list->count(),1);QCOMPARE(list->item(0)->text(),QStringLiteral("Alice"));
  view.setFilter(2);QCOMPARE(list->count(),1);QCOMPARE(list->item(0)->text(),QStringLiteral("Bob"));
  view.setFilter(0);view.setSortByActivity(false);QCOMPARE(list->item(0)->text(),QStringLiteral("Alice"));
  view.setSortByActivity(true);QCOMPARE(list->item(0)->text(),QStringLiteral("Bob"));
 }
 void microphoneAvailabilityColors(){
  MobileIconButton button;const QColor accent(QStringLiteral("#3377ee"));button.setVoiceAvailability(false,accent);QCOMPARE(button.foreground,QColor(QStringLiteral("#888888")));button.setVoiceAvailability(true,accent);QCOMPARE(button.foreground,accent);
 }
 void cameraFramesRotateWithDisplay(){
  QCOMPARE(MobileFrameRotation::degrees(90,0,false),90);
  QCOMPARE(MobileFrameRotation::degrees(90,90,false),0);
  QCOMPARE(MobileFrameRotation::degrees(270,90,true),0);
  const uint8_t source[]={1,2,3,0,4,5,6,0};uint8_t target[12]={};
  MobileFrameRotation::rotatePlane(source,4,3,2,target,3,90);
  QCOMPARE(int(target[0]),4);QCOMPARE(int(target[1]),1);
  QCOMPARE(int(target[3]),5);QCOMPARE(int(target[4]),2);
  QCOMPARE(int(target[6]),6);QCOMPARE(int(target[7]),3);
  std::fill(std::begin(target),std::end(target),0);
  MobileFrameRotation::rotatePlane(source,4,3,2,target,4,180);
  QCOMPARE(int(target[0]),6);QCOMPARE(int(target[1]),5);QCOMPARE(int(target[2]),4);
  QCOMPARE(int(target[4]),3);QCOMPARE(int(target[5]),2);QCOMPARE(int(target[6]),1);
  std::fill(std::begin(target),std::end(target),0);
  MobileFrameRotation::rotatePlane(source,4,3,2,target,3,270);
  QCOMPARE(int(target[0]),3);QCOMPARE(int(target[1]),6);
  QCOMPARE(int(target[3]),2);QCOMPARE(int(target[4]),5);
  QCOMPARE(int(target[6]),1);QCOMPARE(int(target[7]),4);
 }

 void contactActionsAnchorNearPress(){
  QWidget root;root.resize(390,700);QWidget list(&root);list.setGeometry(0,80,390,540);root.show();
  const QPoint pressed=list.mapToGlobal(QPoint(180,140));
  MobileComboPopup::openActionsAt(&list,pressed,{QStringLiteral("查看资料"),QStringLiteral("修改备注"),QStringLiteral("删除好友"),QStringLiteral("取消")},[](int){});
  auto* overlay=root.findChild<QWidget*>(QStringLiteral("mobileComboOverlay"));QVERIFY(overlay);
  auto* panel=overlay->findChild<QWidget*>(QStringLiteral("mobileComboPanel"));QVERIFY(panel);
  const QPoint local=overlay->mapFromGlobal(pressed);
  QVERIFY(qAbs(panel->geometry().top()-local.y())<=3 || qAbs(panel->geometry().bottom()-local.y())<=3);
  auto* rows=overlay->findChild<QListView*>(QStringLiteral("mobileComboList"));QVERIFY(rows);
  QCOMPARE(rows->model()->rowCount(),4);QCOMPARE(rows->model()->index(1,0).data().toString(),QStringLiteral("修改备注"));
  QCOMPARE(rows->model()->index(2,0).data().toString(),QStringLiteral("删除好友"));
 }

 void inlineComboSelectAndDismiss(){
  QWidget root;root.resize(390,700);
  QComboBox combo(&root);combo.setGeometry(20,60,350,48);combo.addItems({"first","second","third"});
  QPushButton action("Action",&root);action.setGeometry(20,600,120,44);
  root.show();QTest::qWait(30);MobileComboPopup::open(&combo);QTest::qWait(20);
  auto* overlay=root.findChild<QWidget*>("mobileComboOverlay");QVERIFY(overlay);QVERIFY(!overlay->isWindow());
  auto* panel=overlay->findChild<QWidget*>("mobileComboPanel");QVERIFY(panel);QVERIFY(panel->y()>=combo.y()+combo.height());
  auto* list=overlay->findChild<QListView*>();QVERIFY(list);
  const auto second=list->model()->index(1,0);QSignalSpy chosen(&combo,&QComboBox::activated);
  QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,list->visualRect(second).center());
  QTest::qWait(20);QCOMPARE(combo.currentIndex(),1);QCOMPARE(chosen.count(),1);
  QVERIFY(!root.findChild<QWidget*>("mobileComboOverlay"));
  QSignalSpy clicked(&action,&QPushButton::clicked);QTest::mouseClick(&action,Qt::LeftButton);QCOMPARE(clicked.count(),1);
  combo.move(20,640);MobileComboPopup::open(&combo);QTest::qWait(20);
  overlay=root.findChild<QWidget*>("mobileComboOverlay");QVERIFY(overlay);
  panel=overlay->findChild<QWidget*>("mobileComboPanel");QVERIFY(panel->geometry().bottom()<root.height());QVERIFY(panel->y()<combo.y());
  QTest::mouseClick(overlay,Qt::LeftButton,Qt::NoModifier,QPoint(5,5));QTest::qWait(20);
  QVERIFY(!root.findChild<QWidget*>("mobileComboOverlay"));
 }

 void actionPopupReleasesInput(){
  QWidget root;root.resize(390,700);QPushButton anchor("+",&root);anchor.setGeometry(320,10,44,44);
  int chosen=-1;root.show();QTest::qWait(20);
  MobileComboPopup::openActions(&anchor,{"Add friend","Create group"},[&](int row){chosen=row;});QTest::qWait(20);
  auto* overlay=root.findChild<QWidget*>("mobileComboOverlay");QVERIFY(overlay);auto* list=overlay->findChild<QListView*>();QVERIFY(list);
  QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,list->visualRect(list->model()->index(1,0)).center());
  QTest::qWait(20);QTRY_COMPARE(chosen,1);QVERIFY(!root.findChild<QWidget*>("mobileComboOverlay"));
  QSignalSpy clicked(&anchor,&QPushButton::clicked);QTest::mouseClick(&anchor,Qt::LeftButton);QCOMPARE(clicked.count(),1);
 }
 void archiveCopyPreservesBytes(){
  QTemporaryDir directory;QVERIFY(directory.isValid());
  const auto source=QDir(directory.path()).filePath("source.zip"),target=QDir(directory.path()).filePath("saved.zip");
  const QByteArray bytes(180000,'x');QFile input(source);QVERIFY(input.open(QIODevice::WriteOnly));QCOMPARE(input.write(bytes),qint64(bytes.size()));input.close();
  QString error;QVERIFY(MobileFileExport::copyToUrl(source,QUrl::fromLocalFile(target),error));
  QFile output(target);QVERIFY(output.open(QIODevice::ReadOnly));QCOMPARE(output.readAll(),bytes);output.close();
  QVERIFY(!MobileFileExport::copyToUrl(source+"missing",QUrl::fromLocalFile(target),error));
  QVERIFY(output.open(QIODevice::ReadOnly));QCOMPARE(output.readAll(),bytes);
  QVERIFY(!MobileFileExport::copyToUrl(source,QUrl("https://invalid.invalid/save"),error));
 }

 void singleWindowLoginRemainsInteractive(){
  QStackedWidget host;host.resize(390,700);
  QDialog login;login.setParent(&host);login.setWindowFlags(Qt::Widget);login.setWindowModality(Qt::NonModal);
  host.addWidget(&login);host.setCurrentWidget(&login);host.show();QTest::qWait(20);
  QVERIFY(!login.isWindow());QVERIFY(!QApplication::activeModalWidget());
  auto* page=new QWidget;auto* layout=new QVBoxLayout(page);auto* button=new QPushButton("Settings",page);layout->addWidget(button);host.addWidget(page);
  int completed=0;new FirstFrameReveal(page,[&]{++completed;host.removeWidget(&login);},true);
  host.setCurrentWidget(page);QTest::qWait(40);QCOMPARE(completed,1);QVERIFY(!QApplication::activeModalWidget());
  QSignalSpy clicked(button,&QPushButton::clicked);QTest::mouseClick(button,Qt::LeftButton);QCOMPARE(clicked.count(),1);
 }

 void childPaintCompletesLoginHandoff(){
  QWidget root;root.resize(390,700);auto* layout=new QVBoxLayout(&root);layout->setContentsMargins(0,0,0,0);
  auto* child=new QLabel("Visible mobile surface",&root);child->setAutoFillBackground(true);layout->addWidget(child);
  int completed=0;new FirstFrameReveal(&root,[&completed]{++completed;},true);
  QCOMPARE(completed,0);root.show();QTest::qWait(40);QCOMPARE(completed,1);
  child->repaint();QTest::qWait(20);QCOMPARE(completed,1);
 }

 void independentAccountLocks(){
  QTemporaryDir directory;QVERIFY(directory.isValid());ProfileLockSet locks;
  QVERIFY(locks.lock(directory.path(),"first"));QVERIFY(locks.lock(directory.path(),"second"));
  QVERIFY(locks.verify(directory.path(),"first"));QVERIFY(locks.verify(directory.path(),"second"));
  QLockFile external(QDir(directory.path()).filePath("first.lock"));QVERIFY(!external.tryLock());
  locks.unlock(directory.path(),"second");QVERIFY(locks.owns(directory.path(),"first"));QVERIFY(!locks.owns(directory.path(),"second"));
  QVERIFY(!external.tryLock());
  QVERIFY(locks.lock(directory.path(),"second"));locks.unlock(directory.path(),"second");
  QVERIFY(locks.verify(directory.path(),"first"));locks.unlock(directory.path(),"first");QVERIFY(external.tryLock());
 }

 void mobileSettingsScroll(){
  QWidget page;page.resize(390,600);auto* layout=new QVBoxLayout(&page);
  auto* scroll=new QScrollArea(&page);layout->addWidget(scroll);
  auto* content=new QWidget;content->setMinimumHeight(1600);scroll->setWidget(content);
  auto* desktopOption=new QPushButton("Desktop",content);desktopOption->setObjectName("cbAutorun");
  auto* mobileOption=new QPushButton("Privacy",content);mobileOption->setObjectName("notify");
  MobileSettings::adapt(&page);page.show();QTest::qWait(40);
  QVERIFY(QScroller::hasScroller(scroll->viewport()));
  QVERIFY(scroll->verticalScrollBar()->maximum()>0);
  scroll->verticalScrollBar()->setValue(300);QCOMPARE(scroll->verticalScrollBar()->value(),300);
  QVERIFY(desktopOption->isHidden());QVERIFY(!mobileOption->isHidden());
 }

 void hiddenDesktopPageDoesNotWidenPhone(){
  QWidget phone;auto* layout=new QVBoxLayout(&phone);layout->setContentsMargins(0,0,0,0);auto* stack=new QStackedWidget(&phone);layout->addWidget(stack);
  auto* desktop=new QWidget;desktop->setMinimumWidth(900);stack->addWidget(desktop);
  auto* contacts=new MobileContacts;stack->addWidget(contacts);stack->setCurrentWidget(contacts);
  MobileLayout::constrainToParent(&phone);MobileLayout::constrainToParent(stack);
  phone.resize(390,700);phone.show();QTest::qWait(50);
  QCOMPARE(phone.width(),390);QCOMPARE(stack->width(),390);QCOMPARE(contacts->width(),390);
  auto* search=contacts->findChild<QLineEdit*>();QVERIFY(search->mapTo(&phone,search->rect().bottomRight()).x()<390);
 }

};
QTEST_MAIN(MobileLoginTest)
#include "mobilelogin_test.moc"
