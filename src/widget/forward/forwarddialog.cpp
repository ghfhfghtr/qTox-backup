/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "forwarddialog.h"

#include "src/conferencelist.h"
#include "src/core/core.h"
#include "src/friendlist.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/persistence/smileypack.h"
#include "src/widget/emoticonswidget.h"
#include "src/widget/style.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobiledialogbuttons.h"
#endif
#include "src/widget/tool/popupwindowshape.h"
#include "util/errorlog.h"

#include <QCheckBox>
#include <QDialog>
#include <QFrame>
#include <QHoverEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScreen>
#include <QStackedWidget>
#include <QTextEdit>
#include <QVBoxLayout>

namespace Forward {

namespace {

/** 头像边长 */
constexpr int kAvatarSize = 26;

/** 无边框窗口的拖拽过滤器：让标题栏可以拖着对话框走 */
class DragFilter : public QObject
{
public:
    explicit DragFilter(QDialog* dlg, QObject* parent = nullptr)
        : QObject(parent)
        , dlg_(dlg)
    {}

    bool eventFilter(QObject* obj, QEvent* event) override
    {
        if (dlg_ == nullptr) {
            return false;
        }
        switch (event->type()) {
        case QEvent::MouseButtonPress: {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                dragging_ = true;
                dragStart_ = me->globalPosition().toPoint() - dlg_->pos();
                return false;
            }
            break;
        }
        case QEvent::MouseMove:
            if (dragging_) {
                auto* me = static_cast<QMouseEvent*>(event);
                dlg_->move(me->globalPosition().toPoint() - dragStart_);
                return true;
            }
            break;
        case QEvent::MouseButtonRelease:
            dragging_ = false;
            return false;
        default:
            break;
        }
        return false;
    }

private:
    QDialog* dlg_ = nullptr;
    bool dragging_ = false;
    QPoint dragStart_;
};

/**
 * @brief 对话框配色
 *
 * 从主题取色集中抽出来，组装样式表时复用，避免各处重复取色。
 */
struct Palette {
    QColor ground;      ///< 背景色
    QColor border;      ///< 边框色（白底下也能看见）
    QColor text;        ///< 主文字色
    QColor status;      ///< 强调色（分组标题、次要文字）
    QColor accent;      ///< 主按钮色
    QColor scroll;      ///< 滚动条把手色
    QColor scrollHover; ///< 滚动条把手悬停色
};

/** 按当前主题取一套配色 */
Palette collectPalette(Style& style)
{
    Palette p;
    p.ground = style.getColor(Style::ColorPalette::GroundBase);
    const bool light = Style::isLightColor(p.ground);
    p.scroll = QColor(light ? QStringLiteral("#66404040") : QStringLiteral("#4dc8c8c8"));
    p.scrollHover = QColor(light ? QStringLiteral("#a0404040") : QStringLiteral("#80c8c8c8"));
    p.border = Style::themedBorder(p.ground);
    p.text = style.getColor(Style::ColorPalette::MainText);
    p.status = style.getColor(Style::ColorPalette::StatusActive);
    p.accent = style.controlAccent(Style::ColorPalette::TransferGood);
    return p;
}

/** 对话框与列表的共用样式表 */
QString buildStyleSheet(const Palette& p)
{
    return QStringLiteral(
               "QDialog { background: %1; border: 1px solid %2; border-radius: %8px; }"
               "QLabel#sectionTitle { font-size: 10px; font-weight: bold; color: %3;"
               "  padding: 4px 12px 2px; }"
               "QCheckBox { background: transparent; color: %4; font-size: 12px;"
               "  padding: 9px 10px; spacing: 8px; border: none; }"
               "QCheckBox:hover { background: %2; border-radius: 6px; }"
               "QCheckBox::indicator { width: 16px; height: 16px; border: 2px solid %2;"
               "  border-radius: 8px; background: transparent; }"
               "QCheckBox::indicator:hover { background: %2; }"
               "QCheckBox::indicator:checked { background: %5; border-color: %5; }"
               "QScrollArea { background: transparent; border: none; }"
               "QScrollBar:vertical { background: transparent; width: 4px; border-radius: 2px; }"
               "QScrollBar::handle:vertical { background: %6; border-radius: 2px;"
               "  min-height: 16px; }"
               "QScrollBar::handle:vertical:hover { background: %7; }"
               "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }")
        .arg(p.ground.name(), p.border.name(), p.status.name(), p.text.name())
        .arg(p.accent.name(), p.scroll.name(), p.scrollHover.name())
        .arg(PopupWindowShape::radius());
}

/** 小圆按钮（返回、关闭、表情）的统一样式 */
QString buildRoundButtonSheet(const QColor& textColor, const QColor& borderColor, int fontSize)
{
    return QStringLiteral(
               "QPushButton { border-radius: 12px; background: transparent; color: %1;"
               "  font-size: %2 px; border: none; }"
               "QPushButton:hover { background: %3; }")
        .arg(textColor.name())
        .arg(fontSize)
        .arg(borderColor.name());
}

/** 主操作按钮（下一步、发送）的统一样式 */
QString buildPrimaryButtonSheet(const Palette& p)
{
    return QStringLiteral(
               "QPushButton { background: %1; color: %2; border: none; border-radius: 6px;"
               "  font-size: 12px; font-weight: bold; padding: 2px 16px; }"
               "QPushButton:hover { background: %3; }")
        .arg(p.accent.name(), p.text.name(), p.border.name());
}

/** 次要按钮（全选、取消全选）的统一样式 */
QString buildSecondaryButtonSheet(const Palette& p)
{
    return QStringLiteral(
               "QPushButton { background: %1; border: 1px solid %2; border-radius: 6px;"
               "  color: %3; font-size: 12px; padding: 2px 10px; }"
               "QPushButton:hover { background: %2; }")
        .arg(p.ground.name(), p.border.name(), p.text.name());
}

/**
 * @brief 构建标题栏（标题文字 + 可拖拽 + 关闭按钮）
 *
 * @return 标题栏控件，调用方负责加入主布局
 */
QWidget* buildTitleBar(QDialog& dlg, const QString& title, const Palette& p)
{
    auto* titleBar = new QWidget;
    titleBar->setFixedHeight(34);
    titleBar->setStyleSheet("background: transparent;");
    titleBar->setCursor(Qt::SizeAllCursor);
    titleBar->installEventFilter(new DragFilter(&dlg, titleBar));

    auto* layout = new QHBoxLayout(titleBar);
    layout->setContentsMargins(10, 0, 6, 0);

    auto* label = new QLabel(title);
    label->setStyleSheet(
        QStringLiteral("font-size: 13px; font-weight: 600; color: %1;").arg(p.text.name()));
    layout->addWidget(label);
    layout->addStretch();

    auto* closeBtn = new QPushButton(QStringLiteral("\u00D7"));
    closeBtn->setProperty("qtoxPopupCloseButton", true);
    closeBtn->setStyleSheet(buildRoundButtonSheet(p.text, p.border, 14) + QStringLiteral("QPushButton { min-height: 0px; min-width: 0px; padding: 0px; }"));
    closeBtn->setFixedSize(24, 24);
    closeBtn->setCursor(Qt::PointingHandCursor);
    QObject::connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    layout->addWidget(closeBtn);

    return titleBar;
}

/**
 * @brief 在滚动列表里加一个"好友"/"群聊"分组标题
 */
void appendSectionTitle(QVBoxLayout* layout, const QString& title)
{
    auto* label = new QLabel(title);
    label->setObjectName("sectionTitle");
    layout->addWidget(label);
}

/**
 * @brief 在滚动列表里加一个目标行（头像 + 复选框）
 */
void appendTargetRow(QVBoxLayout* layout, QWidget* icon, const QString& name,
                     const Target& target, QList<Target>& targets, QList<QCheckBox*>& checks)
{
    auto* row = new QWidget;
    row->setStyleSheet("background: transparent;");

    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(8, 2, 8, 2);
    rowLayout->setSpacing(8);

    icon->setFixedSize(kAvatarSize, kAvatarSize);
    rowLayout->addWidget(icon);

    auto* check = new QCheckBox(name);
    check->setObjectName("targetCheck");
    check->setCursor(Qt::PointingHandCursor);
    check->setChecked(false);
    rowLayout->addWidget(check, 1);

    targets.append(target);
    checks.append(check);
    layout->addWidget(row);
}

} // namespace

void Dialog::exec(const Context& ctx, const EntryList& entries)
{
    if (entries.isEmpty()) {
        ErrorLog::record(QStringLiteral("forward_send"),
                       QStringLiteral("没有可转发的内容，未打开对话框"), 1);
        return;
    }

    const Palette palette = collectPalette(ctx.style);

    QDialog dlg(ctx.parent);
    dlg.setWindowTitle(QObject::tr("转发消息"));
    dlg.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::CustomizeWindowHint);
    PopupWindowShape::apply(&dlg, ctx.style);
    dlg.setModal(true);
    dlg.setStyleSheet(buildStyleSheet(palette));

    auto* mainLayout = new QVBoxLayout(&dlg);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    auto* stack = new QStackedWidget;
    mainLayout->addWidget(buildTitleBar(dlg, QObject::tr("转发消息"), palette), 0);

    // ================= 第一步：勾选好友与群聊 =================
    auto* page1 = new QWidget;
    page1->setStyleSheet("background: transparent;");
    auto* page1Layout = new QVBoxLayout(page1);
    page1Layout->setContentsMargins(0, 0, 0, 0);
    page1Layout->setSpacing(0);

    TargetList targets = TargetBuilder::collect(ctx.friendList, ctx.conferenceList, ctx.profile,
                                                kAvatarSize);
    QList<QCheckBox*> targetChecks;

    auto* scrollArea = new QScrollArea;
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setAutoFillBackground(false);
    scrollArea->viewport()->setAutoFillBackground(false);

    auto* listWidget = new QWidget;
    listWidget->setStyleSheet("background: transparent;");
    auto* listLayout = new QVBoxLayout(listWidget);
    listLayout->setContentsMargins(0, 2, 0, 4);
    listLayout->setSpacing(0);

    // 注意：下面建行时会把目标追加进 targets，不能直接边遍历 targets 边追加。
    // 先按类型拆成两份快照，再各自遍历，最后才回填 targets。
    TargetList friendTargets;
    TargetList conferenceTargets;
    for (const Target& target : targets) {
        if (target.type == Target::Type::Friend) {
            friendTargets.append(target);
        } else {
            conferenceTargets.append(target);
        }
    }

    appendSectionTitle(listLayout, QObject::tr("好友"));
    for (const Target& target : friendTargets) {
        auto* icon = new QLabel;
        icon->setPixmap(target.avatar);
        appendTargetRow(listLayout, icon, target.name, target, targets, targetChecks);
    }

    appendSectionTitle(listLayout, QObject::tr("群聊"));
    for (const Target& target : conferenceTargets) {
        auto* icon = new QLabel;
        icon->setPixmap(target.avatar);
        appendTargetRow(listLayout, icon, target.name, target, targets, targetChecks);
    }

    listLayout->addStretch();
    scrollArea->setWidget(listWidget);
    page1Layout->addWidget(scrollArea, 1);

    // 底部：全选 / 取消全选 / 下一步
    auto* page1Buttons = new QHBoxLayout;
    page1Buttons->setContentsMargins(8, 4, 8, 6);
    page1Buttons->setSpacing(6);

    auto* selectAllBtn = new QPushButton(QObject::tr("全选"));
    auto* selectNoneBtn = new QPushButton(QObject::tr("取消全选"));
    auto* nextBtn = new QPushButton(QObject::tr("下一步"));
    selectAllBtn->setStyleSheet(buildSecondaryButtonSheet(palette));
    selectNoneBtn->setStyleSheet(buildSecondaryButtonSheet(palette));
    nextBtn->setStyleSheet(buildPrimaryButtonSheet(palette));
    for (QPushButton* b : {selectAllBtn, selectNoneBtn, nextBtn}) {
        b->setCursor(Qt::PointingHandCursor);
    }

    QObject::connect(selectAllBtn, &QPushButton::clicked, &dlg, [&targetChecks]() {
        for (QCheckBox* cb : targetChecks) {
            cb->setChecked(true);
        }
    });
    QObject::connect(selectNoneBtn, &QPushButton::clicked, &dlg, [&targetChecks]() {
        for (QCheckBox* cb : targetChecks) {
            cb->setChecked(false);
        }
    });
    // 至少勾一个才允许进入下一步
    QObject::connect(nextBtn, &QPushButton::clicked, &dlg, [&targetChecks, stack]() {
        for (QCheckBox* cb : targetChecks) {
            if (cb->isChecked()) {
                stack->setCurrentIndex(1);
                return;
            }
        }
    });

    page1Buttons->addWidget(selectAllBtn);
    page1Buttons->addWidget(selectNoneBtn);
    page1Buttons->addStretch(1);
    page1Buttons->addWidget(nextBtn);
#ifdef Q_OS_ANDROID
    page1Layout->addWidget(MobileDialogButtons::wrapRow(page1Buttons));
#else
    page1Layout->addLayout(page1Buttons);
#endif
    stack->addWidget(page1);

    // ================= 第二步：预览内容 + 编辑 + 发送 =================
    auto* page2 = new QWidget;
    page2->setStyleSheet("background: transparent;");
    auto* page2Layout = new QVBoxLayout(page2);
    page2Layout->setContentsMargins(10, 4, 10, 8);
    page2Layout->setSpacing(6);

    auto* topRow = new QHBoxLayout;
    topRow->setContentsMargins(0, 0, 0, 0);

    auto* backBtn = new QPushButton(QStringLiteral("\u2190"));
    backBtn->setFixedSize(24, 24);
    backBtn->setCursor(Qt::PointingHandCursor);
    backBtn->setStyleSheet(buildRoundButtonSheet(palette.text, palette.border, 14));
    QObject::connect(backBtn, &QPushButton::clicked, &dlg, [stack]() { stack->setCurrentIndex(0); });
    topRow->addWidget(backBtn);

    auto* targetLabel = new QLabel;
    targetLabel->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: bold;"
                                              " color: %1; padding-left: 4px;")
                                   .arg(palette.text.name()));
    topRow->addWidget(targetLabel, 1);

    auto* emojiBtn = new QPushButton(QStringLiteral("\U0001F60A"));
    emojiBtn->setFixedSize(24, 24);
    emojiBtn->setCursor(Qt::PointingHandCursor);
    emojiBtn->setStyleSheet(QStringLiteral(
                                 "QPushButton { border-radius: 12px; background: transparent;"
                                 "  font-size: 14px; border: none; }"
                                 "QPushButton:hover { background: %1; }")
                                 .arg(palette.border.name()));
    topRow->addWidget(emojiBtn);

    page2Layout->addLayout(topRow);

    // 原消息预览（转发的第一条，多条时给出总条数）
    auto* previewTitle = new QLabel(QObject::tr("要转发的内容"));
    previewTitle->setStyleSheet(
        QStringLiteral("font-size: 10px; font-weight: bold; color: %1; border: none;")
            .arg(palette.status.name()));
    page2Layout->addWidget(previewTitle);

    if (entries.size() > 1) {
        auto* countLabel = new QLabel(QObject::tr("共 %1 条消息，将按原样依次发出").arg(entries.size()));
        countLabel->setStyleSheet(
            QStringLiteral("font-size: 11px; color: %1;").arg(palette.status.name()));
        page2Layout->addWidget(countLabel);
    }

    // 所见即所发：预填原文，用户可直接改写或追加
    auto* contentEdit = new QTextEdit;
    contentEdit->setMinimumHeight(90);
    contentEdit->setPlainText(entries.first().content);
    contentEdit->setStyleSheet(QStringLiteral(
                                    "QTextEdit { background: %1; border: 1px solid %2;"
                                    "  border-radius: 6px; padding: 4px 6px;"
                                    "  font-size: 12px; color: %3; }")
                                    .arg(palette.ground.name(), palette.border.name(),
                                         palette.text.name()));
    page2Layout->addWidget(contentEdit, 1);

    // 表情面板：懒创建后长期复用，避免每次点击都重建
    QPointer<EmoticonsWidget> emoticons = nullptr;
    // 面板指针按引用捕获：按值捕获会变成 const，无法在 lambda 内首次赋值
    QObject::connect(emojiBtn, &QPushButton::clicked, &dlg, [&]() {
        if (ctx.smileyPack.getEmoticons().empty()) {
            return;
        }

        // 与聊天输入区共用分片加载面板，首批就绪后立即显示。
        if (emoticons.isNull()) {
            emoticons = new EmoticonsWidget(ctx.smileyPack, ctx.settings, ctx.style, &dlg);
            QObject::connect(emoticons.data(), &EmoticonsWidget::insertEmoticon, contentEdit,
                             [contentEdit](const QString& str) {
                                 contentEdit->insertPlainText(str);
                             });
        }

        // 面板定位在对话框中心，避免遮住要编辑的内容
        EmoticonsWidget* const panel = emoticons.data();
        if (panel == nullptr) {
            return;
        }
        const QRect dlgRect = dlg.frameGeometry();
        const QPoint pos(dlgRect.center().x(), dlgRect.center().y() - panel->sizeHint().height() / 2);

        panel->resetView();
        panel->popup(pos);
    });

    // 多条转发的其余内容：一次性发出，编辑框只作用于第一条
    QStringList contents;
    contents.append(entries.first().content);
    for (int i = 1; i < entries.size(); ++i) {
        contents.append(entries.at(i).content);
    }

    auto* sendBtn = new QPushButton(QObject::tr("发送"));
    sendBtn->setFixedHeight(28);
    sendBtn->setCursor(Qt::PointingHandCursor);
    sendBtn->setStyleSheet(buildPrimaryButtonSheet(palette));
    page2Layout->addWidget(sendBtn);

    QObject::connect(sendBtn, &QPushButton::clicked, &dlg, [&]() {
        QStringList payload = contents;
        payload[0] = contentEdit->toPlainText().trimmed();
        if (payload[0].isEmpty()) {
            ErrorLog::record(QStringLiteral("forward_send"),
                       QStringLiteral("内容为空，未发送"), 1);
            return;
        }

        TargetList chosen;
        for (int i = 0; i < targetChecks.size(); ++i) {
            if (targetChecks.at(i)->isChecked()) {
                chosen.append(targets.at(i));
            }
        }
        if (chosen.isEmpty()) {
            ErrorLog::record(QStringLiteral("forward_send"),
                       QStringLiteral("未勾选目标，未发送"), 2);
            return;
        }

        const SendReport report = Dispatcher::send(ctx.core, chosen, payload);
        if (report.hasSent()) {
            dlg.accept();
        }
    });
    stack->addWidget(page2);
    stack->setCurrentIndex(0);

    mainLayout->addWidget(stack, 1);

    // 切到第二步时，把第一步勾选的目标名列出来
    QObject::connect(stack, &QStackedWidget::currentChanged, &dlg,
                     [&targetLabel, &targets, &targetChecks](int page) {
                         if (page != 1) {
                             return;
                         }
                         QStringList names;
                         for (int i = 0; i < targetChecks.size(); ++i) {
                             if (targetChecks.at(i)->isChecked()) {
                                 names.append(targets.at(i).name);
                             }
                         }
                         const QString text = names.isEmpty() ? QString() : names.join(", ");
                         targetLabel->setText(text);
                         targetLabel->setToolTip(names.isEmpty() ? QString() : names.join("\n"));
                     });

    dlg.setFixedSize(300, entries.size() > 1 ? 460 : 400);
    Style::scaleUiTree(&dlg);
#ifdef Q_OS_ANDROID
    MobileDialogButtons::prepare(&dlg);
    if (auto* screen = dlg.screen()) {
        const QSize available = screen->availableGeometry().size() - QSize(24, 24);
        dlg.setMinimumSize(0, 0);
        dlg.setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        dlg.resize(qMin(available.width(), qMax(dlg.width(), dlg.sizeHint().width())),
                   qMin(available.height(), qMax(dlg.height(), dlg.sizeHint().height())));
    }
#endif
    dlg.exec();
}

} // namespace Forward
