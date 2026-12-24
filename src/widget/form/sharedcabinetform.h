/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "src/core/sharedfilemanager.h"

#include <QPoint>
#include <QSet>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPushButton;
class QToolButton;
class QSpinBox;
class QStackedWidget;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;
class ContentLayout;
class FriendList;
class Settings;
class Style;
class ToggleSwitch;

class SharedCabinetForm final : public QWidget
{
    Q_OBJECT
public:
    SharedCabinetForm(SharedFileManager& manager, Settings& settings, Style& style,
                      FriendList& friendList, QWidget* parent = nullptr);
    ~SharedCabinetForm() override;

    bool isShown() const;
    void show(ContentLayout* contentLayout);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void downloadStarted();

private slots:
    void refreshPeerList();
    void onCabinetTreeSelectionChanged();
    void onCabinetTreeExpanded(QTreeWidgetItem* item);
    void onCabinetTreeContextMenu(const QPoint& pos);
    void onDirectoryListed(uint32_t friendId, const QString& shareId, const QString& relPath,
                           bool accepted, const QList<SharedFile::DirEntry>& entries,
                           const QString& errorReason);
    void onNavigateUp();
    void onRefreshDir();
    void onItemDoubleClicked(QTreeWidgetItem* item, int column);
    void onListItemActivated(QListWidgetItem* item);
    void onFileContextMenu(const QPoint& pos);
    void onDownloadSelected();
    void onUploadSelected();
    void onCopySelected();
    void onOpenDownloadDir();
    void reloadMySharesTable();
    void onAddSharedFolder();
    void onAddSharedFile();
    void onRemoveSharedItem();
    void onEditSharedItem();
    void applyTheme();

private:
    QString effectiveDownloadDir() const;
    QString currentPasscodeFor(uint32_t friendId, const QString& shareId);
    void applyFilter();
    void setViewModeIndex(int index);
    bool canUploadToCurrentRoot() const;
    void uploadLocalFiles(const QStringList& files);
    void populateFolderTree(QTreeWidgetItem* parent, const QList<SharedFile::DirEntry>& entries);
    QTreeWidgetItem* findFriendTreeItem(uint32_t friendId) const;
    QTreeWidgetItem* findRootTreeItem(uint32_t friendId, const QString& shareId) const;
    QTreeWidgetItem* folderItemForPath(uint32_t friendId, const QString& shareId, const QString& relPath) const;
    QList<SharedFile::DirEntry> selectedFileEntries() const;
    void updateUploadAvailability();
    void enqueueItemDownload(const SharedFile::DirEntry& entry);
    void requestOrShowDirectory(uint32_t friendId, const QString& shareId, const QString& relPath);

    SharedFileManager& manager_;
    Settings& settings_;
    Style& style_;
    FriendList& friendList_;

    QWidget* headWidget_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    QTabWidget* tabs_ = nullptr;

    // Tab 1: Browse & Download
    QTreeWidget* cabinetTree_ = nullptr;
    QLabel* uploadStatusLabel_ = nullptr;
    QLineEdit* searchEdit_ = nullptr;
    QPushButton* upBtn_ = nullptr;
    QPushButton* refreshBtn_ = nullptr;
    QPushButton* downloadBtn_ = nullptr;
    QPushButton* uploadBtn_ = nullptr;
    QToolButton* viewMenuBtn_ = nullptr;
    QMenu* viewMenu_ = nullptr;
    QStackedWidget* contentViews_ = nullptr;
    QListWidget* fileListView_ = nullptr;
    QTreeWidget* fileTree_ = nullptr;

    // Tab 2: My Shares
    ToggleSwitch* enableSwitch_ = nullptr;
    ToggleSwitch* authOnlySwitch_ = nullptr;
    ToggleSwitch* allowUploadsSwitch_ = nullptr;
    QTreeWidget* mySharesTree_ = nullptr;
    QPushButton* addShareBtn_ = nullptr;
    QPushButton* manageShareBtn_ = nullptr;
    QLineEdit* downloadDirEdit_ = nullptr;
    QPushButton* browseDownloadDirBtn_ = nullptr;
    QSpinBox* maxConcurrentSpin_ = nullptr;

    uint32_t currentFriendId_ = UINT32_MAX;
    QString currentShareId_;
    QString currentRelPath_;
    QHash<QString, QString> cachedPasscodes_;
    QHash<QString, QList<SharedFile::DirEntry>> directoryCache_;
    QSet<QString> pendingDirectoryPaths_;
    QList<SharedFile::DirEntry> currentEntries_;
    bool rightDragActive_ = false;
    bool rightDragTriggered_ = false;
    QPoint rightDragStartPos_;
};
