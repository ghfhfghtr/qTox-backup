/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sharedcabinetform.h"

#include "src/friendlist.h"
#include "src/model/friend.h"
#include "src/persistence/paths.h"
#include "src/persistence/settings.h"
#include "src/widget/contentlayout.h"
#include "src/widget/form/settings/toggleswitch.h"
#include "src/widget/style.h"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QToolButton>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QShortcut>
#include <QSpinBox>
#include <QStackedWidget>
#include <QSplitter>
#include <QTabWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr int kRelPathRole = Qt::UserRole;
constexpr int kDirectoryLoadedRole = Qt::UserRole + 1;
constexpr int kFileSizeRole = Qt::UserRole + 2;
constexpr int kIsDirectoryRole = Qt::UserRole + 3;
constexpr int kNodeTypeRole = Qt::UserRole + 4;
constexpr int kFriendIdRole = Qt::UserRole + 5;
constexpr int kShareIdRole = Qt::UserRole + 6;

enum CabinetNodeType {
    FriendNode = 0,
    RootNode = 1,
    FolderNode = 2
};

QString formatBytes(qint64 bytes)
{
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    if (bytes < 1024 * 1024) {
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    }
    if (bytes < 1024LL * 1024 * 1024) {
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    }
    return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}
} // namespace

SharedCabinetForm::SharedCabinetForm(SharedFileManager& manager, Settings& settings, Style& style,
                                     FriendList& friendList, QWidget* parent)
    : QWidget(parent)
    , manager_(manager)
    , settings_(settings)
    , style_(style)
    , friendList_(friendList)
{
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    headWidget_ = new QWidget(this);
    auto* headLayout = new QHBoxLayout(headWidget_);
    headLayout->setContentsMargins(12, 8, 12, 8);
    titleLabel_ = new QLabel(tr("共享文件柜"), headWidget_);
    Style::setPageHeadingFont(titleLabel_);
    headLayout->addWidget(titleLabel_);
    headLayout->addStretch();

    tabs_ = new QTabWidget(this);
    tabs_->setMinimumWidth(0);
    tabs_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    tabs_->setTabPosition(QTabWidget::North);
    rootLayout->addWidget(tabs_);

    // === Tab 1: 访问共享文件柜（去掉内置下载队列，下载统一归入“传输的文件”） ===
    auto* browsePage = new QWidget(tabs_);
    browsePage->setMinimumWidth(0);
    auto* browseLayout = new QVBoxLayout(browsePage);
    browseLayout->setContentsMargins(10, 10, 10, 10);
    browseLayout->setSpacing(8);

    auto* splitter = new QSplitter(Qt::Horizontal, browsePage);
    splitter->setMinimumWidth(0);
    splitter->setChildrenCollapsible(false);
    cabinetTree_ = new QTreeWidget(splitter);
    cabinetTree_->setHeaderHidden(true);
    cabinetTree_->setMinimumWidth(110);
    cabinetTree_->setMaximumWidth(280);
    cabinetTree_->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    cabinetTree_->setIndentation(16);
    cabinetTree_->setAnimated(true);
    cabinetTree_->setUniformRowHeights(true);
    cabinetTree_->setContextMenuPolicy(Qt::CustomContextMenu);

    auto* rightPane = new QWidget(splitter);
    rightPane->setMinimumWidth(0);
    auto* rightLayout = new QVBoxLayout(rightPane);
    rightLayout->setContentsMargins(8, 0, 0, 0);
    rightLayout->setSpacing(8);

    auto* navRow = new QHBoxLayout;
    navRow->setSpacing(6);
    upBtn_ = new QPushButton(tr("上级"), rightPane);
    upBtn_->setToolTip(tr("返回上级目录（支持在文件区按住右键向左划、鼠标侧键或 Backspace）"));
    refreshBtn_ = new QPushButton(tr("刷新"), rightPane);
    downloadBtn_ = new QPushButton(tr("下载"), rightPane);
    uploadBtn_ = new QPushButton(tr("上传"), rightPane);
    uploadBtn_->setToolTip(tr("选择或直接拖拽文件到下方目录上传；仅当对方开启上传权限时可用"));
    searchEdit_ = new QLineEdit(rightPane);
    searchEdit_->setPlaceholderText(tr("筛选文件名..."));
    searchEdit_->setMinimumWidth(60);
    searchEdit_->setMaximumWidth(180);
    viewMenuBtn_ = new QToolButton(rightPane);
    viewMenuBtn_->setObjectName(QStringLiteral("sharedCabinetViewMenuBtn"));
    viewMenuBtn_->setAutoRaise(true);
    viewMenuBtn_->setCursor(Qt::PointingHandCursor);
    viewMenuBtn_->setToolTip(tr("切换视图模式"));
    viewMenuBtn_->setFixedSize(28, 28);
    viewMenu_ = new QMenu(viewMenuBtn_);
    auto* viewGroup = new QActionGroup(viewMenu_);
    viewGroup->setExclusive(true);
    auto addViewAction = [&](const QString& label, int index, bool checked) {
        QAction* act = viewMenu_->addAction(label);
        act->setCheckable(true);
        act->setChecked(checked);
        viewGroup->addAction(act);
        connect(act, &QAction::triggered, this, [this, index]() { setViewModeIndex(index); });
    };
    addViewAction(tr("列表"), 0, false);
    addViewAction(tr("详细信息"), 1, true);
    addViewAction(tr("图标"), 2, false);

    navRow->addWidget(upBtn_);
    navRow->addWidget(refreshBtn_);
    navRow->addWidget(downloadBtn_);
    navRow->addWidget(uploadBtn_);
    navRow->addStretch(1);
    navRow->addWidget(searchEdit_);
    navRow->addWidget(viewMenuBtn_);
    rightLayout->addLayout(navRow);

    contentViews_ = new QStackedWidget(rightPane);
    contentViews_->setMinimumWidth(0);
    fileTree_ = new QTreeWidget(contentViews_);
    fileTree_->setMinimumWidth(0);
    fileTree_->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    fileTree_->setColumnCount(4);
    fileTree_->setHeaderLabels({tr("名称"), tr("类型"), tr("大小"), tr("修改时间")});
    fileTree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    fileTree_->setSortingEnabled(true);
    fileTree_->setRootIsDecorated(false);
    fileTree_->setAlternatingRowColors(true);
    fileTree_->setContextMenuPolicy(Qt::CustomContextMenu);
    fileTree_->setAcceptDrops(true);
    fileTree_->viewport()->setAcceptDrops(true);
    fileTree_->header()->setStretchLastSection(false);
    fileTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    fileTree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    fileTree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    fileTree_->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    contentViews_->addWidget(fileTree_);

    fileListView_ = new QListWidget(contentViews_);
    fileListView_->setMinimumWidth(0);
    fileListView_->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    fileListView_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    fileListView_->setContextMenuPolicy(Qt::CustomContextMenu);
    fileListView_->setAcceptDrops(true);
    fileListView_->viewport()->setAcceptDrops(true);
    fileListView_->setViewMode(QListView::ListMode);
    fileListView_->setIconSize(QSize(22, 22));
    fileListView_->setMovement(QListView::Static);
    fileListView_->setResizeMode(QListView::Adjust);
    fileListView_->setSpacing(6);
    fileListView_->setUniformItemSizes(true);
    contentViews_->addWidget(fileListView_);

    fileTree_->installEventFilter(this);
    fileTree_->viewport()->installEventFilter(this);
    fileListView_->installEventFilter(this);
    fileListView_->viewport()->installEventFilter(this);
    rightLayout->addWidget(contentViews_, 1);
    uploadStatusLabel_ = new QLabel(rightPane);
    uploadStatusLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    uploadStatusLabel_->setMinimumWidth(0);
    uploadStatusLabel_->hide();
    rightLayout->addWidget(uploadStatusLabel_);

    splitter->addWidget(cabinetTree_);
    splitter->addWidget(rightPane);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({185, 590});
    browseLayout->addWidget(splitter);

    tabs_->addTab(browsePage, tr("访问共享文件柜"));

    // === Tab 2: 我的共享设置（左侧文字 + 右侧滑动开关，按钮精简合并） ===
    auto* myScroll = new QScrollArea(tabs_);
    myScroll->setWidgetResizable(true);
    myScroll->setFrameShape(QFrame::NoFrame);
    myScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto* myPage = new QWidget(myScroll);
    auto* myLayout = new QVBoxLayout(myPage);
    myLayout->setContentsMargins(14, 14, 14, 14);
    myLayout->setSpacing(12);

    auto* permGroup = new QGroupBox(tr("共享权限"), myPage);
    auto* permLayout = new QVBoxLayout(permGroup);
    permLayout->setSpacing(10);

    enableSwitch_ = new ToggleSwitch(tr("启用共享文件柜"), permGroup);
    enableSwitch_->setToolTip(tr("开启后，授权好友或群成员可只读浏览并下载您共享的目录"));
    enableSwitch_->setChecked(settings_.getSharedCabinetEnabled());
    permLayout->addWidget(enableSwitch_);

    authOnlySwitch_ = new ToggleSwitch(tr("仅授权好友访问"), permGroup);
    authOnlySwitch_->setToolTip(tr("开启后仅允许在好友详情中授权的好友访问；关闭则允许所有已添加好友访问"));
    authOnlySwitch_->setChecked(!settings_.getSharedCabinetAllowAllFriends());
    permLayout->addWidget(authOnlySwitch_);

    allowUploadsSwitch_ = new ToggleSwitch(tr("允许上传"), permGroup);
    allowUploadsSwitch_->setToolTip(tr("开启后，获准访问的好友可上传文件到您的共享文件夹"));
    allowUploadsSwitch_->setChecked(settings_.getSharedCabinetAllowUploads());
    permLayout->addWidget(allowUploadsSwitch_);
    myLayout->addWidget(permGroup);

    auto* listGroup = new QGroupBox(tr("本机共享目录"), myPage);
    listGroup->setToolTip(tr("双击列表项可快速编辑对外显示名称或提取口令"));
    auto* listLayout = new QVBoxLayout(listGroup);
    listLayout->setSpacing(8);
    mySharesTree_ = new QTreeWidget(listGroup);
    mySharesTree_->setMinimumHeight(140);
    mySharesTree_->setColumnCount(3);
    mySharesTree_->setHeaderLabels({tr("对外显示名称"), tr("本机共享路径"), tr("提取口令")});
    mySharesTree_->setRootIsDecorated(false);
    mySharesTree_->setAlternatingRowColors(true);
    mySharesTree_->header()->setStretchLastSection(true);
    mySharesTree_->setColumnWidth(0, 160);
    mySharesTree_->setColumnWidth(1, 320);
    listLayout->addWidget(mySharesTree_, 1);

    auto* shareBtns = new QHBoxLayout;
    addShareBtn_ = new QPushButton(tr("添加共享..."), listGroup);
    auto* addMenu = new QMenu(addShareBtn_);
    addMenu->addAction(tr("添加文件夹 / 硬盘分区"), this, &SharedCabinetForm::onAddSharedFolder);
    addMenu->addAction(tr("添加单个文件"), this, &SharedCabinetForm::onAddSharedFile);
    addShareBtn_->setMenu(addMenu);

    manageShareBtn_ = new QPushButton(tr("管理选中..."), listGroup);
    auto* manageMenu = new QMenu(manageShareBtn_);
    manageMenu->addAction(tr("修改显示名称 / 提取口令"), this, &SharedCabinetForm::onEditSharedItem);
    manageMenu->addAction(tr("移除选中项"), this, &SharedCabinetForm::onRemoveSharedItem);
    manageShareBtn_->setMenu(manageMenu);

    shareBtns->addWidget(addShareBtn_);
    shareBtns->addWidget(manageShareBtn_);
    shareBtns->addStretch();
    listLayout->addLayout(shareBtns);
    myLayout->addWidget(listGroup, 1);

    auto* dlGroup = new QGroupBox(tr("接收与并发"), myPage);
    auto* dlRow = new QHBoxLayout(dlGroup);
    dlRow->addWidget(new QLabel(tr("保存目录:"), dlGroup));
    downloadDirEdit_ = new QLineEdit(effectiveDownloadDir(), dlGroup);
    downloadDirEdit_->setReadOnly(true);
    browseDownloadDirBtn_ = new QPushButton(tr("更改..."), dlGroup);
    dlRow->addWidget(downloadDirEdit_, 1);
    dlRow->addWidget(browseDownloadDirBtn_);
    dlRow->addWidget(new QLabel(tr("最大并发:"), dlGroup));
    maxConcurrentSpin_ = new QSpinBox(dlGroup);
    maxConcurrentSpin_->setRange(1, 5);
    maxConcurrentSpin_->setValue(settings_.getSharedCabinetMaxConcurrent());
    dlRow->addWidget(maxConcurrentSpin_);
    myLayout->addWidget(dlGroup);

    myScroll->setWidget(myPage);
    tabs_->addTab(myScroll, tr("我的共享设置"));

    connect(cabinetTree_, &QTreeWidget::currentItemChanged,
            this, [this]() { onCabinetTreeSelectionChanged(); });
    connect(cabinetTree_, &QTreeWidget::itemExpanded,
            this, &SharedCabinetForm::onCabinetTreeExpanded);
    connect(cabinetTree_, &QTreeWidget::customContextMenuRequested,
            this, &SharedCabinetForm::onCabinetTreeContextMenu);
    connect(upBtn_, &QPushButton::clicked, this, &SharedCabinetForm::onNavigateUp);
    connect(refreshBtn_, &QPushButton::clicked, this, &SharedCabinetForm::onRefreshDir);
    connect(searchEdit_, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(viewMenuBtn_, &QToolButton::clicked, this, [this]() {
        if (!viewMenu_) {
            return;
        }
        style_.applyThemeToMenu(viewMenu_);
        viewMenu_->exec(viewMenuBtn_->mapToGlobal(QPoint(0, viewMenuBtn_->height())));
    });
    connect(fileTree_, &QTreeWidget::itemDoubleClicked, this, &SharedCabinetForm::onItemDoubleClicked);
    connect(fileListView_, &QListWidget::itemActivated,
            this, &SharedCabinetForm::onListItemActivated);
    connect(fileTree_, &QTreeWidget::customContextMenuRequested, this, &SharedCabinetForm::onFileContextMenu);
    connect(fileListView_, &QListWidget::customContextMenuRequested,
            this, &SharedCabinetForm::onFileContextMenu);
    connect(downloadBtn_, &QPushButton::clicked, this, &SharedCabinetForm::onDownloadSelected);
    connect(uploadBtn_, &QPushButton::clicked, this, &SharedCabinetForm::onUploadSelected);
    connect(mySharesTree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem*, int) {
        onEditSharedItem();
    });

    auto* copyShortcut = new QShortcut(QKeySequence::Copy, rightPane);
    copyShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(copyShortcut, &QShortcut::activated, this, &SharedCabinetForm::onCopySelected);

    connect(enableSwitch_, &ToggleSwitch::toggled, this, [this](bool checked) {
        settings_.setSharedCabinetEnabled(checked);
    });
    connect(authOnlySwitch_, &ToggleSwitch::toggled, this, [this](bool checked) {
        settings_.setSharedCabinetAllowAllFriends(!checked);
    });
    connect(allowUploadsSwitch_, &ToggleSwitch::toggled, this, [this](bool checked) {
        settings_.setSharedCabinetAllowUploads(checked);
    });
    connect(browseDownloadDirBtn_, &QPushButton::clicked, this, [this]() {
        const QString chosen = QFileDialog::getExistingDirectory(this, tr("选择共享文件柜保存目录"),
                                                               effectiveDownloadDir());
        if (!chosen.isEmpty()) {
            settings_.setSharedCabinetDownloadDir(chosen);
            downloadDirEdit_->setText(chosen);
        }
    });
    connect(maxConcurrentSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int val) {
        settings_.setSharedCabinetMaxConcurrent(val);
    });

    connect(&manager_, &SharedFileManager::peersChanged, this, &SharedCabinetForm::refreshPeerList);
    connect(&manager_, &SharedFileManager::directoryListed, this, &SharedCabinetForm::onDirectoryListed);
    connect(&manager_, &SharedFileManager::uploadFinished, this,
            [this](uint32_t friendId, const QString& fileName, bool succeeded, const QString& reason) {
                if (friendId != currentFriendId_) {
                    return;
                }
                uploadStatusLabel_->setText(succeeded ? tr("已上传：%1").arg(fileName)
                                                      : tr("上传失败：%1 %2").arg(fileName, reason));
                uploadStatusLabel_->show();
            });
    connect(&manager_, &SharedFileManager::uploadReceived, this,
            [this](uint32_t friendId, const QString& fileName, bool succeeded, const QString& reason) {
                if (friendId != currentFriendId_) {
                    return;
                }
                uploadStatusLabel_->setText(succeeded ? tr("已收到：%1").arg(fileName)
                                                      : tr("接收失败：%1 %2").arg(fileName, reason));
                uploadStatusLabel_->show();
            });
    style_.connectThemeReload(this, [this] { applyTheme(); });

    reloadMySharesTable();
    refreshPeerList();
    applyTheme();
}

SharedCabinetForm::~SharedCabinetForm() = default;

bool SharedCabinetForm::isShown() const
{
    return isVisible();
}

void SharedCabinetForm::show(ContentLayout* contentLayout)
{
    if (!contentLayout) {
        return;
    }
    contentLayout->mainHead->layout()->addWidget(headWidget_);
    contentLayout->mainContent->layout()->addWidget(this);
    headWidget_->show();
    QWidget::show();
    refreshPeerList();
}

QString SharedCabinetForm::effectiveDownloadDir() const
{
    const QString custom = settings_.getSharedCabinetDownloadDir();
    if (!custom.isEmpty()) {
        return custom;
    }
    return QDir(settings_.getGlobalAutoAcceptDir()).filePath(QStringLiteral("共享下载"));
}

void SharedCabinetForm::applyTheme()
{
    const qreal scale = Style::uiScaleFactor();
    Style::setPageHeadingFont(titleLabel_);
    tabs_->setStyleSheet(QStringLiteral("/* qtox-scaled-theme */\n")
                         + Style::scaleStyleSheet(style_.tabbedPageStyleSheet(), scale)
                         + style_.themeControlStyleSheet(QStringLiteral("settings"))
                         + Style::groupBoxGeometryStyleSheet());
    if (mySharesTree_) {
        mySharesTree_->setColumnWidth(0, qRound(160 * scale));
        mySharesTree_->setColumnWidth(1, qRound(320 * scale));
    }
    if (addShareBtn_ && addShareBtn_->menu()) {
        style_.applyThemeToMenu(addShareBtn_->menu());
    }
    if (manageShareBtn_ && manageShareBtn_->menu()) {
        style_.applyThemeToMenu(manageShareBtn_->menu());
    }
    if (viewMenu_) {
        style_.applyThemeToMenu(viewMenu_);
    }
    const QColor cardBg = style_.getColor(Style::ColorPalette::CardBackground);
    const QColor text = style_.getColor(Style::ColorPalette::MainText);
    const QColor accent = style_.getColor(Style::ColorPalette::Action);
    if (viewMenuBtn_) {
        const int btnSide = qMax(24, qRound(28 * scale));
        const qreal dpr = viewMenuBtn_->devicePixelRatioF();
        QPixmap dotsPm(qRound(btnSide * dpr), qRound(btnSide * dpr));
        dotsPm.setDevicePixelRatio(dpr);
        dotsPm.fill(Qt::transparent);
        {
            QPainter p(&dotsPm);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(text);
            const qreal cx = btnSide * 0.5;
            const qreal cy = btnSide * 0.5;
            const qreal dotR = qMax<qreal>(1.5, 1.7 * scale);
            const qreal step = qMax<qreal>(4.5, 5.2 * scale);
            p.drawEllipse(QPointF(cx, cy - step), dotR, dotR);
            p.drawEllipse(QPointF(cx, cy), dotR, dotR);
            p.drawEllipse(QPointF(cx, cy + step), dotR, dotR);
        }
        viewMenuBtn_->setFixedSize(btnSide, btnSide);
        viewMenuBtn_->setIconSize(QSize(btnSide, btnSide));
        viewMenuBtn_->setIcon(QIcon(dotsPm));
        QColor hoverBg = text;
        hoverBg.setAlpha(Style::isLightColor(cardBg) ? 20 : 32);
        viewMenuBtn_->setStyleSheet(QStringLiteral(
            "QToolButton#sharedCabinetViewMenuBtn { background: transparent; border: none; border-radius: %1px; padding: 0px; }"
            "QToolButton#sharedCabinetViewMenuBtn:hover, QToolButton#sharedCabinetViewMenuBtn:pressed { background: %2; }")
            .arg(btnSide / 2)
            .arg(hoverBg.name(QColor::HexArgb)));
    }
    if (enableSwitch_) {
        enableSwitch_->setThemeColors(cardBg, text, accent);
    }
    if (authOnlySwitch_) {
        authOnlySwitch_->setThemeColors(cardBg, text, accent);
    }
    if (allowUploadsSwitch_) {
        allowUploadsSwitch_->setThemeColors(cardBg, text, accent);
    }
    Style::scaleUiTree(tabs_);
    Style::scaleUiTree(headWidget_);
}

void SharedCabinetForm::setViewModeIndex(int index)
{
    if (!contentViews_ || !fileListView_) {
        return;
    }
    contentViews_->setCurrentIndex(index == 1 ? 0 : 1);
    const bool icons = index == 2;
    fileListView_->setViewMode(icons ? QListView::IconMode : QListView::ListMode);
    fileListView_->setIconSize(icons ? QSize(56, 56) : QSize(22, 22));
    fileListView_->setGridSize(icons ? QSize(112, 96) : QSize());
    fileListView_->setWordWrap(icons);
}

QTreeWidgetItem* SharedCabinetForm::findFriendTreeItem(uint32_t friendId) const
{
    for (int i = 0; i < cabinetTree_->topLevelItemCount(); ++i) {
        auto* item = cabinetTree_->topLevelItem(i);
        if (item->data(0, kNodeTypeRole).toInt() == FriendNode
            && item->data(0, kFriendIdRole).toUInt() == friendId) {
            return item;
        }
    }
    return nullptr;
}

QTreeWidgetItem* SharedCabinetForm::findRootTreeItem(uint32_t friendId, const QString& shareId) const
{
    auto* friendItem = findFriendTreeItem(friendId);
    if (!friendItem) {
        return nullptr;
    }
    for (int i = 0; i < friendItem->childCount(); ++i) {
        auto* rootItem = friendItem->child(i);
        if (rootItem->data(0, kShareIdRole).toString() == shareId) {
            return rootItem;
        }
    }
    return nullptr;
}

void SharedCabinetForm::refreshPeerList()
{
    const uint32_t prevFriend = currentFriendId_;
    const QString prevShare = currentShareId_;
    const QString prevPath = currentRelPath_;

    QSet<uint32_t> expandedFriends;
    QSet<QString> expandedRoots;
    for (int i = 0; i < cabinetTree_->topLevelItemCount(); ++i) {
        auto* fItem = cabinetTree_->topLevelItem(i);
        const uint32_t fId = fItem->data(0, kFriendIdRole).toUInt();
        if (fItem->isExpanded()) {
            expandedFriends.insert(fId);
        }
        for (int j = 0; j < fItem->childCount(); ++j) {
            auto* rItem = fItem->child(j);
            if (rItem->isExpanded()) {
                expandedRoots.insert(QStringLiteral("%1:%2").arg(fId).arg(rItem->data(0, kShareIdRole).toString()));
            }
        }
    }

    QFileIconProvider iconProvider;
    const QIcon dirIcon = iconProvider.icon(QFileIconProvider::Folder);
    const QIcon fileIcon = iconProvider.icon(QFileIconProvider::File);

    {
        const QSignalBlocker treeBlocker(cabinetTree_);
        cabinetTree_->clear();
        const auto peers = manager_.availablePeers();
        for (auto it = peers.constBegin(); it != peers.constEnd(); ++it) {
            const uint32_t fId = it.key();
            const Friend* f = friendList_.findFriend(it->friendPk);
            const QString name = f ? f->getDisplayedName() : QStringLiteral("Friend #%1").arg(fId);
            auto* friendItem = new QTreeWidgetItem(cabinetTree_);
            friendItem->setText(0, QStringLiteral("%1 (%2)").arg(name).arg(it->remoteRoots.size()));
            friendItem->setData(0, kNodeTypeRole, FriendNode);
            friendItem->setData(0, kFriendIdRole, fId);
            friendItem->setChildIndicatorPolicy(it->remoteRoots.isEmpty()
                                                    ? QTreeWidgetItem::DontShowIndicator
                                                    : QTreeWidgetItem::ShowIndicator);
            for (const auto& r : it->remoteRoots) {
                auto* rootItem = new QTreeWidgetItem(friendItem);
                const QString label = r.requiresPasscode ? QStringLiteral("%1 [口令]").arg(r.alias) : r.alias;
                rootItem->setText(0, label);
                rootItem->setIcon(0, r.isDir ? dirIcon : fileIcon);
                rootItem->setData(0, kNodeTypeRole, RootNode);
                rootItem->setData(0, kFriendIdRole, fId);
                rootItem->setData(0, kShareIdRole, r.shareId);
                rootItem->setData(0, kRelPathRole, QString());
                rootItem->setData(0, kDirectoryLoadedRole, false);
                rootItem->setChildIndicatorPolicy(r.isDir ? QTreeWidgetItem::ShowIndicator
                                                          : QTreeWidgetItem::DontShowIndicator);
                if (fId == prevFriend && r.shareId == prevShare && directoryCache_.contains(QString())) {
                    populateFolderTree(rootItem, directoryCache_.value(QString()));
                }
                rootItem->setExpanded(expandedRoots.contains(QStringLiteral("%1:%2").arg(fId).arg(r.shareId)));
            }
            friendItem->setExpanded(expandedFriends.contains(fId));
        }

        if (auto* target = folderItemForPath(prevFriend, prevShare, prevPath)) {
            cabinetTree_->setCurrentItem(target);
        } else if (auto* rootTarget = findRootTreeItem(prevFriend, prevShare)) {
            cabinetTree_->setCurrentItem(rootTarget);
        } else if (auto* friendTarget = findFriendTreeItem(prevFriend)) {
            cabinetTree_->setCurrentItem(friendTarget);
        } else if (cabinetTree_->topLevelItemCount() > 0) {
            cabinetTree_->setCurrentItem(cabinetTree_->topLevelItem(0));
        }
    }

    if (findFriendTreeItem(prevFriend)) {
        const auto st = manager_.peerState(currentFriendId_);
        const bool hasCurrentShare = std::any_of(
            st.remoteRoots.cbegin(), st.remoteRoots.cend(),
            [&](const SharedFile::ShareRootSummary& r) { return r.shareId == currentShareId_; });
        if (!hasCurrentShare) {
            if (!st.remoteRoots.isEmpty()) {
                currentShareId_ = st.remoteRoots.first().shareId;
                currentRelPath_.clear();
                directoryCache_.clear();
                pendingDirectoryPaths_.clear();
                currentEntries_.clear();
                fileTree_->clear();
                fileListView_->clear();
                if (auto* root = findRootTreeItem(currentFriendId_, currentShareId_)) {
                    const QSignalBlocker treeBlocker(cabinetTree_);
                    cabinetTree_->setCurrentItem(root);
                }
                onRefreshDir();
            } else {
                currentShareId_.clear();
                currentRelPath_.clear();
                fileTree_->clear();
                fileListView_->clear();
                directoryCache_.clear();
                pendingDirectoryPaths_.clear();
                currentEntries_.clear();
            }
        }
    } else if (cabinetTree_->topLevelItemCount() > 0) {
        onCabinetTreeSelectionChanged();
    } else {
        currentFriendId_ = UINT32_MAX;
        currentShareId_.clear();
        currentRelPath_.clear();
        fileTree_->clear();
        fileListView_->clear();
        directoryCache_.clear();
        pendingDirectoryPaths_.clear();
        currentEntries_.clear();
    }
    updateUploadAvailability();
}

void SharedCabinetForm::requestOrShowDirectory(uint32_t friendId, const QString& shareId, const QString& relPath)
{
    currentRelPath_ = relPath;
    updateUploadAvailability();
    const auto cached = directoryCache_.constFind(relPath);
    if (cached != directoryCache_.cend()) {
        currentEntries_ = cached.value();
        applyFilter();
        return;
    }
    currentEntries_.clear();
    applyFilter();
    if (friendId == UINT32_MAX || shareId.isEmpty() || pendingDirectoryPaths_.contains(relPath)) {
        return;
    }
    pendingDirectoryPaths_.insert(relPath);
    manager_.requestDirectory(friendId, shareId, relPath, currentPasscodeFor(friendId, shareId));
}

void SharedCabinetForm::onCabinetTreeSelectionChanged()
{
    auto* item = cabinetTree_->currentItem();
    if (!item) {
        updateUploadAvailability();
        return;
    }
    const int nodeType = item->data(0, kNodeTypeRole).toInt();
    const uint32_t newFriendId = item->data(0, kFriendIdRole).toUInt();
    const bool friendChanged = (newFriendId != currentFriendId_);

    if (friendChanged) {
        currentFriendId_ = newFriendId;
        currentShareId_.clear();
        currentRelPath_.clear();
        directoryCache_.clear();
        pendingDirectoryPaths_.clear();
        currentEntries_.clear();
    }

    if (nodeType == FriendNode) {
        if (!friendChanged && !currentShareId_.isEmpty()) {
            updateUploadAvailability();
            return;
        }
        const auto st = manager_.peerState(currentFriendId_);
        if (!st.remoteRoots.isEmpty()) {
            currentShareId_ = st.remoteRoots.first().shareId;
            requestOrShowDirectory(currentFriendId_, currentShareId_, QString());
        } else {
            currentShareId_.clear();
            currentRelPath_.clear();
            fileTree_->clear();
            fileListView_->clear();
            currentEntries_.clear();
            updateUploadAvailability();
        }
        return;
    }

    const QString newShareId = item->data(0, kShareIdRole).toString();
    const QString newRelPath = item->data(0, kRelPathRole).toString();
    const bool shareChanged = (newShareId != currentShareId_);
    if (shareChanged) {
        currentShareId_ = newShareId;
        directoryCache_.clear();
        pendingDirectoryPaths_.clear();
    } else if (!friendChanged && newRelPath == currentRelPath_) {
        return;
    }
    requestOrShowDirectory(currentFriendId_, currentShareId_, newRelPath);
}

void SharedCabinetForm::onCabinetTreeContextMenu(const QPoint& pos)
{
    QMenu menu(this);
    auto* item = cabinetTree_->itemAt(pos);
    if (item) {
        const bool canExpand = item->childCount() > 0
            || item->childIndicatorPolicy() == QTreeWidgetItem::ShowIndicator;
        if (canExpand) {
            const bool expanded = item->isExpanded();
            menu.addAction(expanded ? tr("折叠") : tr("展开"), this, [item, expanded]() {
                item->setExpanded(!expanded);
            });
        }
        const int nodeType = item->data(0, kNodeTypeRole).toInt();
        if (nodeType == RootNode || nodeType == FolderNode) {
            menu.addAction(tr("刷新此目录"), this, [this, item]() {
                cabinetTree_->setCurrentItem(item);
                onRefreshDir();
            });
        }
        menu.addSeparator();
    }
    menu.addAction(tr("全部展开"), this, [this]() {
        cabinetTree_->expandAll();
    });
    menu.addAction(tr("全部折叠"), this, [this]() {
        cabinetTree_->collapseAll();
    });
    menu.addSeparator();
    menu.addAction(tr("刷新共享列表"), this, &SharedCabinetForm::refreshPeerList);
    style_.applyThemeToMenu(&menu);
    menu.exec(cabinetTree_->viewport()->mapToGlobal(pos));
}

QString SharedCabinetForm::currentPasscodeFor(uint32_t friendId, const QString& shareId)
{
    const QString key = QStringLiteral("%1:%2").arg(friendId).arg(shareId);
    if (cachedPasscodes_.contains(key)) {
        return cachedPasscodes_.value(key);
    }
    const auto st = manager_.peerState(friendId);
    for (const auto& r : st.remoteRoots) {
        if (r.shareId == shareId && r.requiresPasscode) {
            bool ok = false;
            const QString pass = QInputDialog::getText(this, tr("输入提取口令"),
                                                       tr("访问「%1」需要提取口令：").arg(r.alias),
                                                       QLineEdit::Password, QString(), &ok);
            if (ok) {
                cachedPasscodes_.insert(key, pass);
                return pass;
            }
        }
    }
    return QString();
}

void SharedCabinetForm::onRefreshDir()
{
    if (currentFriendId_ == UINT32_MAX || currentShareId_.isEmpty()) {
        return;
    }
    const QString descendantPrefix = currentRelPath_.isEmpty()
        ? QString() : currentRelPath_ + QLatin1Char('/');
    for (auto it = directoryCache_.begin(); it != directoryCache_.end();) {
        if (currentRelPath_.isEmpty() || it.key() == currentRelPath_
            || it.key().startsWith(descendantPrefix)) {
            it = directoryCache_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = pendingDirectoryPaths_.begin(); it != pendingDirectoryPaths_.end();) {
        if (currentRelPath_.isEmpty() || *it == currentRelPath_ || it->startsWith(descendantPrefix)) {
            it = pendingDirectoryPaths_.erase(it);
        } else {
            ++it;
        }
    }
    currentEntries_.clear();
    applyFilter();
    if (auto* item = folderItemForPath(currentFriendId_, currentShareId_, currentRelPath_)) {
        item->setData(0, kDirectoryLoadedRole, false);
        while (item->childCount() > 0) {
            delete item->takeChild(0);
        }
        item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    }
    const QString pass = currentPasscodeFor(currentFriendId_, currentShareId_);
    pendingDirectoryPaths_.insert(currentRelPath_);
    manager_.requestDirectory(currentFriendId_, currentShareId_, currentRelPath_, pass);
}

void SharedCabinetForm::onNavigateUp()
{
    if (currentRelPath_.isEmpty()) {
        return;
    }
    const int idx = currentRelPath_.lastIndexOf(QLatin1Char('/'));
    const QString parentPath = idx > 0 ? currentRelPath_.left(idx) : QString();
    if (auto* parent = folderItemForPath(currentFriendId_, currentShareId_, parentPath)) {
        const QSignalBlocker treeBlocker(cabinetTree_);
        cabinetTree_->setCurrentItem(parent);
    }
    requestOrShowDirectory(currentFriendId_, currentShareId_, parentPath);
}

QTreeWidgetItem* SharedCabinetForm::folderItemForPath(uint32_t friendId, const QString& shareId,
                                                      const QString& relPath) const
{
    auto* rootItem = findRootTreeItem(friendId, shareId);
    if (!rootItem) {
        return nullptr;
    }
    if (relPath.isEmpty()) {
        return rootItem;
    }
    QList<QTreeWidgetItem*> pending;
    pending.append(rootItem);
    while (!pending.isEmpty()) {
        QTreeWidgetItem* item = pending.takeLast();
        if (item->data(0, kRelPathRole).toString() == relPath) {
            return item;
        }
        for (int i = 0; i < item->childCount(); ++i) {
            pending.append(item->child(i));
        }
    }
    return nullptr;
}

void SharedCabinetForm::populateFolderTree(QTreeWidgetItem* parent,
                                           const QList<SharedFile::DirEntry>& entries)
{
    if (!parent) {
        return;
    }
    const QSignalBlocker treeBlocker(cabinetTree_);
    const uint32_t friendId = parent->data(0, kFriendIdRole).toUInt();
    const QString shareId = parent->data(0, kShareIdRole).toString();
    QHash<QString, QTreeWidgetItem*> existingChildren;
    for (int i = 0; i < parent->childCount(); ++i) {
        auto* child = parent->child(i);
        existingChildren.insert(child->data(0, kRelPathRole).toString(), child);
    }
    parent->setData(0, kDirectoryLoadedRole, true);
    bool hasSubdirectories = false;
    QFileIconProvider iconProvider;
    for (const auto& entry : entries) {
        if (!entry.isDir) {
            continue;
        }
        hasSubdirectories = true;
        const QString parentPath = parent->data(0, kRelPathRole).toString();
        const QString path = parentPath.isEmpty() ? entry.name
                                                  : parentPath + QLatin1Char('/') + entry.name;
        auto* child = existingChildren.take(path);
        if (!child) {
            child = new QTreeWidgetItem(parent);
            child->setData(0, kNodeTypeRole, FolderNode);
            child->setData(0, kFriendIdRole, friendId);
            child->setData(0, kShareIdRole, shareId);
            child->setData(0, kRelPathRole, path);
            child->setData(0, kDirectoryLoadedRole, false);
            child->setExpanded(false);
        }
        child->setText(0, entry.name);
        child->setIcon(0, iconProvider.icon(QFileIconProvider::Folder));
        if (directoryCache_.contains(path)) {
            populateFolderTree(child, directoryCache_.value(path));
        } else if (!child->data(0, kDirectoryLoadedRole).toBool()) {
            child->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        }
    }
    for (auto* stale : existingChildren) {
        parent->removeChild(stale);
        delete stale;
    }
    parent->setChildIndicatorPolicy(hasSubdirectories ? QTreeWidgetItem::ShowIndicator
                                                     : QTreeWidgetItem::DontShowIndicator);
}

void SharedCabinetForm::onCabinetTreeExpanded(QTreeWidgetItem* item)
{
    if (!item) {
        return;
    }
    const int nodeType = item->data(0, kNodeTypeRole).toInt();
    if (nodeType == FriendNode || item->data(0, kDirectoryLoadedRole).toBool()) {
        return;
    }
    const uint32_t friendId = item->data(0, kFriendIdRole).toUInt();
    const QString shareId = item->data(0, kShareIdRole).toString();
    const QString relPath = item->data(0, kRelPathRole).toString();
    if (friendId == currentFriendId_ && shareId == currentShareId_) {
        const auto cached = directoryCache_.constFind(relPath);
        if (cached != directoryCache_.cend()) {
            populateFolderTree(item, cached.value());
            return;
        }
        if (pendingDirectoryPaths_.contains(relPath)) {
            return;
        }
        pendingDirectoryPaths_.insert(relPath);
    }
    if (friendId == UINT32_MAX || shareId.isEmpty()) {
        return;
    }
    manager_.requestDirectory(friendId, shareId, relPath, currentPasscodeFor(friendId, shareId));
}

void SharedCabinetForm::onDirectoryListed(uint32_t friendId, const QString& shareId, const QString& relPath,
                                          bool accepted, const QList<SharedFile::DirEntry>& entries,
                                          const QString& errorReason)
{
    const bool isCurrentRoot = (friendId == currentFriendId_ && shareId == currentShareId_);
    if (isCurrentRoot) {
        pendingDirectoryPaths_.remove(relPath);
    }
    if (!accepted) {
        cachedPasscodes_.remove(QStringLiteral("%1:%2").arg(friendId).arg(shareId));
        if (isCurrentRoot) {
            directoryCache_.remove(relPath);
        }
        if (auto* item = folderItemForPath(friendId, shareId, relPath)) {
            item->setData(0, kDirectoryLoadedRole, false);
            item->setToolTip(0, errorReason);
        }
        if (isCurrentRoot && relPath == currentRelPath_) {
            currentEntries_.clear();
            applyFilter();
            QMessageBox::warning(this, tr("无法读取共享目录"), errorReason);
        }
        return;
    }
    if (isCurrentRoot) {
        directoryCache_.insert(relPath, entries);
    }
    if (auto* item = folderItemForPath(friendId, shareId, relPath)) {
        item->setToolTip(0, QString());
        populateFolderTree(item, entries);
    }
    if (!isCurrentRoot) {
        return;
    }
    if (relPath == currentRelPath_) {
        currentEntries_ = entries;
        applyFilter();
    }
}

void SharedCabinetForm::applyFilter()
{
    fileTree_->clear();
    fileListView_->clear();
    const QString keyword = searchEdit_->text().trimmed();
    QFileIconProvider iconProvider;
    const QIcon dirIcon = iconProvider.icon(QFileIconProvider::Folder);
    const QIcon fileIcon = iconProvider.icon(QFileIconProvider::File);

    for (const auto& e : currentEntries_) {
        if (!keyword.isEmpty() && !e.name.contains(keyword, Qt::CaseInsensitive)) {
            continue;
        }
        auto* item = new QTreeWidgetItem(fileTree_);
        item->setIcon(0, e.isDir ? dirIcon : fileIcon);
        item->setText(0, e.name);
        item->setText(1, e.isDir ? tr("文件夹") : tr("文件"));
        item->setText(2, e.isDir ? QStringLiteral("-") : formatBytes(e.size));
        item->setText(3, e.mtimeSec > 0
                             ? QDateTime::fromSecsSinceEpoch(e.mtimeSec).toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                             : QStringLiteral("-"));
        item->setData(0, kIsDirectoryRole, e.isDir);
        item->setData(0, kFileSizeRole, e.size);

        auto* listItem = new QListWidgetItem(e.isDir ? dirIcon : fileIcon, e.name, fileListView_);
        listItem->setData(kIsDirectoryRole, e.isDir);
        listItem->setData(kFileSizeRole, e.size);
        listItem->setData(kRelPathRole, e.name);
        if (!e.isDir) {
            listItem->setToolTip(tr("%1\n%2\n%3")
                                     .arg(e.name, formatBytes(e.size),
                                          e.mtimeSec > 0
                                              ? QDateTime::fromSecsSinceEpoch(e.mtimeSec)
                                                    .toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                                              : QStringLiteral("-")));
        }
    }
}

void SharedCabinetForm::enqueueItemDownload(const SharedFile::DirEntry& entry)
{
    if (entry.isDir || currentFriendId_ == UINT32_MAX || currentShareId_.isEmpty()) {
        return;
    }
    const Friend* f = friendList_.findFriend(manager_.peerState(currentFriendId_).friendPk);
    const QString friendFolder = f ? f->getDisplayedName() : QStringLiteral("Friend_%1").arg(currentFriendId_);
    QString subRel = currentRelPath_.isEmpty() ? entry.name : currentRelPath_ + QLatin1Char('/') + entry.name;
    const QString saveDir = QDir(effectiveDownloadDir()).filePath(friendFolder + QLatin1Char('/') + currentRelPath_);
    QDir().mkpath(saveDir);
    const QString savePath = QDir(saveDir).filePath(entry.name);
    const QString pass = currentPasscodeFor(currentFriendId_, currentShareId_);
    manager_.enqueueDownload(currentFriendId_, currentShareId_, subRel, savePath, pass);
}

void SharedCabinetForm::onItemDoubleClicked(QTreeWidgetItem* item, int)
{
    if (!item) {
        return;
    }
    const QString name = item->text(0);
    const bool isDir = item->data(0, kIsDirectoryRole).toBool();
    if (isDir) {
        const QString path = currentRelPath_.isEmpty() ? name : currentRelPath_ + QLatin1Char('/') + name;
        if (auto* folder = folderItemForPath(currentFriendId_, currentShareId_, path)) {
            const QSignalBlocker treeBlocker(cabinetTree_);
            cabinetTree_->setCurrentItem(folder);
        }
        requestOrShowDirectory(currentFriendId_, currentShareId_, path);
    } else {
        SharedFile::DirEntry e;
        e.name = name;
        e.isDir = false;
        e.size = item->data(0, kFileSizeRole).toLongLong();
        enqueueItemDownload(e);
    }
}

void SharedCabinetForm::onListItemActivated(QListWidgetItem* item)
{
    if (!item) {
        return;
    }
    if (item->data(kIsDirectoryRole).toBool()) {
        const QString name = item->text();
        const QString path = currentRelPath_.isEmpty() ? name : currentRelPath_ + QLatin1Char('/') + name;
        if (auto* folder = folderItemForPath(currentFriendId_, currentShareId_, path)) {
            const QSignalBlocker treeBlocker(cabinetTree_);
            cabinetTree_->setCurrentItem(folder);
        }
        requestOrShowDirectory(currentFriendId_, currentShareId_, path);
        return;
    }
    SharedFile::DirEntry entry;
    entry.name = item->text();
    entry.size = item->data(kFileSizeRole).toLongLong();
    enqueueItemDownload(entry);
}

QList<SharedFile::DirEntry> SharedCabinetForm::selectedFileEntries() const
{
    QList<SharedFile::DirEntry> entries;
    if (contentViews_->currentWidget() == fileTree_) {
        for (const auto* item : fileTree_->selectedItems()) {
            SharedFile::DirEntry entry;
            entry.name = item->text(0);
            entry.isDir = item->data(0, kIsDirectoryRole).toBool();
            entry.size = item->data(0, kFileSizeRole).toLongLong();
            entries.append(entry);
        }
    } else {
        for (const auto* item : fileListView_->selectedItems()) {
            SharedFile::DirEntry entry;
            entry.name = item->text();
            entry.isDir = item->data(kIsDirectoryRole).toBool();
            entry.size = item->data(kFileSizeRole).toLongLong();
            entries.append(entry);
        }
    }
    return entries;
}

void SharedCabinetForm::onFileContextMenu(const QPoint& pos)
{
    if (rightDragTriggered_) {
        rightDragTriggered_ = false;
        return;
    }
    QMenu menu(this);
    style_.applyThemeToMenu(&menu);
    menu.addAction(tr("下载选中"), this, &SharedCabinetForm::onDownloadSelected);
    menu.addAction(tr("复制 (Ctrl+C)"), this, &SharedCabinetForm::onCopySelected);
    if (uploadBtn_->isEnabled()) {
        menu.addAction(tr("上传到当前目录"), this, &SharedCabinetForm::onUploadSelected);
    }
    menu.addSeparator();
    menu.addAction(tr("打开保存目录"), this, &SharedCabinetForm::onOpenDownloadDir);
    auto* source = sender() == fileListView_ ? static_cast<QWidget*>(fileListView_->viewport())
                                             : static_cast<QWidget*>(fileTree_->viewport());
    menu.exec(source->mapToGlobal(pos));
}

void SharedCabinetForm::onDownloadSelected()
{
    bool enqueued = false;
    for (const auto& entry : selectedFileEntries()) {
        if (!entry.isDir) {
            enqueueItemDownload(entry);
            enqueued = true;
        }
    }
    if (enqueued) {
        emit downloadStarted();
    }
}

void SharedCabinetForm::onCopySelected()
{
    const auto selected = selectedFileEntries();
    if (selected.isEmpty()) {
        return;
    }
    if (currentFriendId_ == UINT32_MAX) {
        return;
    }
    const Friend* f = friendList_.findFriend(manager_.peerState(currentFriendId_).friendPk);
    const QString friendFolder = f ? f->getDisplayedName() : QStringLiteral("Friend_%1").arg(currentFriendId_);
    const QString saveDir = QDir(effectiveDownloadDir()).filePath(friendFolder + QLatin1Char('/') + currentRelPath_);

    QList<QUrl> readyUrls;
    bool enqueued = false;
    for (const auto& entry : selected) {
        if (entry.isDir) {
            continue;
        }
        const QString name = entry.name;
        const QString localPath = QDir(saveDir).filePath(name);
        if (QFileInfo::exists(localPath)) {
            readyUrls.append(QUrl::fromLocalFile(localPath));
        } else {
            enqueueItemDownload(entry);
            enqueued = true;
        }
    }
    if (!readyUrls.isEmpty()) {
        auto* mime = new QMimeData;
        mime->setUrls(readyUrls);
        QApplication::clipboard()->setMimeData(mime);
    }
    if (enqueued) {
        emit downloadStarted();
    }
}

bool SharedCabinetForm::canUploadToCurrentRoot() const
{
    if (currentFriendId_ == UINT32_MAX || currentShareId_.isEmpty()) {
        return false;
    }
    const auto state = manager_.peerState(currentFriendId_);
    const auto root = std::find_if(
        state.remoteRoots.cbegin(), state.remoteRoots.cend(),
        [&](const SharedFile::ShareRootSummary& entry) { return entry.shareId == currentShareId_; });
    const bool rootIsDirectory = root != state.remoteRoots.cend() && root->isDir;
    return state.online && state.remoteEnabled && state.remoteUploadEnabled && rootIsDirectory;
}

void SharedCabinetForm::uploadLocalFiles(const QStringList& files)
{
    if (files.isEmpty() || !canUploadToCurrentRoot()) {
        return;
    }
    const QString passcode = currentPasscodeFor(currentFriendId_, currentShareId_);
    uploadStatusLabel_->setText(tr("正在请求上传权限…"));
    uploadStatusLabel_->show();
    for (const QString& file : files) {
        manager_.uploadFile(currentFriendId_, currentShareId_, currentRelPath_, file, passcode);
    }
}

void SharedCabinetForm::onUploadSelected()
{
    if (!canUploadToCurrentRoot()) {
        return;
    }
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("选择要上传的文件"));
    uploadLocalFiles(files);
}

void SharedCabinetForm::updateUploadAvailability()
{
    if (!uploadBtn_) {
        return;
    }
    const auto state = manager_.peerState(currentFriendId_);
    const auto root = std::find_if(
        state.remoteRoots.cbegin(), state.remoteRoots.cend(),
        [&](const SharedFile::ShareRootSummary& entry) { return entry.shareId == currentShareId_; });
    const bool rootIsDirectory = root != state.remoteRoots.cend() && root->isDir;
    const bool canUpload = state.online && state.remoteEnabled && state.remoteUploadEnabled
        && rootIsDirectory;
    uploadBtn_->setEnabled(canUpload);
    uploadBtn_->setToolTip(
        canUpload ? tr("选择或拖拽文件上传到当前目录")
                  : rootIsDirectory ? tr("对方尚未开启上传权限") : tr("只能向共享文件夹上传"));
}

bool SharedCabinetForm::eventFilter(QObject* watched, QEvent* event)
{
    const bool isFileView = (watched == fileTree_ || watched == fileTree_->viewport()
                             || watched == fileListView_ || watched == fileListView_->viewport());
    if (!isFileView) {
        return QWidget::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::KeyPress: {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Backspace) {
            onNavigateUp();
            return true;
        }
        break;
    }
    case QEvent::MouseButtonPress: {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::BackButton) {
            onNavigateUp();
            return true;
        }
        if (me->button() == Qt::RightButton) {
            rightDragActive_ = true;
            rightDragTriggered_ = false;
            rightDragStartPos_ = me->globalPosition().toPoint();
        }
        break;
    }
    case QEvent::MouseMove: {
        auto* me = static_cast<QMouseEvent*>(event);
        if (rightDragActive_ && (me->buttons() & Qt::RightButton) && !rightDragTriggered_) {
            const QPoint delta = me->globalPosition().toPoint() - rightDragStartPos_;
            const int threshold = qMax(24, qRound(28 * Style::uiScaleFactor()));
            if (delta.x() <= -threshold && qAbs(delta.x()) > qAbs(delta.y()) * 1.4) {
                rightDragTriggered_ = true;
                onNavigateUp();
                return true;
            }
        }
        break;
    }
    case QEvent::MouseButtonRelease: {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::RightButton && rightDragActive_) {
            rightDragActive_ = false;
            if (rightDragTriggered_) {
                return true;
            }
        }
        break;
    }
    case QEvent::ContextMenu: {
        if (rightDragTriggered_) {
            rightDragTriggered_ = false;
            return true;
        }
        break;
    }
    case QEvent::DragEnter:
    case QEvent::DragMove: {
        auto* de = static_cast<QDropEvent*>(event);
        if (de->mimeData() && de->mimeData()->hasUrls() && canUploadToCurrentRoot()) {
            const auto urls = de->mimeData()->urls();
            const bool hasLocalFile = std::any_of(urls.cbegin(), urls.cend(), [](const QUrl& u) {
                if (!u.isLocalFile()) {
                    return false;
                }
                const QFileInfo fi(u.toLocalFile());
                return fi.exists() && fi.isFile();
            });
            if (hasLocalFile) {
                de->acceptProposedAction();
                return true;
            }
        }
        break;
    }
    case QEvent::Drop: {
        auto* de = static_cast<QDropEvent*>(event);
        if (de->mimeData() && de->mimeData()->hasUrls() && canUploadToCurrentRoot()) {
            QStringList files;
            for (const QUrl& u : de->mimeData()->urls()) {
                if (!u.isLocalFile()) {
                    continue;
                }
                const QFileInfo fi(u.toLocalFile());
                if (fi.exists() && fi.isFile()) {
                    files.append(fi.absoluteFilePath());
                }
            }
            if (!files.isEmpty()) {
                de->acceptProposedAction();
                uploadLocalFiles(files);
                return true;
            }
        }
        break;
    }
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void SharedCabinetForm::onOpenDownloadDir()
{
    const QString dir = effectiveDownloadDir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void SharedCabinetForm::reloadMySharesTable()
{
    mySharesTree_->clear();
    for (const auto& e : settings_.getSharedCabinetEntries()) {
        auto* item = new QTreeWidgetItem(mySharesTree_);
        item->setText(0, e.alias);
        item->setText(1, e.path);
        item->setText(2, e.passcode.isEmpty() ? tr("无") : tr("已设置"));
        item->setData(0, Qt::UserRole, e.id);
    }
}

void SharedCabinetForm::onAddSharedFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("选择要共享的本地文件夹或分区"));
    if (dir.isEmpty()) {
        return;
    }
    if (SharedFile::isSensitiveOrSystemEntry(QFileInfo(dir).fileName(), dir, settings_.getPaths().getAppDataDirPath())) {
        QMessageBox::warning(this, tr("不可共享该目录"), tr("为保护账号安全，不能共享 qTox 配置目录或系统保护目录。"));
        return;
    }
    auto entries = settings_.getSharedCabinetEntries();
    Settings::SharedCabinetEntry e;
    e.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(12);
    e.path = dir;
    e.alias = QFileInfo(dir).fileName();
    if (e.alias.isEmpty()) {
        e.alias = dir;
    }
    entries.append(e);
    settings_.setSharedCabinetEntries(entries);
    reloadMySharesTable();
}

void SharedCabinetForm::onAddSharedFile()
{
    const QString file = QFileDialog::getOpenFileName(this, tr("选择要共享的本地文件"));
    if (file.isEmpty()) {
        return;
    }
    if (SharedFile::isSensitiveOrSystemEntry(QFileInfo(file).fileName(), file, settings_.getPaths().getAppDataDirPath())) {
        QMessageBox::warning(this, tr("不可共享该文件"), tr("为保护账号安全，不能共享 qTox 配置文件或密钥文件。"));
        return;
    }
    auto entries = settings_.getSharedCabinetEntries();
    Settings::SharedCabinetEntry e;
    e.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(12);
    e.path = file;
    e.alias = QFileInfo(file).fileName();
    entries.append(e);
    settings_.setSharedCabinetEntries(entries);
    reloadMySharesTable();
}

void SharedCabinetForm::onEditSharedItem()
{
    auto* item = mySharesTree_->currentItem();
    if (!item) {
        return;
    }
    const QString id = item->data(0, Qt::UserRole).toString();
    auto entries = settings_.getSharedCabinetEntries();
    for (auto& e : entries) {
        if (e.id == id) {
            bool ok = false;
            const QString newAlias = QInputDialog::getText(this, tr("修改对外显示名称"),
                                                           tr("显示名称（不会暴露真实盘符路径）："),
                                                           QLineEdit::Normal, e.alias, &ok);
            if (!ok || newAlias.trimmed().isEmpty()) {
                return;
            }
            const QString newPass = QInputDialog::getText(this, tr("设置提取口令"),
                                                          tr("提取口令（留空表示不设密码）："),
                                                          QLineEdit::Password, e.passcode, &ok);
            if (!ok) {
                return;
            }
            e.alias = newAlias.trimmed();
            e.passcode = newPass;
            settings_.setSharedCabinetEntries(entries);
            reloadMySharesTable();
            return;
        }
    }
}

void SharedCabinetForm::onRemoveSharedItem()
{
    auto* item = mySharesTree_->currentItem();
    if (!item) {
        return;
    }
    const QString id = item->data(0, Qt::UserRole).toString();
    auto entries = settings_.getSharedCabinetEntries();
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [&](const Settings::SharedCabinetEntry& e) { return e.id == id; }),
                  entries.end());
    settings_.setSharedCabinetEntries(entries);
    reloadMySharesTable();
}
