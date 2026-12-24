/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include <QFontInfo>
#include "chatmessage.h"

#include "content/typingindicator.h"

#include "chatlinecontentproxy.h"
#include "textformatter.h"

#include "content/broken.h"
#include "content/filetransferwidget.h"
#include "content/image.h"
#include "content/notificationicon.h"
#include "content/spinner.h"
#include "content/text.h"
#include "content/threedotsbutton.h"
#include "content/timestamp.h"
#include "content/voicemessageplayer.h"
#include "src/persistence/history.h"
#include "src/persistence/settings.h"
#include "src/persistence/smileypack.h"
#include "src/widget/style.h"
#include "src/widget/tool/identicon.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

#include <memory>

#define NAME_COL_WIDTH 90.0
#define TIME_COL_WIDTH 90.0

static constexpr int SENDER_AVATAR_SIZE = 35;

namespace {

/* Crop, scale and round the sender avatar; empty images return a transparent placeholder (for hidden columns) */
QPixmap makeRoundedAvatar(QPixmap src, int size)
{
    if (src.isNull()) {
        QPixmap blank(size, size);
        blank.fill(Qt::transparent);
        return blank;
    }

    // 【性能优化】同一源头像在同一尺寸下只圆角一次。
    //
    // 【修复·群聊头像串号】此前 key 的算法是错的：
    //     (quint64(src.cacheKey()) << 32) ^ quint32(size)
    // 而 QPixmap::cacheKey() 本身就是 (ser_no << 32) | detach_no —— 高 32 位
    // 正是用来区分不同 pixmap 的 ser_no。再左移 32 位会让 ser_no 全部溢出丢失，
    // 只剩 detach_no << 32；而绝大多数 pixmap 的 detach_no 为 0（仅 detach 时递增），
    // 于是 key 退化成常数 size，**所有发送者共用同一个缓存条目**：
    // 谁先渲染谁的头像被缓存，之后所有人都拿到它，表现为群聊里互相显示对方头像。
    //
    // 改为用 QPair 完整保留 cacheKey，不做任何截断。
    static QHash<QPair<quint64, int>, QPixmap> roundedAvatarCache;
    const auto cacheKey = qMakePair(src.cacheKey(), size);
    QPixmap cached = roundedAvatarCache.value(cacheKey);
    if (!cached.isNull()) {
        return cached;
    }

    const int dpr = static_cast<int>(qMax(1.0, src.devicePixelRatio()));
    const int hiSize = size * dpr;

    const int side = qMin(src.width(), src.height());
    src = src.copy((src.width() - side) / 2, (src.height() - side) / 2, side, side);
    src = src.scaled(hiSize, hiSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    QPixmap rounded(hiSize, hiSize);
    rounded.setDevicePixelRatio(dpr);
    rounded.fill(Qt::transparent);
    QPainter painter(&rounded);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
#ifdef Q_OS_ANDROID
    // QPainter uses logical coordinates on a DPR-scaled pixmap.
    path.addEllipse(QRectF(0, 0, size, size));
#else
    path.addRoundedRect(0, 0, hiSize, hiSize, hiSize / 2.0, hiSize / 2.0);
#endif
    painter.setClipPath(path);
    painter.drawPixmap(0, 0, src);
    roundedAvatarCache.insert(cacheKey, rounded);
    // 【修复·无界增长】该表是 static 且原先永不淘汰：好友/群成员越多、头像改得
    // 越频繁，条目只增不减，源 pixmap 早已释放却仍驻留一份圆角副本。设一个宽松
    // 上限，超出即整表清空——渲染是批量进行的，偶发清空的代价可忽略，换取内存
    // 不再单调增长。
    constexpr int kMaxRoundedAvatarCacheEntries = 512;
    if (roundedAvatarCache.size() > kMaxRoundedAvatarCacheEntries) {
        roundedAvatarCache.clear();
    }
    return rounded;
}

} // namespace


ChatMessage::ChatMessage(DocumentCache& documentCache_, Settings& settings_, Style& style_)
    : documentCache{documentCache_}
    , settings{settings_}
    , style{style_}
{
}

ChatMessage::~ChatMessage() = default;

void ChatMessage::setSenderAvatar(const QPixmap& avatar)
{
    if (hasSenderAvatar()) {
        senderAvatarImage->setPixmap(makeRoundedAvatar(avatar, SENDER_AVATAR_SIZE));
    }
}

bool ChatMessage::hasSenderAvatar() const
{
    return !senderAvatarImage.isNull() && getContent(0) == senderAvatarImage.data();
}

Image* ChatMessage::createSenderAvatar(const QPixmap& avatar, bool centered)
{
    senderAvatarImage = new Image(QSize(SENDER_AVATAR_SIZE, SENDER_AVATAR_SIZE),
                                  makeRoundedAvatar(avatar, SENDER_AVATAR_SIZE));
    senderAvatarImage->setCentered(centered);
    return senderAvatarImage.data();
}

ChatMessage::Ptr ChatMessage::createChatMessage(const QString& sender, const QString& rawMessage,
                                                 MessageType type, bool isMe, MessageState state,
                                                 const QDateTime& date, DocumentCache& documentCache,
                                                 SmileyPack& smileyPack, Settings& settings,
                                                 Style& style, bool colorizeName,
                                                  QPixmap senderAvatar, bool isRead,
                                                  const QString& replyContent,
                                                  const QString& replySenderName,
                                                  const QString& replyToId,
                                                  bool showSenderInfo,
                                                  bool bubbleTopLabel,
                                                   bool reserveAvatarSpace,
                                                   const QStringList& reactions)
{
    ChatMessage::Ptr msg = std::make_shared<ChatMessage>(documentCache, settings, style);
    msg->setMessageDate(date);
    msg->setCopySenderName(sender);
    Q_UNUSED(isRead);

    QString text = rawMessage.toHtmlEscaped();
    QString senderText = sender;

    auto textType = Text::NORMAL;

    // garbage after \0
    if (settings.getHidePostNullSuffix()) {
        text = TextFormatter::processPostNullSuffix(text, true);
    }

    // smileys
    if (settings.getUseEmoticons())
        text = smileyPack.smileyfied(text);

    // quotes (green text)
    text = detectQuotes(text, type);
    text = TextFormatter::highlightURI(text);

    // text styling
    const Settings::StyleType styleType = settings.getStylePreference();
    if (styleType != Settings::StyleType::NONE) {
        text = TextFormatter::applyMarkdown(text, styleType == Settings::StyleType::WITH_CHARS);
    }
    if (!reactions.isEmpty()) {
        QStringList safeReactions;
        for (const QString& reaction : reactions) safeReactions.append(reaction.toHtmlEscaped());
        text += QStringLiteral("<br/><span>") + safeReactions.join(QStringLiteral("  "))
            + QStringLiteral("</span>");
    }

    switch (type) {
    case NORMAL:
        text = wrapDiv(text, "msg");
        break;
    case ACTION:
        textType = Text::ACTION;
        senderText = "*";
        text = wrapDiv(QString("%1 %2").arg(sender.toHtmlEscaped(), text), "action");
        msg->setAsAction();
        break;
    case ALERT:
        text = wrapDiv(text, "alert");
        break;
    }

    // Note: Eliding cannot be enabled for RichText items. (QTBUG-17207)
    const QFont baseFont = settings.getChatMessageFont();
    QFont authorFont = baseFont;
    if (isMe)
        authorFont.setBold(true);

    QColor color = style.getColor(Style::ColorPalette::MainText);
    if (colorizeName) {
        const QByteArray hash = QCryptographicHash::hash(sender.toUtf8(), QCryptographicHash::Sha256);
        auto lightness = color.lightnessF();
        // Adapt as good as possible to Light/Dark themes
        lightness = lightness * 0.5f + 0.3f;

        // Magic values
        color.setHslF(Identicon::bytesToColor(hash.left(Identicon::IDENTICON_COLOR_BYTES)), 1.0,
                      lightness);

        if (!isMe && textType == Text::NORMAL) {
            textType = Text::CUSTOM;
        }
    }

    // 引用回复卡片（Signal 风格，与气泡相辅相成）：
    //   左竖条 + 作者名 = 被引用消息发送者的主题强调色；
    //   卡片背景 = 气泡底色的"深色同系变体"（保留色相、饱和度适度、亮度压暗），
    //              默认主题：浅蓝/灰气泡 → 深蓝卡片；深色主题 → 更深蓝，跟随主题整套换色；
    //   卡片文字 = 按卡片自身明度取黑/白，任何主题都清晰可读。
    //   气泡模式：卡片由 Text::paint 直接绘制，横向铺满气泡内容区，与气泡等宽，
    //              不受引用消息本身长短影响；非气泡模式退回 HTML 卡片。
    //   字体大小 = 跟随"设置 → 用户界面 → 聊天文字区域 → 基础字体"，与消息正文一致。
    QString replyCardSenderName;
    QString replyCardContent;
    QColor replyCardSenderRaw;
    if (!replyContent.isEmpty()) {
        const QColor senderColor = (colorizeName && color.isValid())
            ? color
            : style.getColor(Style::ColorPalette::Action);
        replyCardSenderRaw = senderColor;
        // 被引用内容：只留前 160 字，避免卡片撑太长
        const QString plainContent = replyContent.length() > 160
            ? replyContent.left(160) + QStringLiteral("…")
            : replyContent;
        replyCardSenderName = replySenderName;
        replyCardContent = plainContent;

        if (settings.getChatLayoutStyle() != Settings::ChatLayoutStyle::Bubble) {
            // 非气泡模式：仍用 HTML 卡片嵌入文本流（配色与气泡一致：跟随当前主题）
            // 统一用"发出方气泡色"作基调派生卡片色，进出方向一致
            const QColor bubbleBg = style.getColor(Style::ColorPalette::ChatBubbleOutgoing);
            const QColor cardBg = style.replyCardBackground(bubbleBg);
            const QColor cardText = Style::replyCardTextColor(cardBg);
            const QColor authorColor = Style::replyCardAuthorColor(cardBg, senderColor);
            const int replyFontPx = QFontInfo(baseFont).pixelSize();
            QString replyHtml = QStringLiteral(
                "<div style=\"border-left:4px solid %1; padding:6px 10px; margin:2px 0;"
                " background:%2; border-radius:8px;\">"
            ).arg(senderColor.name(), cardBg.name());
            if (!replySenderName.isEmpty()) {
                replyHtml += QStringLiteral(
                    "<div style=\"font-size:%1px; font-weight:bold; color:%2; overflow:hidden;"
                    " text-overflow:ellipsis; white-space:nowrap; margin-bottom:1px;\">%3</div>"
                ).arg(replyFontPx).arg(authorColor.name()).arg(replySenderName.toHtmlEscaped());
            }
            replyHtml += QStringLiteral(
                "<div style=\"font-size:%1px; color:%2; overflow:hidden;"
                " text-overflow:ellipsis; display:-webkit-box; -webkit-line-clamp:3;"
                " -webkit-box-orient:vertical; word-break:break-word;\">%3</div>"
            ).arg(replyFontPx).arg(cardText.name(), plainContent.toHtmlEscaped());
            replyHtml += QStringLiteral("</div>");
            text = replyHtml + text;
        }
    }

    if (settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble) {
        msg->bubbleMode = true;
        if (isMe) {
            // 自己：col0=气泡（右对齐贴右）
            msg->contentColumn = 0;
            msg->timeColumn = -1;
        } else if (!showSenderInfo) {
            // 【自定义】单聊：对方不显示头像和名字，无头像列，直接气泡左对齐。
            // 【自定义·对齐修复】群聊折叠消息（同一人连发的第 2 条起）：头像不再画，
            // 但按头像同宽留一段空列占位（空图占位，不取头像、零开销），使后续每条
            // 气泡的左缘与第一条气泡（头像右侧）对齐 —— 不留这段空位时，折叠气泡
            // 会顶到头像所在的位置，看起来是"和头像对齐"而不是和第一条消息对齐。
            msg->contentColumn = 0;
            msg->timeColumn = -1;
            if (reserveAvatarSpace) {
                auto* gutter = new Image(QSize(SENDER_AVATAR_SIZE, SENDER_AVATAR_SIZE), QPixmap());
                gutter->setCentered(false);
                msg->addColumn(gutter,
                               ColumnFormat(SENDER_AVATAR_SIZE, ColumnFormat::FixedSize,
                                            ColumnFormat::Left, ColumnFormat::Middle));
                msg->contentColumn = 1;
            }
        } else {
            // 群聊对方：col0=头像（贴左），col1=气泡（左对齐贴头像）
            msg->contentColumn = 1;
            msg->timeColumn = -1;
            auto* avatar = msg->createSenderAvatar(senderAvatar, false);
            msg->addColumn(avatar,
                           ColumnFormat(SENDER_AVATAR_SIZE, ColumnFormat::FixedSize,
                                        ColumnFormat::Left, ColumnFormat::Middle));
        }

        auto* content =
            new Text(documentCache, settings, style, text, baseFont, false,
                     ((type == ACTION) && isMe) ? QString("%1 %2").arg(sender, rawMessage)
                                                : rawMessage);
        content->setBubbleColor(isMe ? Text::BubbleColor::Outgoing : Text::BubbleColor::Incoming);
        content->setTimeText(date.toString(QStringLiteral("HH:mm")));
        // 【自定义】气泡模式：引用回复卡片由 Text 底层直接绘制（横向铺满气泡、随主题换色）
        if (!replyCardContent.isEmpty()) {
            content->setReplyCard(replyCardSenderName, replyCardSenderRaw, replyCardContent,
                                  replyToId);
        }
        if (!isMe && showSenderInfo && textType != Text::ACTION && bubbleTopLabel) {
            // 【自定义】对方消息：名字在气泡内部顶部（仅群聊显示，连续消息不重复显示）
            content->setTopLabel(sender, color);
        }
        msg->addColumn(content,
                       ColumnFormat(1.0, ColumnFormat::VariableSize,
                                    isMe ? ColumnFormat::Right : ColumnFormat::Left));
        // 【自定义】三点按钮作为气泡子项：自己=气泡左侧，对方=气泡右侧，垂直居中
        auto* dots = new ThreeDotsButton(style, true);
        content->setBubbleDotsButton(dots, isMe);
    } else {
        if (settings.getChatDisplayStyle() == Settings::ChatDisplayStyle::SenderAvatar) {
            msg->addColumn(msg->createSenderAvatar(senderAvatar),
                           ColumnFormat(NAME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
        } else {
            msg->addColumn(new Text(documentCache, settings, style, color, senderText, authorFont, true,
                                    sender, textType),
                           ColumnFormat(NAME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
        }
        msg->addColumn(new Text(documentCache, settings, style, text, baseFont, false,
                                ((type == ACTION) && isMe) ? QString("%1 %2").arg(sender, rawMessage)
                                                           : rawMessage),
                       ColumnFormat(1.0, ColumnFormat::VariableSize));
    }

    // 【自定义】气泡模式不显示右侧时间戳列（timeColumn = -1），只保留已读/未读状态列（col0）
    if (msg->timeColumn < 0) {
        return msg;
    }

    switch (state) {
    case MessageState::complete:
        msg->addColumn(new Timestamp(date, settings.getTimestampFormat(), baseFont, documentCache,
                                     settings, style),
                       ColumnFormat(TIME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
        break;
    case MessageState::pending:
        msg->addColumn(new Spinner(style.getImagePath("chatArea/spinner.svg", settings),
                                   QSize(16, 16), 360.0 / 1.6),
                       ColumnFormat(TIME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
        break;
    case MessageState::broken:
        msg->addColumn(new Broken(style.getImagePath("chatArea/error.svg", settings), QSize(16, 16)),
                       ColumnFormat(TIME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
        break;
    }
    return msg;
}

ChatMessage::Ptr ChatMessage::createChatInfoMessage(const QString& rawMessage,
                                                    SystemMessageType type, const QDateTime& date,
                                                    DocumentCache& documentCache,
                                                    Settings& settings, Style& style)
{
    ChatMessage::Ptr msg = std::make_shared<ChatMessage>(documentCache, settings, style);
    const QString text = rawMessage.toHtmlEscaped();
    const QFont baseFont = settings.getChatMessageFont();

    if (settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble) {
        // 【自定义】气泡模式：Signal 风格系统消息 —— 居中、小字、灰色，无图标无时间戳
        msg->bubbleMode = true;
        msg->contentColumn = 0;
        msg->timeColumn = -1;

        QFont sysFont = baseFont;
        if (baseFont.pixelSize() > 0) {
            sysFont.setPixelSize(qMax(9, qRound(baseFont.pixelSize() * 0.85)));
        } else {
            sysFont.setPointSizeF(qMax(7.0, baseFont.pointSizeF() * 0.85));
        }
        const QColor grey(0x90, 0x90, 0x90);
        const QColor errorRed(0xd6, 0x4d, 0x3a); // Signal 风格的失败红
        auto* sysText = new Text(documentCache, settings, style, type == ERROR ? errorRed : grey,
                                 text, sysFont, false, text, Text::CUSTOM);
        sysText->setFitContentWidth(true);
        // 【自定义】ERROR（发送失败等，与自己相关）显示在右侧；INFO/TYPING 居中
        msg->addColumn(sysText,
                       ColumnFormat(1.0, ColumnFormat::VariableSize,
                                    type == ERROR ? ColumnFormat::Right : ColumnFormat::Center));
        return msg;
    }

    QString img;
    switch (type) {
    case INFO:
        img = style.getImagePath("chatArea/info.svg", settings);
        break;
    case ERROR:
        img = style.getImagePath("chatArea/error.svg", settings);
        break;
    case TYPING:
        img = style.getImagePath("chatArea/typing.svg", settings);
        break;
    }

    msg->addColumn(new Image(QSize(18, 18), img),
                   ColumnFormat(NAME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
    msg->addColumn(new Text(documentCache, settings, style, "<b>" + text + "</b>", baseFont, false, text),
                   ColumnFormat(1.0, ColumnFormat::VariableSize, ColumnFormat::Left));
    msg->addColumn(new Timestamp(date, settings.getTimestampFormat(), baseFont, documentCache,
                                 settings, style),
                   ColumnFormat(TIME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));

    return msg;
}

ChatMessage::Ptr ChatMessage::createFileTransferMessage(const QString& sender, CoreFile& coreFile,
                                                        ToxFile file, bool isMe, const QDateTime& date,
                                                        DocumentCache& documentCache,
                                                        Settings& settings, Style& style,
                                                        IMessageBoxManager& messageBoxManager,
                                                        QPixmap senderAvatar, bool showSenderInfo)
{
    ChatMessage::Ptr msg = std::make_shared<ChatMessage>(documentCache, settings, style);
    msg->setMessageDate(date);
    msg->setCopySenderName(sender);

    const QFont baseFont = settings.getChatMessageFont();
    QFont authorFont = baseFont;
    if (isMe) {
        authorFont.setBold(true);
    }

    const bool bubbleMode = settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble;
    msg->bubbleMode = bubbleMode;

    if (bubbleMode) {
        // 气泡模式：不显示时间戳列；自己=内容右贴+三点按钮，对方=头像+内容左贴+三点按钮
        msg->timeColumn = -1;
        if (isMe || !showSenderInfo) {
            msg->contentColumn = 0;
        } else {
            msg->contentColumn = 1;
            auto* avatar = msg->createSenderAvatar(senderAvatar, false);
            msg->addColumn(avatar,
                           ColumnFormat(SENDER_AVATAR_SIZE, ColumnFormat::FixedSize,
                                        ColumnFormat::Left, ColumnFormat::Middle));
        }
    } else if (settings.getChatDisplayStyle() == Settings::ChatDisplayStyle::SenderAvatar) {
        msg->addColumn(msg->createSenderAvatar(senderAvatar),
                       ColumnFormat(NAME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
    } else {
        msg->addColumn(new Text(documentCache, settings, style, sender, authorFont, true),
                       ColumnFormat(NAME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
    }

    // 【自定义】气泡模式：192×192 方形缩略图组件（图片=实物缩略图、其它=类型图标，名字标签在顶部）
    auto* ftWidget =
        new FileTransferWidget(nullptr, coreFile, file, settings, style, messageBoxManager);
    if (bubbleMode) {
        ftWidget->setBubbleTime(date.toString(QStringLiteral("HH:mm")));
        ftWidget->setBubbleMode(true, isMe ? QString() : sender);
    }
    auto* proxy = new ChatLineContentProxy(ftWidget, 320, 0.6f);
    if (bubbleMode) {
        proxy->setFixedWidthMode(true);
    }
    msg->addColumn(proxy,
                   ColumnFormat(1.0, ColumnFormat::VariableSize,
                                bubbleMode && isMe ? ColumnFormat::Right : ColumnFormat::Left));
    if (bubbleMode) {
        // 【自定义】三点按钮作为气泡子项：自己=左侧，对方=右侧，垂直居中（与文本气泡一致）
        proxy->setBubbleDotsButton(new ThreeDotsButton(style), isMe);
    }

    if (!bubbleMode) {
        msg->addColumn(new Timestamp(date, settings.getTimestampFormat(), baseFont, documentCache,
                                     settings, style),
                       ColumnFormat(TIME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
    }

    return msg;
}

ChatMessage::Ptr ChatMessage::createVoiceMessage(const QString& sender, const ToxFile& file,
                                                  const QDateTime& date, DocumentCache& documentCache,
                                                  Settings& settings, Style& style, bool isMe,
                                                  QPixmap senderAvatar)
{
    ChatMessage::Ptr msg = std::make_shared<ChatMessage>(documentCache, settings, style);
    msg->setMessageDate(date);
    msg->setCopySenderName(sender);

    const QFont baseFont = settings.getChatMessageFont();
    QFont authorFont = baseFont;
    authorFont.setBold(true);

    VoiceMessagePlayer* player = new VoiceMessagePlayer(file.filePath);

    const bool bubbleMode = settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble;
    msg->bubbleMode = bubbleMode;

    if (bubbleMode) {
        // 【自定义】气泡模式：Signal 式横向卡片 + 名字标签 + 发送时间
        player->setBubbleTime(date.toString(QStringLiteral("HH:mm")));
        player->setBubbleMode(true, isMe ? QString() : sender);
        msg->timeColumn = -1;
        if (isMe) {
            msg->contentColumn = 0;
        } else {
            msg->contentColumn = 1;
            auto* avatar = msg->createSenderAvatar(senderAvatar, false);
            msg->addColumn(avatar,
                           ColumnFormat(SENDER_AVATAR_SIZE, ColumnFormat::FixedSize,
                                        ColumnFormat::Left, ColumnFormat::Middle));
        }
    } else {
        player->setMinimumWidth(280);
        if (settings.getChatDisplayStyle() == Settings::ChatDisplayStyle::SenderAvatar) {
            msg->addColumn(msg->createSenderAvatar(senderAvatar),
                           ColumnFormat(NAME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
        } else {
            msg->addColumn(new Text(documentCache, settings, style, sender, authorFont, true),
                           ColumnFormat(NAME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
        }
    }
    player->setFileStatus(file.status == ToxFile::FINISHED,
                          style.getColor(Style::ColorPalette::TransferGood),
                          style.getColor(Style::ColorPalette::TransferBad));

    auto* proxy = new ChatLineContentProxy(player, 280, 0.6f);
    if (bubbleMode) {
        proxy->setFixedWidthMode(true);
    }
    msg->addColumn(proxy,
                   ColumnFormat(1.0, ColumnFormat::VariableSize,
                                bubbleMode && isMe ? ColumnFormat::Right : ColumnFormat::Left));
    if (bubbleMode) {
        // 【自定义】三点按钮作为气泡子项：自己=左侧，对方=右侧，垂直居中（与文本气泡一致）
        proxy->setBubbleDotsButton(new ThreeDotsButton(style), isMe);
    }

    if (!bubbleMode) {
        msg->addColumn(new Timestamp(date, settings.getTimestampFormat(), baseFont, documentCache,
                                     settings, style),
                       ColumnFormat(TIME_COL_WIDTH, ColumnFormat::FixedSize, ColumnFormat::Right));
    }

    return msg;
}

ChatMessage::Ptr ChatMessage::createTypingNotification(DocumentCache& documentCache,
                                                       Settings& settings, Style& style)
{
    auto message = std::make_shared<ChatMessage>(documentCache, settings, style);
    message->addColumn(new TypingIndicator(settings, style),
                       ColumnFormat(1.0, ColumnFormat::VariableSize, ColumnFormat::Left, ColumnFormat::Middle));
    return message;
}

/**
 * @brief Create message placeholder while chat form restructures text
 *
 * It can take a while for chat form to resize large amounts of text, thus
 * a message placeholder is needed to inform users about it.
 *
 * @return created message
 */
ChatMessage::Ptr ChatMessage::createBusyNotification(DocumentCache& documentCache,
                                                     Settings& settings, Style& style)
{
    ChatMessage::Ptr msg = std::make_shared<ChatMessage>(documentCache, settings, style);
    QFont baseFont = settings.getChatMessageFont();
    baseFont.setPixelSize(baseFont.pixelSize() + 2);
    baseFont.setBold(true);

    msg->addColumn(new Text(documentCache, settings, style,
                            QObject::tr("正在重新格式化文本...",
                                        "等待文本被重新格式化"),
                            baseFont, false, ""),
                   ColumnFormat(1.0, ColumnFormat::VariableSize, ColumnFormat::Center));

    return msg;
}

void ChatMessage::markAsDelivered(const QDateTime& time)
{
    // 【自定义】气泡模式：不替换列，直接更新 Text 的送达状态显示 ✓ 图标
    if (bubbleMode && contentColumn >= 0 && contentColumn < getColumnCount()) {
        ChatLineContent* contentItem = getContent(contentColumn);
        if (auto* textItem = qobject_cast<Text*>(contentItem)) {
            textItem->setDeliveryStatus(Text::DeliveryStatus::Delivered);
        }
        return;
    }
    if (timeColumn < 0 || timeColumn >= getColumnCount()) {
        return;
    }
    const QFont baseFont = settings.getChatMessageFont();

    // remove the spinner and replace it by $time
    replaceContent(timeColumn, new Timestamp(time, settings.getTimestampFormat(), baseFont,
                                             documentCache, settings, style));
}

void ChatMessage::markAsBroken()
{
    if (timeColumn < 0 || timeColumn >= getColumnCount()) {
        return; // 气泡模式无时间戳列
    }
    replaceContent(timeColumn,
                   new Broken(style.getImagePath("chatArea/error.svg", settings), QSize(16, 16)));
}

/* Mark the message as recalled: replace the original message content with a grey bubble notice */
void ChatMessage::markAsRecalled(const QString& sender, bool isSelf)
{
    if (contentColumn < 0 || contentColumn >= getColumnCount()) {
        return;
    }
    const QFont baseFont = settings.getChatMessageFont();
    const QString rawNotice = QStringLiteral("%1 撤回了一条消息").arg(sender);
    const QString htmlNotice = QStringLiteral("<p style=\"color:#9a9a9a; font-style:italic;\">%1 撤回了一条消息</p>").arg(sender.toHtmlEscaped());
    auto* noticeContent = new Text(documentCache, settings, style,
                                    htmlNotice, baseFont, false, rawNotice);
    // 【自定义】撤回提示也以气泡载体显示：自己=右侧气泡、对方=左侧气泡，
    // 与普通消息左右方向完全一致；浅色/深色主题文字色自动跟随气泡色板
    noticeContent->setBubbleColor(isSelf ? Text::BubbleColor::Outgoing
                                         : Text::BubbleColor::Incoming);
    setColumnAlignment(contentColumn, isSelf ? ColumnFormat::Right : ColumnFormat::Left);
    replaceContent(contentColumn, noticeContent);
}

void ChatMessage::setColumnAlignment(int col, ColumnFormat::Align hAlign)
{
    ChatLine::setColumnAlignment(col, hAlign);
}

void ChatMessage::markAsEdited()
{
    if (contentColumn < 0 || contentColumn >= getColumnCount()) {
        return;
    }
    ChatLineContent* c = getContent(contentColumn);
    if (!c) return;
    Text* textWidget = qobject_cast<Text*>(c);
    if (!textWidget) return;
    // 【自定义修复】基于 HTML 追加"已编辑"小标记，避免破坏原消息中的 HTML 标签/特殊字符；
    // 同时同步纯文本副本，保证 getText()（复制/收藏内容）一致。
    QString existingHtml = textWidget->getHtml();
    if (existingHtml.contains(QStringLiteral("(已编辑)"))) {
        return;
    }
    textWidget->setTextHtml(existingHtml + QStringLiteral(" <i><small>(已编辑)</small></i>"),
                            textWidget->getText() + QStringLiteral(" (已编辑)"));
}

void ChatMessage::markAsRead()
{
    // 【自定义】气泡模式：将送达状态升级为已读（✓ → ✓✓）
    if (bubbleMode && contentColumn >= 0 && contentColumn < getColumnCount()) {
        ChatLineContent* contentItem = getContent(contentColumn);
        if (auto* textItem = qobject_cast<Text*>(contentItem)) {
            textItem->setDeliveryStatus(Text::DeliveryStatus::Read);
        }
    }
}

QString ChatMessage::toString() const
{
    ChatLineContent* c = getContent(contentColumn);
    if (c != nullptr)
        return c->getText();

    return {};
}

bool ChatMessage::isAction() const
{
    return action;
}

void ChatMessage::setAsAction()
{
    action = true;
}

void ChatMessage::hideSender()
{
    ChatLineContent* c = getContent(0);
    if (c != nullptr)
        c->hide();
}

void ChatMessage::hideDate()
{
    if (timeColumn < 0 || timeColumn >= getColumnCount()) {
        return; // 气泡模式无时间戳列
    }
    ChatLineContent* c = getContent(timeColumn);
    if (c != nullptr)
        c->hide();
}

/* 【自定义】内容所在列索引（气泡模式列布局与普通模式不同） */
int ChatMessage::getContentColumn() const
{
    return contentColumn;
}

bool ChatMessage::isBubbleMode() const
{
    return bubbleMode;
}

QString ChatMessage::detectQuotes(const QString& str, MessageType type)
{
    // detect text quotes
    QStringList messageLines = str.split("\n");
    QString quotedText;
    for (int i = 0; i < messageLines.size(); ++i) {
        // don't quote first line in action message. This makes co-existence of
        // quotes and action messages possible, since only first line can cause
        // problems in case where there is quote in it used.
        if (QRegularExpression(QRegularExpression::anchoredPattern("^(&gt;|＞).*"))
                .match(messageLines[i])
                .hasMatch()) {
            if (i > 0 || type != ACTION)
                quotedText += "<span class=quote>" + messageLines[i] + " </span>";
            else
                quotedText += messageLines[i];
        } else {
            quotedText += messageLines[i];
        }

        if (i < messageLines.size() - 1) {
            quotedText += '\n';
        }
    }

    return quotedText;
}

QString ChatMessage::wrapDiv(const QString& str, const QString& div)
{
    return QString("<p class=%1>%2</p>").arg(div, /*QChar(0x200E) + */ QString(str));
}
