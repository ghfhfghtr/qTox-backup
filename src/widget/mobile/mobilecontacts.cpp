#include "mobilecapsulebutton.h"
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mobilecontacts.h"
#include "mobilescroll.h"
#include "src/widget/tool/signalbarspainter.h"
#include "src/widget/style.h"
#include <QLineEdit>
#include <QListWidget>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QStyle>
#include <QPainter>
#include <QPainterPath>
#include <QScroller>
#include <QScrollerProperties>
#include <QApplication>
#include <QTimer>
#include <QMouseEvent>
#include <QTouchEvent>
#include <functional>
#include <QScrollBar>
#include <algorithm>
namespace {
enum Role {Subtitle=Qt::UserRole+1,Avatar,Unread,Online,Key,StatusColor,IsGroup,SignalBars,IsHeader,CircleId,Expanded,DropTarget};
class EmptyListMessage final : public QLabel {
public:
 explicit EmptyListMessage(QWidget* viewport) : QLabel(viewport) {
  setAttribute(Qt::WA_TransparentForMouseEvents);setAlignment(Qt::AlignCenter);setWordWrap(true);
  viewport->installEventFilter(this);setGeometry(viewport->rect());
 }
protected:
 bool eventFilter(QObject* watched,QEvent* event) override {
  if(watched==parentWidget() && event->type()==QEvent::Resize)setGeometry(parentWidget()->rect());
  return false;
 }
};
class ContactPressFilter final : public QObject {
public:
 ContactPressFilter(QListWidget* owner, std::function<void(const QString&, const QPoint&)> callback,
                    std::function<void(QListWidgetItem*)> tap,
                    std::function<void(const QString&, int)> drop)
     : QObject(owner), list(owner), onHeld(std::move(callback)), onTap(std::move(tap)), onDrop(std::move(drop)) {
  timer.setSingleShot(true); timer.setInterval(600);
  connect(&timer,&QTimer::timeout,this,[this]{ if(!key.isEmpty()){ if(touchActive){dragArmed=true;}else{fired=true; heldMenuOpen=true; onHeld(key, list->viewport()->mapToGlobal(origin));} } });
 }
 bool takeFired(){const bool value=fired;fired=false;return value;}
 void cancel(){
  timer.stop();
  if(heldMenuOpen) {
   heldMenuOpen=false;
   if(auto* popup=list->window()->findChild<QWidget*>(QStringLiteral("mobileComboOverlay"),Qt::FindDirectChildrenOnly)) {popup->hide();popup->deleteLater();}
  }
 }
protected:
 bool eventFilter(QObject* object,QEvent* event) override {
  if(object!=list->viewport())return false;
  if(event->type()==QEvent::TouchBegin) {
   auto* touch=static_cast<QTouchEvent*>(event);if(touch->points().isEmpty())return false;
   touchActive=true;dragArmed=false;dragging=false;fired=false;origin=last=touch->points().first().position().toPoint();
   auto* item=list->itemAt(origin);key=item?item->data(Key).toString():QString();
   if(key.startsWith(QStringLiteral("f:")) || key.startsWith(QStringLiteral("g:")))timer.start();
   event->accept();return true;
  }
  if(event->type()==QEvent::TouchUpdate && touchActive) {
   auto* touch=static_cast<QTouchEvent*>(event);if(touch->points().isEmpty())return true;
   const QPoint point=touch->points().first().position().toPoint();const QPoint total=point-origin;
   if(dragArmed && key.startsWith(QStringLiteral("f:")) && total.manhattanLength()>QApplication::startDragDistance()) {dragging=true;cancel();}
   if(dragging) {
    auto* target=list->itemAt(point);
    for(int i=0;i<list->count();++i){auto* item=list->item(i);const bool hover=item==target && item->data(IsHeader).toBool();if(item->data(DropTarget).toBool()!=hover)item->setData(DropTarget,hover);}
   } else if(total.manhattanLength()>QApplication::startDragDistance()) {
    timer.stop();
    list->verticalScrollBar()->setValue(list->verticalScrollBar()->value()-(point.y()-last.y()));
   }
   last=point;event->accept();return true;
  }
  if((event->type()==QEvent::TouchEnd || event->type()==QEvent::TouchCancel) && touchActive) {
   timer.stop();const bool cancelled=event->type()==QEvent::TouchCancel;
   if(!cancelled && dragging) {auto* target=list->itemAt(last);if(target && target->data(IsHeader).toBool())onDrop(key,target->data(CircleId).toInt());}
   else if(!cancelled && dragArmed && !key.isEmpty())onHeld(key,list->viewport()->mapToGlobal(origin));
   else if(!cancelled && (last-origin).manhattanLength()<=QApplication::startDragDistance()) {if(auto* item=list->itemAt(last))onTap(item);}
   for(int i=0;i<list->count();++i)if(list->item(i)->data(DropTarget).toBool())list->item(i)->setData(DropTarget,false);
   touchActive=false;dragArmed=false;dragging=false;event->accept();return true;
  }
  QPoint point;
  if(event->type()==QEvent::TouchBegin || event->type()==QEvent::TouchUpdate) {
   auto* touch=static_cast<QTouchEvent*>(event); if(touch->points().isEmpty())return false;
   point=touch->points().first().position().toPoint();
  } else if(event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseMove) {
   auto* mouse=static_cast<QMouseEvent*>(event);if(mouse->source()!=Qt::MouseEventNotSynthesized)return false;
   point=mouse->position().toPoint();
  } else if(event->type()==QEvent::TouchEnd || event->type()==QEvent::TouchCancel || event->type()==QEvent::MouseButtonRelease) {
   timer.stop();
   return false;
  } else return false;
  if(event->type()==QEvent::TouchBegin || event->type()==QEvent::MouseButtonPress) {
   fired=false;origin=point;
   auto* item=list->itemAt(point);key=item?item->data(Key).toString():QString();
   if(key.startsWith(QStringLiteral("f:")) || key.startsWith(QStringLiteral("g:")))timer.start();
  } else {
   if((point-origin).manhattanLength()>QApplication::startDragDistance())cancel();
  }
  return false;
 }
private:
 QListWidget* list;QTimer timer;QPoint origin,last;QString key;bool fired=false;bool heldMenuOpen=false;bool touchActive=false;bool dragArmed=false;bool dragging=false;
 std::function<void(const QString&, const QPoint&)> onHeld;
 std::function<void(QListWidgetItem*)> onTap;
 std::function<void(const QString&, int)> onDrop;
};
class ContactDelegate final:public QStyledItemDelegate {
public:
 using QStyledItemDelegate::QStyledItemDelegate;
 QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex& index) const override{return QSize(0,index.data(IsHeader).toBool()?56:80);}
 void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
  painter->save();painter->setRenderHint(QPainter::Antialiasing);const auto r=option.rect;
  const auto palette=option.palette;
  if(index.data(IsHeader).toBool()) {
   if(index.data(DropTarget).toBool()){QColor highlight=palette.color(QPalette::Highlight);highlight.setAlpha(70);painter->fillRect(r,highlight);}
   painter->setPen(QPen(palette.color(QPalette::PlaceholderText),2.0,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
   const QPointF c(r.left()+23,r.center().y());QPainterPath arrow;
   if(index.data(Expanded).toBool()){arrow.moveTo(c.x()-5,c.y()-3);arrow.lineTo(c.x(),c.y()+3);arrow.lineTo(c.x()+5,c.y()-3);}
   else {arrow.moveTo(c.x()-3,c.y()-5);arrow.lineTo(c.x()+3,c.y());arrow.lineTo(c.x()-3,c.y()+5);}painter->drawPath(arrow);
   painter->setPen(palette.color(QPalette::PlaceholderText));QFont font=option.font;font.setWeight(QFont::DemiBold);font.setPixelSize(17);painter->setFont(font);
   painter->drawText(r.adjusted(38,0,-18,0),Qt::AlignVCenter|Qt::AlignLeft,index.data().toString());painter->restore();return;
  }
  if(option.state & QStyle::State_Selected){QColor selected=palette.color(QPalette::Highlight);selected.setAlpha(28);painter->fillRect(r,selected);}
  const QRectF avatar(r.left()+18,r.top()+14,52,52);
  QPainterPath clip;clip.addEllipse(avatar);painter->save();painter->setClipPath(clip);
  const QPixmap photo=qvariant_cast<QPixmap>(index.data(Avatar));
  if(!photo.isNull())painter->drawPixmap(avatar,photo,photo.rect());
  else {painter->fillRect(avatar,palette.brush(QPalette::Highlight));QFont font=option.font;font.setPixelSize(18);font.setWeight(QFont::DemiBold);painter->setFont(font);painter->setPen(palette.color(QPalette::HighlightedText));painter->drawText(avatar,Qt::AlignCenter,index.data().toString().left(2));}
  painter->restore();
  if(!index.data(IsGroup).toBool()){const QColor dot=index.data(StatusColor).value<QColor>();painter->setPen(QPen(palette.color(QPalette::Base),2));painter->setBrush(dot.isValid()?dot:QColor(QStringLiteral("#808080")));painter->drawEllipse(QRectF(avatar.right()-10,avatar.bottom()-10,12,12));}
  const int count=index.data(Unread).toInt();const bool isGroup=index.data(IsGroup).toBool();
  if(!isGroup){painter->save();painter->translate(r.right()-28,r.center().y()-7);SignalBarsPainter::paint(*painter,index.data(SignalBars).toInt());painter->restore();}
  const int reserve=(count>0?48:18)+(isGroup?0:28);
  QRect name(r.left()+86,r.top()+15,qMax(0,r.width()-86-reserve),26);
  QFont font=option.font;font.setPixelSize(17);font.setWeight(count>0?QFont::DemiBold:QFont::Medium);painter->setFont(font);painter->setPen(palette.color(QPalette::Text));
  painter->drawText(name,Qt::AlignVCenter,painter->fontMetrics().elidedText(index.data().toString(),Qt::ElideRight,name.width()));
  font.setPixelSize(13);font.setWeight(QFont::Normal);painter->setFont(font);painter->setPen(palette.color(QPalette::PlaceholderText));
  QRect subtitle(name.left(),r.top()+43,name.width(),22);painter->drawText(subtitle,Qt::AlignVCenter,painter->fontMetrics().elidedText(index.data(Subtitle).toString(),Qt::ElideRight,subtitle.width()));
  if(count>0){QRectF badge(r.right()-(isGroup?42:70),r.top()+29,26,24);painter->setPen(Qt::NoPen);painter->setBrush(palette.color(QPalette::Highlight));painter->drawRoundedRect(badge,12,12);painter->setPen(palette.color(QPalette::HighlightedText));font.setPixelSize(12);font.setWeight(QFont::DemiBold);painter->setFont(font);painter->drawText(badge,Qt::AlignCenter,count>99?QStringLiteral("99+"):QString::number(count));}
  painter->restore();
 }
};
}
MobileContacts::MobileContacts(QWidget* parent):QWidget(parent){
 setObjectName(QStringLiteral("mobileContacts"));setAutoFillBackground(true);setAttribute(Qt::WA_StyledBackground,true);setProperty("qtoxMobileSurface",true);setMinimumSize(0,0);
 auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,8,0,0);layout->setSpacing(10);
 auto* searchRow=new QHBoxLayout;searchRow->setContentsMargins(18,0,18,0);
 search=new QLineEdit(this);search->setObjectName(QStringLiteral("mobileContactSearch"));search->setPlaceholderText(tr("搜索联系人或群组"));search->setMinimumHeight(46);search->setClearButtonEnabled(true);searchRow->addWidget(search);layout->addLayout(searchRow);
 filters=new QWidget(this);auto* tabs=new QHBoxLayout(filters);tabs->setContentsMargins(18,4,18,4);filters->setMinimumHeight(48);filters->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);tabs->setSpacing(8);
 all=new MobileCapsuleButton(tr("全部"),filters);friends=new MobileCapsuleButton(tr("好友"),filters);groups=new MobileCapsuleButton(tr("群组"),filters);
 for(auto* button:{friends,groups,all}){button->setCheckable(true);button->setFixedHeight(36);button->setProperty("qtoxManagedGeometryStyle",true);tabs->addWidget(button,1);const int id=button==all?0:button==friends?1:2;connect(button,&QPushButton::clicked,this,[this,id]{setFilter(id);});}
 layout->addWidget(filters);filters->hide();
 friendInvitations=new QPushButton(this);groupInvitations=new QPushButton(this);
 for(auto* button:{friendInvitations,groupInvitations}){Style::applyInvitationBannerStyle(button);button->setMinimumHeight(44);button->hide();layout->addWidget(button);}
 connect(friendInvitations,&QPushButton::clicked,this,&MobileContacts::friendInvitationsClicked);
 connect(groupInvitations,&QPushButton::clicked,this,&MobileContacts::groupInvitationsClicked);
 list=new QListWidget(this);list->setObjectName(QStringLiteral("mobileConversationList"));list->setItemDelegate(new ContactDelegate(list));list->setFrameShape(QFrame::NoFrame);list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);list->setUniformItemSizes(false);list->setSpacing(0);
 empty=new EmptyListMessage(list->viewport());empty->setText(tr("还没有聊天\n点击右上角 ＋ 添加好友"));
 QScroller::grabGesture(list->viewport(),QScroller::TouchGesture);
 list->setProperty("mobileTouchScrollReady", true);
 MobileScroll::configure(QScroller::scroller(list->viewport()), true);
 layout->addWidget(list,1);
 connect(search,&QLineEdit::textChanged,this,[this]{refresh();});
 auto handleTap=[this](QListWidgetItem* item){
  if(item->data(IsHeader).toBool()){const int id=item->data(CircleId).toInt();if(collapsedCircles.contains(id))collapsedCircles.remove(id);else collapsedCircles.insert(id);refresh();}
  else emit activated(item->data(Key).toString());
 };
 auto* pressFilter=new ContactPressFilter(list,[this](const QString& key,const QPoint& position){emit held(key,position);},handleTap,[this](const QString& key,int id){emit friendDropped(key,id);});
 list->viewport()->setAttribute(Qt::WA_AcceptTouchEvents);list->viewport()->installEventFilter(pressFilter);
 connect(QScroller::scroller(list->viewport()),&QScroller::stateChanged,pressFilter,[pressFilter](QScroller::State state){if(state==QScroller::Dragging || state==QScroller::Scrolling)pressFilter->cancel();});
 connect(list,&QListWidget::itemClicked,this,[handleTap,pressFilter](QListWidgetItem* item){if(!pressFilter->takeFired())handleTap(item);});refresh();
}
void MobileContacts::setInvitations(unsigned friendCount,unsigned groupCount){
 friendInvitations->setText(tr("%n 个新好友请求", "", int(friendCount)));
 groupInvitations->setText(tr("%n 个新群聊邀请", "", int(groupCount)));
 friendInvitations->setVisible(!friendsOnly && friendCount>0);
 groupInvitations->setVisible(!friendsOnly && groupCount>0);
}
void MobileContacts::setSearchQuery(const QString& query){search->setText(query);}
void MobileContacts::hideSearch(){search->hide();}
void MobileContacts::setFilter(int value){filter=qBound(0,value,2);refresh();}
void MobileContacts::setSortByActivity(bool enabled){sortByActivity=enabled;refresh();}
void MobileContacts::setEntries(QVector<Entry> value){entries=std::move(value);refresh();}
void MobileContacts::setGroups(QVector<QPair<int, QString>> value){circles=std::move(value);refresh();}
void MobileContacts::setFriendsOnly(bool enabled){friendsOnly=enabled;filters->hide();search->setPlaceholderText(enabled?tr("搜索好友"):tr("搜索聊天"));refresh();}
void MobileContacts::refresh(){
 all->setChecked(filter==0);friends->setChecked(filter==1);groups->setChecked(filter==2);
 for(auto* button:{all,friends,groups}){auto* capsule=static_cast<MobileCapsuleButton*>(button);capsule->setColors(filterPalette.color(button->isChecked()?QPalette::Highlight:QPalette::Base),filterPalette.color(button->isChecked()?QPalette::HighlightedText:QPalette::Text));}
 QVector<Entry> visible;const QString query=search->text().trimmed();
 for(const auto& entry:entries){if(!friendsOnly && !entry.conversation && entry.unread==0 && entry.circleId<0)continue;if(friendsOnly && entry.group)continue;if(filter==1 && (entry.group || !entry.online))continue;if(filter==2 && (entry.group || entry.online))continue;if(!query.isEmpty()&&!entry.name.contains(query,Qt::CaseInsensitive)&&!entry.subtitle.contains(query,Qt::CaseInsensitive))continue;visible.push_back(entry);}
 std::stable_sort(visible.begin(),visible.end(),[this](const Entry& a,const Entry& b){if(sortByActivity && a.activity!=b.activity)return a.activity>b.activity;return QString::localeAwareCompare(a.name,b.name)<0;});
 if (query.isEmpty() && !circles.isEmpty()) {
  QVector<Entry> grouped;
  for(const auto& circle:circles) {
   Entry header;header.header=true;header.name=circle.second;header.circleId=circle.first;grouped.push_back(header);
   if(!collapsedCircles.contains(circle.first))for(const auto& entry:visible)if(!entry.group && entry.circleId==circle.first)grouped.push_back(entry);
  }
  for(const auto& entry:visible) {
   bool belongs=false;for(const auto& circle:circles)if(!entry.group && entry.circleId==circle.first){belongs=true;break;}
   if(!belongs)grouped.push_back(entry);
  }
  visible=std::move(grouped);
 }
 const int scroll=list->verticalScrollBar()->value();QString selected;if(list->currentItem())selected=list->currentItem()->data(Key).toString();
 list->setUpdatesEnabled(false);
 for(int row=0;row<visible.size();++row){const auto& entry=visible[row];QListWidgetItem* item=row<list->count()?list->item(row):new QListWidgetItem(list);
  auto set=[item](int role,const QVariant& value){if(item->data(role)!=value)item->setData(role,value);};
  set(Qt::DisplayRole,entry.name);set(Subtitle,friendsOnly && !entry.contactSubtitle.isEmpty()?entry.contactSubtitle:entry.subtitle);set(Key,entry.key);set(Unread,entry.unread);set(Online,entry.online);set(StatusColor,entry.statusColor);set(IsGroup,entry.group);set(SignalBars,entry.signalBars);set(IsHeader,entry.header);set(CircleId,entry.circleId);set(Expanded,!collapsedCircles.contains(entry.circleId));set(DropTarget,false);item->setFlags(entry.header?Qt::ItemIsEnabled:Qt::ItemIsEnabled|Qt::ItemIsSelectable);
  const auto previous=qvariant_cast<QPixmap>(item->data(Avatar));if(previous.cacheKey()!=entry.avatar.cacheKey())item->setData(Avatar,entry.avatar);
  if(entry.key==selected)list->setCurrentItem(item);
 }
 while(list->count()>visible.size())delete list->takeItem(list->count()-1);
 list->verticalScrollBar()->setValue(scroll);list->setUpdatesEnabled(true);list->setVisible(true);empty->setVisible(visible.isEmpty());if(visible.isEmpty())empty->raise();
 empty->setText(!query.isEmpty()?tr("没有找到相关联系人"):(friendsOnly?tr("还没有好友\n点击右上角 ＋ 添加好友"):tr("还没有聊天\n从好友页选择好友开始聊天")));
}
void MobileContacts::applyColors(const QPalette& colors){
 filterPalette=colors;setPalette(colors);list->setPalette(colors);
 setStyleSheet(QStringLiteral("QWidget#mobileContacts{background:%1;}QListWidget#mobileConversationList{background:%1;border:0;outline:0;}QLineEdit#mobileContactSearch{background:%2;color:%3;border:1px solid %4;border-radius:16px;padding:0 14px;font-size:16px;}QPushButton{background:%2;color:%5;border:0;border-radius:16px;font-size:13px;padding:0 8px;}QPushButton:checked{background:%6;color:%7;}QLabel{color:%5;background:transparent;font-size:15px;}").arg(colors.color(QPalette::Window).name(),colors.color(QPalette::Base).name(),colors.color(QPalette::Text).name(),colors.color(QPalette::Mid).name(),colors.color(QPalette::PlaceholderText).name(),colors.color(QPalette::Highlight).name(),colors.color(QPalette::HighlightedText).name()));
 refresh();
}
