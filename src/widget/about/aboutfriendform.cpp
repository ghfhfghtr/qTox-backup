/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "aboutfriendform.h"

#include "ui_aboutfriendform.h"

#include "src/core/toxpk.h"
#include "src/widget/popup.h"
#include "src/widget/style.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/widget.h"
#include "src/core/core.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPalette>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

AboutFriendForm::AboutFriendForm(std::unique_ptr<IAboutFriend> about_, Settings& settings_,
                                 Style& style_, IMessageBoxManager& messageBoxManager_, QWidget* parent)
    : QDialog(parent)
    , ui(new Ui::AboutFriendForm)
    , about{std::move(about_)}
    , settings{settings_}
    , style{style_}
    , messageBoxManager{messageBoxManager_}
{
    ui->setupUi(this);

    // 无边框圆角弹窗
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setStyleSheet(QStringLiteral("QDialog { background: transparent; }"));
    // 开启鼠标追踪，未按键时也能在边缘显示缩放光标
    setMouseTracking(true);
    // 允许更大的尺寸，最大交给屏幕
    setSizeGripEnabled(false);

    // 【自定义修改】圆角背景板方案（修复栈溢出崩溃 + 内容遮挡）：
    // setupUi 已在 this 上建好完整布局与全部控件，内容显示完全正常。
    // 之前为做圆角把布局对象在 this / m_container 间搬来搬去，既造成布局树成环
    // 导致栈溢出崩溃，又让控件 parent 错乱产生遮挡。
    // 现改为：m_container 仅作为「铺满窗口、置于最底层」的圆角背景板，不承载任何
    // 内容控件；内容仍留在 this 的原布局中正常显示。背景板用 lower() 沉到底，
    // 不遮挡任何控件。窗口大小变化时在 resizeEvent 里同步几何。
    m_container = new QWidget(this);
    m_container->setObjectName(QStringLiteral("aboutContainer"));
    m_container->setAttribute(Qt::WA_TransparentForMouseEvents); // 不拦截内容控件的鼠标
    m_container->lower();                                        // 沉到最底层做背景
    m_container->show();

    // 给根布局留出边距，使内容不贴边、圆角背景可见
    if (QLayout* rootLayout = layout()) {
        rootLayout->setContentsMargins(14, 40, 14, 14); // 顶部多留出关闭按钮空间
    }

    // 关闭按钮：直接挂在 this 上，浮动于右上角（在 resizeEvent 里定位）
    m_closeBtn = new QPushButton(QStringLiteral("\u00D7"), this);
    m_closeBtn->setObjectName(QStringLiteral("aboutCloseBtn"));
    m_closeBtn->setFixedSize(28, 28);
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    m_closeBtn->raise();

    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &AboutFriendForm::onAcceptedClicked);
    connect(ui->autoacceptfile, &QCheckBox::clicked, this, &AboutFriendForm::onAutoAcceptDirClicked);
    connect(ui->autoacceptcall, &QComboBox::activated, this, &AboutFriendForm::onAutoAcceptCallClicked);
    connect(ui->autoConferenceInvite, &QCheckBox::clicked, this,
            &AboutFriendForm::onAutoConferenceInvite);
    connect(ui->selectSaveDir, &QPushButton::clicked, this, &AboutFriendForm::onSelectDirClicked);
    connect(ui->removeHistory, &QPushButton::clicked, this, &AboutFriendForm::onRemoveHistoryClicked);
    about->connectTo_autoAcceptDirChanged(this, [this](const QString& dir) {
        onAutoAcceptDirChanged(dir);
    });

    const QString dir = about->getAutoAcceptDir();
    ui->autoacceptfile->setChecked(!dir.isEmpty());

    ui->removeHistory->setEnabled(about->isHistoryExistence());

    const int index = static_cast<int>(about->getAutoAcceptCall());
    ui->autoacceptcall->setCurrentIndex(index);

    ui->selectSaveDir->setEnabled(ui->autoacceptfile->isChecked());
    ui->autoConferenceInvite->setChecked(about->getAutoConferenceInvite());

    if (ui->autoacceptfile->isChecked()) {
        ui->selectSaveDir->setText(about->getAutoAcceptDir());
    }

    const QString name = about->getName();
    setWindowTitle(name);
    ui->userName->setText(name);
    ui->publicKey->setText(about->getPublicKey().toString());
    ui->publicKey->setCursorPosition(0); // scroll textline to left
    ui->note->setPlainText(about->getNote());
    ui->statusMessage->setText(about->getStatusMessage());
    // 将头像裁剪为圆形
    updateAvatar();

    connect(&style, &Style::themeReload, this, &AboutFriendForm::reloadTheme);

    reloadTheme();

    // 设置最小尺寸，防止窗口过小
    setMinimumSize(340, 420);
    // 按父窗口大小比例缩放弹窗（约40%宽、60%高），并限制范围
    if (parentWidget()) {
        const QSize parentSize = parentWidget()->size();
        int w = qBound(340, parentSize.width() * 40 / 100, 500);
        int h = qBound(420, parentSize.height() * 60 / 100, 550);
        resize(w, h);
    } else {
        resize(380, 450);
    }

    // 【自定义修改】好友更换头像时实时刷新本窗口头像
    if (Core* core = Widget::getInstance()->getCore()) {
        connect(core, &Core::friendAvatarChanged, this,
                [this](const ToxPk& friendPk, const QByteArray&) {
                    if (friendPk == about->getPublicKey()) {
                        updateAvatar();
                    }
                });
    }
}

void AboutFriendForm::onAutoAcceptDirClicked()
{
    const QString dir = [this] {
        if (!ui->autoacceptfile->isChecked()) {
            return QString{};
        }

        return Popup::getAutoAcceptDir(this, about->getAutoAcceptDir());
    }();

    about->setAutoAcceptDir(dir);
}

void AboutFriendForm::reloadTheme()
{
    const auto baseColor = style.getColor(Style::ColorPalette::GroundBase);
    const auto bgColor = baseColor.name();
    const auto textColor = style.getColor(Style::ColorPalette::MainText).name();
    // 【自定义修改】边框与输入框背景改为基于主背景自适应，修复深色主题灰底灰字、
    // 浅色主题边框不可见问题（原来固定用 groundExtra=#d1d1d1 两主题都不合适）
    const auto borderColor = Style::themedBorder(baseColor).name();

    // 圆角容器样式，圆角跟随全局界面风格（不再写死16px）
    const int aboutRadius = Style::uiStyleRadius();
    m_container->setStyleSheet(QStringLiteral(
        "#aboutContainer {"
        "  background-color: %1;"
        "  border-radius: %3px;"
        "  border: 1px solid %2;"
        "}"
    ).arg(bgColor, borderColor).arg(aboutRadius));

    // 【自定义修改】对话框本体透明，并显式指定内部文字控件颜色。
    // 之前只让 QDialog 透明，内部 QLabel/QCheckBox 等的文字颜色靠父窗口样式表继承，
    // 导致从侧栏(FriendWidget)弹出时继承到深色主题的黑字、在白底下看不见；
    // 而从聊天窗弹出时父链样式正好是浅色故正常。这里不再依赖继承，直接按主题上色。
    const QString inputBg = Style::themedInputBackground(baseColor).name();
    setStyleSheet(QStringLiteral(
        "QDialog { background: transparent; }"
        "QLabel { color: %1; background: transparent; }"
        "QCheckBox { color: %1; background: transparent; }"
        "QRadioButton { color: %1; background: transparent; }"
        "QGroupBox { color: %1; }"
        "QComboBox { color: %1; background: %2; border: 1px solid %3; border-radius: 4px; padding: 2px 6px; }"
        "QComboBox QAbstractItemView { color: %1; background: %2; border: 1px solid %3; padding: 0px; margin: 0px; selection-background-color: %3; }"
        "QComboBox QAbstractItemView::item { padding: 2px 8px; }"
        "QComboBox::drop-down { border: none; }"
        "QPlainTextEdit { color: %1; background: %2; border: 1px solid %3; border-radius: 4px; }"
        "QTextEdit { color: %1; background: %2; border: 1px solid %3; border-radius: 4px; }"
        "QLineEdit { color: %1; background: %2; border: 1px solid %3; border-radius: 4px; padding: 2px 4px; }"
        "QPushButton { color: %1; background: %2; border: 1px solid %3; border-radius: 4px; padding: 3px 10px; }"
        "QPushButton:hover { background: %3; }"
        "QPushButton:disabled { color: %3; }"
    ).arg(textColor, inputBg, borderColor));

    // 【自定义修改】公钥/备注/昵称/状态文字可见性彻底修复。
    // 历史坑：
    //   1) 之前只靠父链 stylesheet 继承，从侧栏弹出时继承到深色黑字，白底看不见；
    //   2) 改用 QPalette 上色，但 dialog 级 stylesheet 同时又给 QLineEdit/QTextEdit
    //      指定了 color，stylesheet 优先级高于 QPalette，两套机制打架、结果不可控。
    // 正解：统一只用 stylesheet，且用 objectName 精确选择器把这几个关键控件的
    // 文字色/背景色写死（含只读态）。只读 QLineEdit 默认取 disabled 文字色会发灰，
    // 这里显式 color 覆盖，保证两主题都清晰。QPalette 逻辑全部移除，避免冲突。
    const QString inputText = textColor;
    ui->publicKey->setStyleSheet(QStringLiteral(
        "QLineEdit#publicKey {"
        "  color: %1; background: %2;"
        "  border: 1px solid %3; border-radius: 4px; padding: 2px 4px;"
        "}"
    ).arg(inputText, inputBg, borderColor));

    ui->note->setStyleSheet(QStringLiteral(
        "QPlainTextEdit#note {"
        "  color: %1; background: %2;"
        "  border: 1px solid %3; border-radius: 4px;"
        "}"
    ).arg(inputText, inputBg, borderColor));

    ui->userName->setStyleSheet(
        QStringLiteral("QLabel#userName { color: %1; background: transparent; }").arg(inputText));
    ui->statusMessage->setStyleSheet(
        QStringLiteral("QLabel#statusMessage { color: %1; background: transparent; }").arg(inputText));
}

void AboutFriendForm::onAutoAcceptDirChanged(const QString& path)
{
    const bool enabled = !path.isNull();
    ui->autoacceptfile->setChecked(enabled);
    ui->selectSaveDir->setEnabled(enabled);
    ui->selectSaveDir->setText(enabled ? path : tr("此联系人的自动接收已禁用"));
}


void AboutFriendForm::onAutoAcceptCallClicked()
{
    const int index = ui->autoacceptcall->currentIndex();
    const IFriendSettings::AutoAcceptCallFlags flag{index};
    about->setAutoAcceptCall(flag);
}

/**
 * @brief Sets the AutoConferenceInvite status and saves the settings.
 */
void AboutFriendForm::onAutoConferenceInvite()
{
    about->setAutoConferenceInvite(ui->autoConferenceInvite->isChecked());
}

void AboutFriendForm::onSelectDirClicked()
{
    const QString dir = Popup::getAutoAcceptDir(this, about->getAutoAcceptDir());
    about->setAutoAcceptDir(dir);
}

/**
 * @brief Called when user clicks the bottom OK button, save all settings
 */
void AboutFriendForm::onAcceptedClicked()
{
    about->setNote(ui->note->toPlainText());
}

void AboutFriendForm::onRemoveHistoryClicked()
{
    const bool retYes =
        messageBoxManager.askQuestion(tr("确认"),
                                      tr("确定要清除与 %1 的聊天记录吗？").arg(about->getName()),
                                      /* defaultAns = */ false, /* warning = */ true,
                                      /* yesno = */ true);
    if (!retYes) {
        return;
    }

    const bool result = about->clearHistory();

    if (!result) {
        messageBoxManager.showWarning(
            tr("清除记录"),
            tr("无法清除与 %1 的聊天记录！").arg(about->getName()).toHtmlEscaped());
        return;
    }

    emit historyRemoved();

    ui->removeHistory->setEnabled(false); // For know clearly to has removed the history
}

/* 无边框窗口：边缘拖拽缩放 + 内部拖拽移动 */
void AboutFriendForm::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        const QPoint pos = event->pos();
        const QRect r = rect();
        // 检测是否落在边缘缩放区域
        m_resizeEdges = Qt::Edges();
        if (pos.x() <= RESIZE_MARGIN) m_resizeEdges |= Qt::LeftEdge;
        if (pos.x() >= r.width() - RESIZE_MARGIN) m_resizeEdges |= Qt::RightEdge;
        if (pos.y() <= RESIZE_MARGIN) m_resizeEdges |= Qt::TopEdge;
        if (pos.y() >= r.height() - RESIZE_MARGIN) m_resizeEdges |= Qt::BottomEdge;

        if (m_resizeEdges) {
            m_resizing = true;
        } else {
            m_dragging = true;
            m_dragStartPos = event->globalPosition().toPoint();
        }
        event->accept();
        return;
    }
    QDialog::mousePressEvent(event);
}

void AboutFriendForm::mouseMoveEvent(QMouseEvent* event)
{
    if (m_resizing && (event->buttons() & Qt::LeftButton)) {
        // 边缘拖拽缩放
        const QPoint g = event->globalPosition().toPoint();
        QRect geo = geometry();
        if (m_resizeEdges & Qt::LeftEdge)   geo.setLeft(g.x());
        if (m_resizeEdges & Qt::RightEdge)  geo.setRight(g.x());
        if (m_resizeEdges & Qt::TopEdge)    geo.setTop(g.y());
        if (m_resizeEdges & Qt::BottomEdge) geo.setBottom(g.y());

        // 限制不小于最小尺寸
        if (geo.width() >= minimumWidth() && geo.height() >= minimumHeight()) {
            setGeometry(geo);
        }
        event->accept();
        return;
    }
    if (m_dragging) {
        QPoint delta = event->globalPosition().toPoint() - m_dragStartPos;
        move(pos() + delta);
        m_dragStartPos = event->globalPosition().toPoint();
        event->accept();
        return;
    }

    // 未拖拽时根据鼠标位置更新缩放光标
    const QPoint pos = event->pos();
    const QRect r = rect();
    const bool left   = pos.x() <= RESIZE_MARGIN;
    const bool right  = pos.x() >= r.width() - RESIZE_MARGIN;
    const bool top    = pos.y() <= RESIZE_MARGIN;
    const bool bottom = pos.y() >= r.height() - RESIZE_MARGIN;
    if ((left && top) || (right && bottom)) {
        setCursor(Qt::SizeFDiagCursor);
    } else if ((right && top) || (left && bottom)) {
        setCursor(Qt::SizeBDiagCursor);
    } else if (left || right) {
        setCursor(Qt::SizeHorCursor);
    } else if (top || bottom) {
        setCursor(Qt::SizeVerCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }
    QDialog::mouseMoveEvent(event);
}

void AboutFriendForm::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragging = false;
        m_resizing = false;
        m_resizeEdges = Qt::Edges();
        setCursor(Qt::ArrowCursor);
    }
    QDialog::mouseReleaseEvent(event);
}

void AboutFriendForm::resizeEvent(QResizeEvent* event)
{
    QDialog::resizeEvent(event);
    // 圆角背景板铺满整个窗口
    if (m_container != nullptr) {
        m_container->setGeometry(rect());
        m_container->lower();
    }
    // 关闭按钮固定在右上角
    if (m_closeBtn != nullptr) {
        m_closeBtn->move(width() - m_closeBtn->width() - 8, 8);
        m_closeBtn->raise();
    }
}

AboutFriendForm::~AboutFriendForm()
{
    delete ui;
}

/* 【自定义修改】刷新好友头像：从 about 取最新头像并裁剪为圆形显示 */
void AboutFriendForm::updateAvatar()
{
    QPixmap raw = about->getAvatar();
    if (!raw.isNull()) {
        // 先按比例高质量缩放到显示尺寸（40x40），再裁成圆形，避免小图硬拉伸放大失真
        const int disp = 40;
        QPixmap scaled = raw.scaled(disp, disp, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        const int cx = (scaled.width() - disp) / 2;
        const int cy = (scaled.height() - disp) / 2;
        QPixmap square = scaled.copy(cx, cy, disp, disp);
        QPixmap circular(disp, disp);
        circular.fill(Qt::transparent);
        QPainter painter(&circular);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath clipPath;
        clipPath.addEllipse(0, 0, disp, disp);
        painter.setClipPath(clipPath);
        painter.drawPixmap(0, 0, square);
        painter.end();
        ui->avatar->setPixmap(circular);
    } else {
        ui->avatar->setPixmap(raw);
    }
}
