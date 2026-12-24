/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QComboBox>
#include <QListView>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QMouseEvent>
#include <QTouchEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPointer>
#include <QScroller>
#include <QGuiApplication>
#include <QInputMethod>
#include <QStandardItemModel>
#include <functional>
#include <optional>
#include <QTimer>
#include <QApplication>
#include "mobilepopupsurface.h"
#include "mobilescroll.h"

// 安卓下拉列表在当前页面内展示，不创建抓取输入的原生 Popup 窗口。
class MobileComboPopup final : public QWidget
{
    class Rows final : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
            const QColor dot=index.data(Qt::UserRole+101).value<QColor>();
            auto textOption=option;if(dot.isValid())textOption.rect.adjust(0,0,-24,0);
            QStyledItemDelegate::paint(painter,textOption,index);
            if(dot.isValid()){painter->save();painter->setRenderHint(QPainter::Antialiasing);painter->setPen(Qt::NoPen);painter->setBrush(dot);painter->drawEllipse(QPointF(option.rect.right()-14,option.rect.center().y()),5,5);painter->restore();}
        }
        QSize sizeHint(const QStyleOptionViewItem& option,const QModelIndex& index) const override
        { auto size=QStyledItemDelegate::sizeHint(option,index);size.setHeight(qMax(44,option.fontMetrics.height()+20));return size; }
    };
    using Panel=MobilePopupSurface;
public:
    static void open(QComboBox* combo) {
        if(!combo || !combo->isEnabled() || combo->count()==0) return;
        auto* window=combo->window();
        if(auto* old=window->findChild<QWidget*>(QStringLiteral("mobileComboOverlay"),Qt::FindDirectChildrenOnly)) { old->hide();old->deleteLater(); }
        QGuiApplication::inputMethod()->hide();
        auto* overlay=new MobileComboPopup(combo,combo);overlay->show();overlay->raise();overlay->list->setFocus();
    }
    static void openActions(QWidget* anchor,const QStringList& actions,std::function<void(int)> chosen,const QPalette* colors=nullptr,const QVector<QColor>& dots={}) {
        if(!anchor || actions.isEmpty())return;
        auto* window=anchor->window();
        if(auto* old=window->findChild<QWidget*>("mobileComboOverlay",Qt::FindDirectChildrenOnly)){old->hide();old->deleteLater();}
        auto* overlay=new MobileComboPopup(anchor,nullptr,actions,std::move(chosen),colors);
        for(int i=0;i<dots.size()&&i<overlay->list->model()->rowCount();++i)overlay->list->model()->setData(overlay->list->model()->index(i,0),dots[i],Qt::UserRole+101);
        overlay->show();overlay->raise();overlay->list->setFocus();
    }
    static void openActionsAt(QWidget* anchor, const QPoint& globalPosition, const QStringList& actions,
                              std::function<void(int)> chosen, const QPalette* colors = nullptr) {
        if (!anchor || actions.isEmpty()) return;
        auto* window = anchor->window();
        if (auto* old = window->findChild<QWidget*>(QStringLiteral("mobileComboOverlay"), Qt::FindDirectChildrenOnly)) { old->hide(); old->deleteLater(); }
        auto* overlay = new MobileComboPopup(anchor, nullptr, actions, std::move(chosen), colors, globalPosition);
        overlay->show(); overlay->raise(); overlay->list->setFocus();
    }
    static bool handlePress(QWidget* widget,QMouseEvent* event) {
        if(!widget || event->button()!=Qt::LeftButton) return false;
        auto* combo=qobject_cast<QComboBox*>(widget);
        const bool arrow=widget->objectName()==QStringLiteral("comboArrowButton");
        if(!combo && arrow) combo=qobject_cast<QComboBox*>(widget->parentWidget());
        if(!combo || (combo->isEditable() && !arrow && event->position().x()<combo->width()-40)) return false;
        open(combo);event->accept();return true;
    }
protected:
    void mousePressEvent(QMouseEvent* event) override {
        if(!panel->geometry().contains(event->position().toPoint())) dismiss();
        event->accept();
    }
    bool eventFilter(QObject* watched,QEvent* event) override {
        if (list && watched == list->viewport()) {
            QPoint position;
            bool start = false, move = false;
            if (event->type() == QEvent::TouchBegin || event->type() == QEvent::TouchUpdate) {
                const auto* touch = static_cast<QTouchEvent*>(event);
                if (!touch->points().isEmpty()) {
                    position = touch->points().first().position().toPoint();
                    start = event->type() == QEvent::TouchBegin;
                    move = !start;
                }
            } else if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove) {
                const auto* mouse = static_cast<QMouseEvent*>(event);
                if (mouse->source() == Qt::MouseEventNotSynthesized) {
                    position = mouse->position().toPoint();
                    start = event->type() == QEvent::MouseButtonPress;
                    move = !start;
                }
            }
            if (start) { pressPosition = position; dragged = false; }
            if (move && (position - pressPosition).manhattanLength() > QApplication::startDragDistance()) dragged = true;
        }
        if(watched==parentWidget() && (event->type()==QEvent::Resize || event->type()==QEvent::Hide)) dismiss();
        if(event->type()==QEvent::KeyPress) {
            const int key=static_cast<QKeyEvent*>(event)->key();
            if(key==Qt::Key_Back || key==Qt::Key_Escape) {dismiss();return true;}
        }
        return QWidget::eventFilter(watched,event);
    }
private:
    explicit MobileComboPopup(QWidget* anchor,QComboBox* combo,const QStringList& actions={},std::function<void(int)> callback={},const QPalette* actionColors=nullptr,std::optional<QPoint> globalPosition=std::nullopt):QWidget(anchor->window()),action(std::move(callback)),target(combo) {
        setObjectName(QStringLiteral("mobileComboOverlay"));setProperty("qtoxMobileSurface",true);
        setAttribute(Qt::WA_NoSystemBackground);setGeometry(parentWidget()->rect());
        setStyleSheet(QStringLiteral("QWidget#mobileComboOverlay{background:transparent;}QWidget#mobileComboPanel{background:transparent;border:0;}"));
        auto suppliedColors=actionColors?*actionColors:anchor->palette();
        const QColor baseColor = suppliedColors.color(QPalette::Base);
        const QColor textColor = suppliedColors.color(QPalette::Text);
        if (qAbs(baseColor.lightnessF() - textColor.lightnessF()) < 0.40)
            suppliedColors.setColor(QPalette::Text, baseColor.lightnessF() < 0.5 ? QColor("#f2f4f8") : QColor("#20242b"));
        panel=new Panel(this);panel->setObjectName(QStringLiteral("mobileComboPanel"));panel->setPalette(suppliedColors);panel->themeColors=suppliedColors;
        list=new QListView(panel);list->setObjectName(QStringLiteral("mobileComboList"));
        list->setFont(anchor->font());list->setPalette(suppliedColors);list->setFrameShape(QFrame::NoFrame);
        list->setItemDelegate(new Rows(list));list->setUniformItemSizes(true);
        if(combo){list->setModel(combo->model());list->setRootIndex(combo->rootModelIndex());list->setModelColumn(combo->modelColumn());}
        else {auto* model=new QStandardItemModel(list);for(const auto& label:actions)model->appendRow(new QStandardItem(label));list->setModel(model);}
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        QScroller::grabGesture(list->viewport(),QScroller::TouchGesture);
        MobileScroll::configure(QScroller::scroller(list->viewport()));
        connect(QScroller::scroller(list->viewport()), &QScroller::stateChanged, this, [this](QScroller::State state) {
            if (state == QScroller::Dragging || state == QScroller::Scrolling) dragged = true;
        });
        list->viewport()->setAttribute(Qt::WA_AcceptTouchEvents);list->viewport()->installEventFilter(this);
        const auto colors=suppliedColors;const auto base=colors.color(QPalette::Base),accent=colors.color(QPalette::Highlight);
        const QColor selected((base.red()*4+accent.red())/5,(base.green()*4+accent.green())/5,(base.blue()*4+accent.blue())/5);
        list->setStyleSheet(QStringLiteral("QListView{background:%3;color:%1;border:0;outline:0;}QListView::item{padding:0 12px;}QListView::item:selected{background:%2;color:%1;border-radius:8px;}").arg(colors.color(QPalette::Text).name(),selected.name(),base.name()));
        auto* layout=new QVBoxLayout(panel);layout->setContentsMargins(6,6,6,6);layout->addWidget(list);
        const QPoint origin=globalPosition ? parentWidget()->mapFromGlobal(*globalPosition) : anchor->mapTo(parentWidget(),QPoint());const int below=origin.y()+(globalPosition ? 0 : anchor->height());
        const int down=qMax(0,height()-below-6),up=qMax(0,origin.y()-6);
        const int row=qMax(44,list->fontMetrics().height()+20);
        const int wanted=qMin(list->model()->rowCount(),combo?qMin(8,qMax(1,combo->maxVisibleItems())):8)*row+12;
        const bool downward=wanted<=down || down>=up;const int h=qMax(1,qMin(wanted,downward?down:up));
        list->ensurePolished();list->setTextElideMode(Qt::ElideNone);
        int contentWidth=0;
        for(int rowIndex=0;rowIndex<list->model()->rowCount();++rowIndex)
            contentWidth=qMax(contentWidth,qMax(list->fontMetrics().horizontalAdvance(list->model()->index(rowIndex,0).data().toString()),QFontMetrics(QApplication::font()).horizontalAdvance(list->model()->index(rowIndex,0).data().toString())));
        const int wantedWidth=combo?qMax(180,anchor->width()):qMax(128,contentWidth+48);
        const int w=qMin(qMax(1,width()-12),wantedWidth);
        const int x=qBound(6,origin.x(),qMax(6,width()-w-6));
        const int y=qBound(0,downward?below:origin.y()-h,qMax(0,height()-h));
        panel->setGeometry(x,y,w,h);if(combo)list->setCurrentIndex(combo->model()->index(combo->currentIndex(),combo->modelColumn(),combo->rootModelIndex()));
        list->scrollTo(list->currentIndex());
        const auto choose=[this](const QModelIndex& index) {
            if(closing || dragged || QScroller::scroller(list->viewport())->state() != QScroller::Inactive || !index.isValid() || !(index.flags()&Qt::ItemIsEnabled))return;
            const QPointer<QComboBox> combo=target;const auto callback=action;dismiss();
            if(callback){const int row=index.row();QTimer::singleShot(0,parentWidget(),[callback,row]{callback(row);});return;}
            if(combo)combo->setCurrentIndex(index.row());
            if(combo)emit combo->activated(index.row());
            if(combo)emit combo->textActivated(combo->currentText());
        };
        connect(list,&QListView::clicked,this,choose);connect(list,&QListView::activated,this,choose);
        connect(anchor,&QObject::destroyed,this,[this]{dismiss();});
        parentWidget()->installEventFilter(this);list->installEventFilter(this);
    }
    void dismiss() { if(closing)return;closing=true;hide();if(target)target->setFocus();deleteLater(); }
    std::function<void(int)> action;
    QPointer<QComboBox> target;
    Panel* panel=nullptr;
    QListView* list=nullptr;
    QPoint pressPosition;
    bool dragged=false;
    bool closing=false;
};
