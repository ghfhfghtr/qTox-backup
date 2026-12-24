/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "chatbackgroundselector.h"

#include "src/widget/flowlayout.h"
#include "src/widget/style.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPixmap>
#include <QPixmapCache>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>
#include <QVariant>
#include <QShowEvent>
#include <utility>

namespace {
// 名称与路径放在同一项中，避免平行列表长度不一致导致越界。
QList<std::pair<QString, QString>> initPresetBackgrounds()
{
    QList<std::pair<QString, QString>> presets = {
        {QStringLiteral("仙人掌"), QStringLiteral(":/img/backgrounds/cactus.jpg")},
        {QStringLiteral("青紫渐变"), QStringLiteral(":/img/backgrounds/gradient_05.jpg")},
        {QStringLiteral("蓝紫渐变"), QStringLiteral(":/img/backgrounds/gradient_07.jpg")},
        {QStringLiteral("紫红渐变"), QStringLiteral(":/img/backgrounds/gradient_09.jpg")},
        {QStringLiteral("蓝粉渐变"), QStringLiteral(":/img/backgrounds/gradient_10.jpg")},
        {QStringLiteral("青紫波浪"), QStringLiteral(":/img/backgrounds/gradient_13.jpg")},
    };
    for (int i = 1; i <= 25; ++i) {
        if (i >= 10 && i <= 15) continue;
        presets.append({QStringLiteral("背景 %1").arg(i, 2, 10, QLatin1Char('0')),
                        QStringLiteral(":/img/backgrounds/user_bg_%1.jpg")
                            .arg(i, 2, 10, QLatin1Char('0'))});
    }
    return presets;
}


}

ChatBackgroundSelector::ChatBackgroundSelector(Style& style, QWidget* parent)
    : QWidget(parent)
{
    const QString text = style.getColor(Style::ColorPalette::MainText).name();
    const QString border = style.getColor(Style::ColorPalette::CardBorder).name();
    const QString accent = style.accentOrOriginal(Style::ColorPalette::TransferGood).name();
    setStyleSheet(QStringLiteral(
        "QLabel { color: %1; background: transparent; }"
        "QPushButton { color: %1; background: transparent; border: 1px solid %2;"
        " border-radius: 8px; padding: 6px 10px; }"
        "QPushButton:hover, QPushButton:focus { border-color: %3; }"
        "QPushButton[backgroundPreview=true] { min-width: 64px; max-width: 64px; min-height: 64px; max-height: 64px; border-radius: 32px; border: 2px solid %2; padding: 0; }"
        "QPushButton[backgroundPreview=true]:hover, QPushButton[backgroundPreview=true]:focus,"
        "QPushButton[backgroundPreview=true]:checked { border: 2px solid %3; }"
        "QPushButton[backgroundAction=true], QPushButton[backgroundAction=true]:hover,"
        "QPushButton[backgroundAction=true]:pressed, QPushButton[backgroundAction=true]:focus {"
        " border-radius: 32px; padding: 0; margin: 0; }")
                      .arg(text, border, accent));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    currentLabel = new QLabel(this);
    currentLabel->setTextFormat(Qt::PlainText);
    currentLabel->setWordWrap(true);
    layout->addWidget(currentLabel);

    auto* gallery = new QWidget(this);
    auto* flow = new FlowLayout(gallery, 0, 8, 8);
    flow->setCentered(true);
    for (const auto& preset : initPresetBackgrounds()) {
        auto* button = new QPushButton(gallery);
        button->setProperty("backgroundPreview", true);
        button->setProperty("backgroundPath", preset.second);
        button->setFixedSize(64, 64);
        button->setIconSize(QSize(60, 60));
        button->setCheckable(true);
        button->setToolTip(preset.first);
        button->setAccessibleName(preset.first);
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QPushButton::clicked, this, [this, path = preset.second] {
            setBackground(path);
            emit backgroundChanged(path);
        });
        previews.append(button);
        flow->addWidget(button);
    }
    auto* clear = new QPushButton(tr("清除"), this);
    auto* custom = new QPushButton(tr("本地"), this);
    for (auto* button : {clear, custom}) {
        button->setProperty("backgroundPreview", true);
        button->setProperty("backgroundAction", true);
        button->setProperty("qtoxScaleManagedFixedSize", true);
        // Operation tools and image previews share one 64px circular footprint.
        button->setProperty("qtoxCircularIconSide", 64);
        button->setCursor(Qt::PointingHandCursor);
        // These are icon-only actions in the same gallery as the image previews.
        // The shared circular component owns their shape and ignores generic capsule styling.
        style.applyCircularIconButton(button);
    }
    const auto resizeActions = [this, clear, custom] {
        const int side = previews.isEmpty()
            ? qRound(64 * Style::uiScaleFactor()) : previews.constFirst()->width();
        for (auto* button : {clear, custom}) {
            button->setProperty("qtoxCircularIconSide", side);
            button->setFixedSize(side, side);
        }
        if (isVisible()) loadPreviews();
    };
    resizeActions();
    connect(&style, &Style::themeReload, this, resizeActions);
    clear->setToolTip(tr("清除聊天背景"));
    custom->setToolTip(tr("选择本地图片"));
    clear->setAccessibleName(clear->toolTip());
    custom->setAccessibleName(custom->toolTip());
    // 预设与操作使用同一网格：最后几个预设不再与“清除/本地”分成两行。
    flow->addWidget(clear);
    flow->addWidget(custom);
    layout->addWidget(gallery);
    connect(clear, &QPushButton::clicked, this, [this] {
        setBackground({});
        emit backgroundChanged({});
    });
    connect(custom, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("选择聊天背景"), QDir::homePath(),
            tr("图片 (*.png *.jpg *.jpeg *.bmp *.gif)"));
        if (!path.isEmpty()) {
            setBackground(path);
            emit backgroundChanged(path);
        }
    });
    setBackground({});
}

void ChatBackgroundSelector::showEvent(QShowEvent* event)
{
    // 首次显示前补齐缩略图；隐藏的详情页不解码图片，也不影响首次页面内容显示。
    loadPreviews();
    QWidget::showEvent(event);
}

void ChatBackgroundSelector::loadPreviews()
{
    const qreal ratio = devicePixelRatioF();
    const int pixels = qMax(1, qRound(60 * qMax(qreal(1), Style::uiScaleFactor()) * ratio));
    for (auto* button : previews) {
        const QString path = button->property("backgroundPath").toString();
        const QString key = QStringLiteral("qtox-background-preview:%1:%2:%3")
            .arg(path).arg(pixels).arg(ratio);
        if (button->property("backgroundPreviewKey").toString() == key) continue;
        QPixmap preview;
        if (!QPixmapCache::find(key, &preview)) {
            QImageReader reader(path);
            reader.setAutoTransform(true);
            const QSize originalSize = reader.size();
            if (!originalSize.isValid()) continue;
            reader.setScaledSize(originalSize.scaled(pixels, pixels, Qt::KeepAspectRatioByExpanding));
            const QImage image = reader.read();
            if (image.isNull()) continue;
            const QImage scaled = image.scaled(pixels, pixels, Qt::KeepAspectRatioByExpanding,
                                               Qt::SmoothTransformation);
            preview = QPixmap(pixels, pixels);
            preview.fill(Qt::transparent);
            QPainter painter(&preview);
            painter.setRenderHint(QPainter::Antialiasing);
            QPainterPath clip;
            clip.addEllipse(0, 0, pixels, pixels);
            painter.setClipPath(clip);
            painter.drawImage((pixels - scaled.width()) / 2, (pixels - scaled.height()) / 2, scaled);
            painter.end();
            preview.setDevicePixelRatio(ratio);
            // 使用 Qt 有界缓存；单聊、群聊和主题重建共用小图，不缓存原尺寸图片。
            QPixmapCache::insert(key, preview);
        }
        button->setIcon(QIcon(preview));
        button->setProperty("backgroundPreviewKey", key);
    }
}

void ChatBackgroundSelector::setBackground(const QString& path)
{
    QString name = path.isEmpty() ? tr("使用默认背景") : QFileInfo(path).fileName();
    for (auto* button : previews) {
        const bool selected = !path.isEmpty() && button->property("backgroundPath").toString() == path;
        button->setChecked(selected);
        if (selected) name = button->toolTip();
    }
    currentLabel->setText(tr("当前：%1").arg(name));
    currentLabel->setToolTip(path);
}
