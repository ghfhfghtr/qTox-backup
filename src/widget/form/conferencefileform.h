/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDialog>

#include <QDateTime>
#include <QString>
#include <QVector>

class Conference;
class CoreFile;
class IChatLog;
class IMessageBoxManager;
class QListWidget;
class QListWidgetItem;
class QLabel;
class Settings;
class Style;
class ToxFile;

class ConferenceFileForm final : public QDialog
{
    Q_OBJECT
public:
    ConferenceFileForm(IChatLog& chatLog, Conference& conference, Settings& settings,
                       Style& style, IMessageBoxManager& messageBoxManager, CoreFile& coreFile,
                       QWidget* parent = nullptr);
    ~ConferenceFileForm() override;

private slots:
    void onFileActivated(QListWidgetItem* item);

private:
    struct FileEntry
    {
        QString fileName;
        QString filePath;
        QString senderName;
        QDateTime timestamp;
        qint64 size = 0;
        bool finished = false;
    };

    void collectFileEntries(IChatLog& chatLog);
    void rebuildList();

    QListWidget* list;
    QLabel* countLabel;
    CoreFile& coreFile;
    IMessageBoxManager& messageBoxManager;
    QVector<FileEntry> entries;
};
