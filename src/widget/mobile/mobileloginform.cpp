/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mobileloginform.h"
#include "mobilecapsulebutton.h"
#include "mobilescroll.h"
#include "mobilekeyboardavoidance.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGuiApplication>
#include <QInputMethod>
#include <QLabel>
#include <QIcon>
#include <QPainter>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>

MobileLoginForm::MobileLoginForm(const QPalette& colors,QWidget* parent):QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setObjectName(QStringLiteral("mobileLoginRoot"));setProperty("qtoxMobileSurface",true);setPalette(colors);setAutoFillBackground(true);
    setMinimumSize(0,0);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    auto* root=new QVBoxLayout(this);root->setContentsMargins(0,0,0,0);
    scroll=new QScrollArea(this);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    MobileScroll::adapt(scroll);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);root->addWidget(scroll);
    new MobileKeyboardAvoidance(this);
    auto* body=new QWidget;
    auto* outer=new QVBoxLayout(body);
    outer->setContentsMargins(28,24,28,24);outer->setSpacing(0);
    // 按品牌、表单、页脚分层分配空间，长屏不堆顶，小屏使用自然高度滚动。
    outer->addStretch(1);
    auto* brand=new QWidget(body);brand->setMaximumWidth(400);
    auto* brandLayout=new QVBoxLayout(brand);brandLayout->setContentsMargins(0,0,0,0);brandLayout->setSpacing(10);
    brandMark=new QLabel(brand);brandMark->setObjectName(QStringLiteral("mobileBrandMark"));brandMark->setAlignment(Qt::AlignCenter);brandMark->setFixedSize(80,80);brandLayout->addWidget(brandMark,0,Qt::AlignHCenter);
    auto* logo=new QLabel(QStringLiteral("qTox"),brand);logo->setObjectName(QStringLiteral("mobileBrand"));logo->setAlignment(Qt::AlignCenter);
    brandLayout->addWidget(logo);
    auto* caption=new QLabel(tr("安全连接，自在沟通"),brand);caption->setObjectName(QStringLiteral("mobileCaption"));caption->setAlignment(Qt::AlignCenter);brandLayout->addWidget(caption);
    outer->addWidget(brand);outer->setAlignment(brand,Qt::AlignHCenter);
    outer->addSpacing(36);
    auto* form=new QWidget(body);form->setMaximumWidth(400);form->setMinimumWidth(0);
    form->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    auto* layout=new QVBoxLayout(form);layout->setContentsMargins(0,0,0,0);layout->setSpacing(20);
    outer->addWidget(form,0,Qt::AlignHCenter);formPanel=form;
    scroll->viewport()->installEventFilter(this);
    auto* tabs=new QHBoxLayout;tabs->setSpacing(8);
    loginTab=new QPushButton(tr("登录"),form);registerTab=new QPushButton(tr("注册"),form);
    for(auto* button:{loginTab,registerTab}){
        button->setObjectName(QStringLiteral("mobileAccountTab"));button->setCheckable(true);
        button->setMinimumHeight(48);tabs->addWidget(button,1);
    }
    layout->addLayout(tabs);
    pages=new QStackedWidget(form);layout->addWidget(pages);
    auto* registration=new QWidget;auto* reg=new QVBoxLayout(registration);reg->setContentsMargins(0,0,0,0);reg->setSpacing(14);
    auto input=[this](QWidget* parent,const QString& name,const QString& hint,bool secret=false){
        auto* edit=new QLineEdit(parent);edit->setObjectName(name);edit->setPlaceholderText(hint);edit->setAccessibleName(hint);
        edit->setMinimumHeight(48);edit->setMinimumWidth(0);edit->installEventFilter(this);
        if(secret){edit->setEchoMode(QLineEdit::Password);edit->setInputMethodHints(Qt::ImhSensitiveData|Qt::ImhNoPredictiveText|Qt::ImhNoAutoUppercase);}
        return edit;
    };
    newName=input(registration,QStringLiteral("mobileNewName"),tr("用户名"));newName->setMaxLength(64);reg->addWidget(newName);
    newPassword=input(registration,QStringLiteral("mobileNewPassword"),tr("密码（可选）"),true);reg->addWidget(newPassword);
    confirmation=input(registration,QStringLiteral("mobilePasswordConfirmation"),tr("再次输入密码"),true);reg->addWidget(confirmation);
    strength=new QProgressBar(registration);strength->setRange(0,100);strength->setTextVisible(false);strength->setFixedHeight(5);reg->addWidget(strength);
    create=new MobileCapsuleButton(tr("创建账号"),registration);create->setObjectName(QStringLiteral("mobileCreateAccount"));create->setMinimumHeight(44);reg->addWidget(create);
    pages->addWidget(registration);
    auto* signIn=new QWidget;auto* in=new QVBoxLayout(signIn);in->setContentsMargins(0,0,0,0);in->setSpacing(14);
    profiles=new QComboBox(signIn);profiles->setObjectName(QStringLiteral("mobileProfiles"));profiles->setMinimumHeight(48);profiles->setMinimumWidth(0);profiles->setAccessibleName(tr("选择账号"));in->addWidget(profiles);
    password=input(signIn,QStringLiteral("mobileLoginPassword"),tr("密码"),true);in->addWidget(password);
    autoLogin=new QCheckBox(tr("自动登录"),signIn);autoLogin->setMinimumHeight(40);in->addWidget(autoLogin);
    login=new MobileCapsuleButton(tr("登录"),signIn);login->setMinimumHeight(44);login->setObjectName(QStringLiteral("mobileSignIn"));in->addWidget(login);
    importProfile=new QPushButton(tr("导入已有档案"),signIn);importProfile->setMinimumHeight(36);importProfile->setObjectName(QStringLiteral("mobileImportLink"));in->addWidget(importProfile);
    pages->addWidget(signIn);
    outer->addStretch(3);
    outer->addSpacing(24);
    auto* note=new QLabel(tr("账号和密钥保存在本机"),body);note->setObjectName(QStringLiteral("mobilePrivacyNote"));note->setWordWrap(true);note->setAlignment(Qt::AlignCenter);outer->addWidget(note);
    scroll->setWidget(body);
    connect(loginTab,&QPushButton::clicked,this,[this]{pages->setCurrentIndex(1);});
    connect(registerTab,&QPushButton::clicked,this,[this]{pages->setCurrentIndex(0);});
    auto select=[this](int page){loginTab->setChecked(page==1);registerTab->setChecked(page==0);scroll->verticalScrollBar()->setValue(0);};
    connect(pages,&QStackedWidget::currentChanged,this,select);select(0);
    applyColors(colors);
    connect(QGuiApplication::inputMethod(),&QInputMethod::visibleChanged,this,[this]{QTimer::singleShot(0,this,&MobileLoginForm::revealFocus);});
}
void MobileLoginForm::applyColors(const QPalette& colors){
    setPalette(colors);
    if(brandMark){
        const QPixmap source(QStringLiteral(":/img/icons/256x256/qtox.png"));
        if(!source.isNull()){
            const qreal dpr=devicePixelRatioF();
            QPixmap mark=source.scaled(QSize(qRound(80*dpr),qRound(80*dpr)),Qt::KeepAspectRatio,Qt::SmoothTransformation);mark.setDevicePixelRatio(dpr);
            QPainter painter(&mark);painter.setCompositionMode(QPainter::CompositionMode_SourceIn);painter.fillRect(mark.rect(),colors.color(QPalette::WindowText));painter.end();brandMark->setPixmap(mark);
        } else {brandMark->setText(QStringLiteral("qTox"));qWarning("[AndroidBrand] Embedded brand image missing");}
    }
    for (auto* button : {create, login}) {
        static_cast<MobileCapsuleButton*>(button)->setColors(colors.color(QPalette::Highlight),
            colors.color(QPalette::Highlight).lightnessF()>0.6 ? QColor("#182028") : QColor("#ffffff"));
    }
    const auto bg=colors.color(QPalette::Window).name(),surface=colors.color(QPalette::Base).name();
    const auto text=colors.color(QPalette::WindowText).name(),accent=colors.color(QPalette::Highlight).name();
    setStyleSheet(QStringLiteral(
        "QWidget#mobileLoginRoot,QScrollArea,QScrollArea>QWidget>QWidget{background:%1;}"
        "QLabel#mobileBrand{font-size:32px;font-weight:600;letter-spacing:1px;}"
        "QLabel#mobileCaption,QLabel#mobilePrivacyNote{font-size:13px;color:%6;}"
        "QLabel,QCheckBox{color:%3;background:transparent;font-size:15px;}"
        "QLineEdit,QComboBox{background:%2;color:%3;border:1px solid %7;border-radius:12px;padding:0 14px;font-size:16px;}"
        "QComboBox#mobileProfiles::drop-down{border:0;background:transparent;width:36px;}"
        "QComboBox#mobileProfiles::down-arrow{image:url(:/img/icons/mobile-menu/down.svg);width:18px;height:18px;}"
        "QLineEdit:focus{border:1px solid %4;}"
        "QPushButton{background:%2;color:%3;border:0;border-radius:24px;padding:0 14px;font-size:16px;}"
        "QPushButton#mobileCreateAccount,QPushButton#mobileSignIn{background:%4;color:%5;font-weight:600;border-radius:22px;}"
        "QPushButton#mobileAccountTab{background:%2;color:%6;border:0;border-radius:24px;padding:0 12px;font-size:20px;}"
        "QPushButton#mobileAccountTab:checked{background:%4;color:%5;font-weight:600;}"
        "QPushButton#mobileImportLink{background:transparent;color:%4;font-size:14px;}"
        "QPushButton:disabled{color:gray;}"
        "QProgressBar{background:%2;border:0;border-radius:2px;}QProgressBar::chunk{background:%4;}"
    ).arg(bg,surface,text,accent,colors.color(QPalette::Highlight).lightnessF()>0.6 ? QStringLiteral("#182028") : QStringLiteral("#ffffff"),colors.color(QPalette::PlaceholderText).name(),colors.color(QPalette::Mid).name()));
}
bool MobileLoginForm::eventFilter(QObject* watched,QEvent* event){
    if(watched==scroll->viewport() && event->type()==QEvent::Resize && formPanel){const int width=qMax(0,qMin(400,scroll->viewport()->width()-56));if(formPanel->width()!=width)formPanel->setFixedWidth(width);}
    if(event->type()==QEvent::FocusIn)QTimer::singleShot(0,this,&MobileLoginForm::revealFocus);
    return QWidget::eventFilter(watched,event);
}
void MobileLoginForm::revealFocus(){
    auto* focus=QApplication::focusWidget();if(focus && isAncestorOf(focus))scroll->ensureWidgetVisible(focus,16,24);
}

void MobileLoginForm::showEvent(QShowEvent* event){
    QWidget::showEvent(event);
    if(firstShow){firstShow=false;setFocus(Qt::OtherFocusReason);QGuiApplication::inputMethod()->hide();}
}
