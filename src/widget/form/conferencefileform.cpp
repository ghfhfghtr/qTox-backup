/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "conferencefileform.h"

#include "src/model/ichatlog.h"
#include "src/core/corefile.h"
#include "src/core/toxfile.h"
#include "src/model/conference.h"
#include "src/platform/folderopener.h"
#include "src/widget/style.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "util/display.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include <QDebug>

ConferenceFileForm::ConferenceFileForm(IChatLog& chatLog, Conference& conference,
                                       Settings& settings, Style& style,
                                       IMessageBoxManager& messageBoxManager_, CoreFile& coreFile_,
                                       QWidget* parent)
    : QDialog(parent)
    , coreFile{coreFile_}
    , messageBoxManager{messageBoxManager_}
{
    setAttribute(Qt::WA_DeleteOnClose);
    setMinimumSize(560, 420);
    resize(640, 480);
    setWindowTitle(tr("%1 - 群组文件").arg(conference.getName()));

    list = new QListWidget(this);
    list->setAlternatingRowColors(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setStyleSheet(style.getStylesheet(QStringLiteral("chatArea/chatHead.qss"), settings));
    connect(list, &QListWidget::itemActivated, this, &ConferenceFileForm::onFileActivated);

    countLabel = new QLabel(this);

    auto* openFolderButton = new QPushButton(tr("打开所在文件夹"), this);
    connect(openFolderButton, &QPushButton::clicked, this, [this]() {
        if (list->currentItem() == nullptr) {
            return;
        }
        const QString filePath = list->currentItem()->data(Qt::UserRole).toString();
        if (filePath.isEmpty()) {
            return;
        }
        const QFileInfo info(filePath);
        const QString dir = info.absolutePath();
        if (!dir.isEmpty()) {
            // 【自定义】打开所在文件夹统一走公用组件，Linux/debian 多后端兜底
            Platform::openFolder(dir);
        }
    });

    auto* closeButton = new QPushButton(tr("关闭"), this);
    connect(closeButton, &QPushButton::clicked, this, &ConferenceFileForm::close);

    auto* buttonLayout = new QHBoxLayout();
    buttonLayout->addWidget(countLabel);
    buttonLayout->addStretch();
    buttonLayout->addWidget(openFolderButton);
    buttonLayout->addWidget(closeButton);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->addWidget(list, 1);
    mainLayout->addLayout(buttonLayout);

    // 一次性加载历史，确保 getNextIdx() 覆盖全部历史消息
    if (chatLog.getNextIdx() > chatLog.getFirstIdx()) {
        chatLog.at(chatLog.getFirstIdx());
    }
    collectFileEntries(chatLog);
    rebuildList();
}

ConferenceFileForm::~ConferenceFileForm() = default;

void ConferenceFileForm::collectFileEntries(IChatLog& chatLog)
{
    entries.clear();
    for (auto idx = chatLog.getFirstIdx(); idx < chatLog.getNextIdx(); ++idx) {
        const ChatLogItem& item = chatLog.at(idx);
        if (item.getContentType() != ChatLogItem::ContentType::fileTransfer) {
            continue;
        }
        const ChatLogFile& file = item.getContentAsFile();
        FileEntry entry;
        entry.fileName = file.file.fileName;
        entry.filePath = file.file.filePath;
        entry.senderName = item.getDisplayName();
        entry.timestamp = file.timestamp;
        entry.size = file.file.progress.getFileSize();
        entry.finished = file.file.status == ToxFile::FINISHED;
        entries.append(entry);
    }
}

void ConferenceFileForm::rebuildList()
{
    list->clear();
    for (const FileEntry& entry : entries) {
        const QString timeText = entry.timestamp.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        const QString sizeText = getHumanReadableSize(entry.size);
        const QString statusText = entry.finished ? QStringLiteral("✓") : QStringLiteral("…");
        const QString text =
            QStringLiteral("%1\n%2 · %3 · %4  %5")
                .arg(entry.fileName, entry.senderName, timeText, sizeText, statusText);

        auto* item = new QListWidgetItem(text, list);
        item->setData(Qt::UserRole, entry.filePath);
        if (entry.finished) {
            item->setToolTip(entry.filePath);
        } else {
            item->setToolTip(tr("传输未完成，本地文件可能不可用"));
        }
    }
    countLabel->setText(tr("共 %1 个文件").arg(entries.size()));
}

void ConferenceFileForm::onFileActivated(QListWidgetItem* item)
{
    const QString filePath = item->data(Qt::UserRole).toString();
    if (filePath.isEmpty()) {
        return;
    }
    messageBoxManager.confirmExecutableOpen(QFileInfo(filePath));
}
