/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QWidget>
#include <QPixmap>
#include <QPalette>
#include <QColor>
#include <QVector>
#include <QSet>
class QLineEdit;class QListWidget;class QLabel;class QPushButton;
// 手机会话列表只呈现数据、发出稳定标识；好友和群组仍由既有模型管理。
class MobileContacts final:public QWidget {
 Q_OBJECT
public:
 struct Entry {QString key,name,subtitle,contactSubtitle;QPixmap avatar;QColor statusColor;int unread=0;int signalBars=0;int circleId=-1;bool header=false;bool group=false;bool online=false;bool conversation=false;qint64 activity=0;};
 explicit MobileContacts(QWidget* parent=nullptr);
 void setEntries(QVector<Entry> entries);
 void setGroups(QVector<QPair<int, QString>> groups);
 void applyColors(const QPalette& colors);
 void setFriendsOnly(bool enabled);
 void setFilter(int value);
 void setSortByActivity(bool enabled);
 void setSearchQuery(const QString& query);
 void hideSearch();
 void setInvitations(unsigned friends, unsigned groups);
signals:
 void activated(const QString& key);
 void held(const QString& key, const QPoint& globalPosition);
 void friendInvitationsClicked();
 void groupInvitationsClicked();
 void friendDropped(const QString& key, int circleId);
private:
 void refresh();
 QVector<Entry> entries;
 QVector<QPair<int, QString>> circles;
 QSet<int> collapsedCircles;
 QLineEdit* search;QListWidget* list;QLabel* empty;QWidget* filters;
 QPalette filterPalette;
 QPushButton *all,*friends,*groups; QPushButton *friendInvitations,*groupInvitations; int filter=0;bool friendsOnly=false;bool sortByActivity=true;
};
