/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/form/profileform.h"
#include "src/chatlog/content/typingindicator.h"
#include "src/widget/tool/croppinglabel.h"
#include "src/widget/genericchatroomwidget.h"
#include "src/widget/categorywidget.h"
#include "src/model/profile/iprofileinfo.h"
#include "src/persistence/settings.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/style.h"
#include "src/widget/tool/chatbackgroundselector.h"
#include "src/widget/form/addfriendform.h"
#include "src/widget/form/conferenceinviteform.h"
#include "src/widget/form/settings/toggleswitch.h"
#include "src/widget/contentlayout.h"
#include "src/core/core.h"
#include "mock/mockbootstraplistgenerator.h"
#include "mock/mockcoresettings.h"
#include "src/chatlog/pixmapcache.h"
#include "src/widget/emoticonswidget.h"
#include "src/persistence/smileypack.h"
#include "src/widget/form/settings/generalform.h"
#include "src/widget/form/settings/userinterfaceform.h"
#include "src/updater/installprogressdialog.h"
#include <QProgressBar>
#include <QPainter>

#include <QtTest/QtTest>
#include <QPushButton>
#include <QLineEdit>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QToolButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTextEdit>
#include <QSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QPointer>
#include <QJsonDocument>
#include <QJsonObject>
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

namespace {
qint64 residentBytes()
{
#ifdef Q_OS_WIN
        PROCESS_MEMORY_COUNTERS memory{};
        if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) return memory.WorkingSetSize;
#elif defined(Q_OS_LINUX)
        QFile status("/proc/self/status");
        if (status.open(QIODevice::ReadOnly))
            for (const auto& line : status.readAll().split('\n'))
                if (line.startsWith("VmRSS:")) return line.simplified().split(' ').value(1).toLongLong() * 1024;
#endif
        return -1;
}
class Messages final : public IMessageBoxManager
{
public:
    void showInfo(const QString&, const QString&) override {}
    void showWarning(const QString&, const QString&) override {}
    void showError(const QString&, const QString&) override {}
    bool askQuestion(const QString&, const QString&, bool, bool, bool) override { return false; }
    bool askQuestion(const QString&, const QString&, const QString&, const QString&, bool, bool) override { return false; }
    void confirmExecutableOpen(const QFileInfo&) override {}
};

class ProfileInfo final : public IProfileInfo
{
public:
    mutable int copies = 0;
    bool setPassword(const QString&) override { return true; }
    bool deletePassword() override { return true; }
    bool isEncrypted() const override { return false; }
    void copyId() const override { ++copies; }
    void setUsername(const QString&) override {}
    void setStatusMessage(const QString&) override {}
    QString getProfileName() const override { return "test"; }
    RenameResult renameProfile(const QString&) override { return RenameResult::OK; }
    SaveResult exportProfile(const QString&) const override { return SaveResult::OK; }
    QStringList removeProfile() override { return {}; }
    void logout() override {}
    void destroyAllLocalData() override {}
    void copyQr(const QImage&) const override {}
    SaveResult saveQr(const QImage&, const QString&) const override { return SaveResult::OK; }
    SetAvatarResult setAvatar(const QString&) override { return SetAvatarResult::OK; }
    void removeAvatar() override {}
    QMetaObject::Connection connectTo_idChanged(QObject*, Slot_idChanged) const override { return {}; }
    QMetaObject::Connection connectTo_usernameChanged(QObject*, Slot_usernameChanged) const override { return {}; }
    QMetaObject::Connection connectTo_statusMessageChanged(QObject*, Slot_statusMessageChanged) const override { return {}; }
};

class ChatRow final : public GenericChatroomWidget
{
public:
    ChatRow(Settings& config, Style& theme) : GenericChatroomWidget(false, config, theme, nullptr) {}
    void setAsActiveChatroom() override { setActive(true); }
    void setAsInactiveChatroom() override { setActive(false); }
    void updateStatusLight() override {}
    void resetEventFlags() override {}
    QString getStatusString() const override { return {}; }
    const Chat* getChat() const override { return nullptr; }
};
}

class TestProfileForm : public QObject
{
    Q_OBJECT
private slots:
    void typingAvatarsHaveNoOutline();
    void avatarOnlyCategoryKeepsNameAndArrow();
    void deletingCategoryPreservesHiddenChatRows();
    void scalingAndActions();
    void installProgressNeverInventsPercentages();
    void backgroundRowsStayCentered();
    void requestsShareOnePageAndKeepTheirIdentity();
    void pageHeadingsFollowGlobalScale();
    void profileLayoutAndThemeStayConsistent();
    void backgroundSelectorPerformanceProbe();
    void imageCachePerformanceProbe();
    void imageCachePreservesSizesAndFormats();
    void previewsLoadOnlyWhenShownAndSharePixels();
    void simplifiedSettingsAndEmojiOpening();
    void avatarRowsKeepCenteredAcrossModesAndScaling();
    void profileReflowsAtNarrowWidthsWithoutChangingScale();
};

void TestProfileForm::typingAvatarsHaveNoOutline()
{
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    Style style;
    const int previous = Style::getUiScale();
    for (int scale : {1, 2, 6}) {
        style.setUiScale(scale);
        for (int theme : {0, 1}) {
            style.setThemeColor(theme, 0);
            for (int count : {1, 2}) {
                TypingIndicator indicator(settings, style);
                indicator.setWidth(600);
                QPixmap first(60, 60), second(60, 60);
                first.fill(QColor("#FE1802"));
                second.fill(QColor("#02EE18"));
                QVector<QPair<QPixmap, QString>> peers{{first, QStringLiteral("甲")}};
                if (count == 2) peers.append({second, QStringLiteral("乙")});
                indicator.setParticipants(peers);
                QImage image(indicator.boundingRect().size().toSize(), QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QPainter painter(&image);
                indicator.paint(&painter, nullptr, nullptr);
                painter.end();
                const int y = image.height() / 2;
                const QColor edge = image.pixelColor(0, y);
                QCOMPARE(edge.rgb(), QColor("#FE1802").rgb());
                QVERIFY(edge.alpha() > 200);
                QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
                if (count == 2) {
                    const auto overlapping = image.pixelColor(qRound(24 * Style::uiScaleFactor()), y);
                    QVERIFY(overlapping.green() > 200 && overlapping.red() < 50 && overlapping.blue() < 50);
                }
            }
        }
    }
    style.setUiScale(previous);
}

void TestProfileForm::avatarOnlyCategoryKeepsNameAndArrow()
{
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    Style style;
    const int previous = Style::getUiScale();
    class Category final : public CategoryWidget {
    public:
        Category(Settings& s, Style& t) : CategoryWidget(false, s, t) {}
        using GenericChatItemWidget::nameLabel;
        using GenericChatItemWidget::statusPic;
    };
    for (int scale : {1, 2, 6}) {
        style.setUiScale(scale);
        Category category(settings, style);
        category.setName(QStringLiteral("家人群"), false);
        category.setExpanded(false, false);
        category.setAvatarOnly(true);
        category.resize(qRound(64 * Style::uiScaleFactor()), 100);
        category.show();
        QCoreApplication::processEvents();
        QVERIFY(category.nameLabel->isVisible());
        QVERIFY(category.statusPic.isVisible());
        QVERIFY(category.nameLabel->text().contains(QStringLiteral("家")));
        QVERIFY(category.nameLabel->width() > category.nameLabel->fontMetrics().horizontalAdvance(QStringLiteral("家")));
        QVERIFY(category.nameLabel->geometry().left() > category.statusPic.geometry().right());
        QCOMPARE(category.nameLabel->fullText(), QStringLiteral("家人群"));
        category.setName(QStringLiteral("很长的分组名称也可以悬停查看"), false);
        QCoreApplication::processEvents();
        QVERIFY(!category.nameLabel->text().isEmpty());
        category.setAvatarOnly(false);
        QVERIFY(category.nameLabel->isVisible());
        QVERIFY(!category.isExpanded());
    }
    style.setUiScale(previous);
}

void TestProfileForm::deletingCategoryPreservesHiddenChatRows()
{
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    Style style;
    class Category final : public CategoryWidget {
    public:
        Category(Settings& s, Style& t) : CategoryWidget(false, s, t) {}
        using CategoryWidget::friendOnlineLayout;
        using CategoryWidget::friendOfflineLayout;
        using CategoryWidget::conferenceLayout;
    };
    QWidget destination;
    new QVBoxLayout(&destination);
    for (int round = 0; round < 5; ++round) {
        auto* category = new Category(settings, style);
        QVector<QPointer<ChatRow>> rows;
        for (auto* layout : {category->friendOnlineLayout(), category->friendOfflineLayout(), category->conferenceLayout()}) {
            auto* row = new ChatRow(settings, style);
            layout->addWidget(row);
            row->hide();
            rows.append(row);
        }
        category->setExpanded(false, false);
        category->releaseChatroomWidgets(&destination);
        category->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        for (const auto& row : rows) {
            QVERIFY(row);
            QCOMPARE(row->parentWidget(), &destination);
            QVERIFY(destination.layout()->indexOf(row) >= 0);
            row->show();
            row->reloadTheme();
            row->hide();
            delete row;
        }
        QCOMPARE(destination.layout()->count(), 0);
    }
}

void TestProfileForm::scalingAndActions()
{
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir data;
    QVERIFY(data.isValid());
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    settings.getPaths().setPortable(true);
    ProfileInfo info;
    Style style;
    style.setThemeColor(0, 0);
    const int previousScale = Style::getUiScale();
    style.setUiScale(0);
    QWidget host;
    host.resize(900, 650);
    auto* layout = new QVBoxLayout(&host);
    auto* page = new ProfileForm(&info, settings, style, messages, &host);
    layout->addWidget(page);
    host.show();
    auto* avatar = page->findChild<MaskablePixmapWidget*>("selfAvatar");
    auto* input = page->findChild<QLineEdit*>("rowInput");
    QVERIFY(avatar);
    QVERIFY(input);
    const QSize windowSize = host.size();
    const int initialFont = input->fontMetrics().height();
    ChatRow row(settings, style);
    row.resize(400, row.height());
    row.setAsActiveChatroom();
    row.show();
    for (const int level : {4, 1, 0, 4, 0}) {
        style.setUiScale(level);
        const qreal factor = Style::uiScaleFactor();
        QTRY_COMPARE(avatar->size(), QSize(qRound(88 * factor), qRound(88 * factor)));
        QTRY_COMPARE(input->font().pixelSize(), qRound(13 * factor));
        if (level == 4) QTRY_VERIFY(input->fontMetrics().height() > initialFont);
        auto* backup = page->findChild<ToggleSwitch*>("profileAutoBackup");
        auto* dangerText = page->findChild<QToolButton*>("dangerToggle");
        QVERIFY(backup && dangerText);
        QTRY_COMPARE(backup->font().pixelSize(), Style::getFont(Style::Font::Medium).pixelSize());
        QTRY_COMPARE(dangerText->font().pixelSize(), Style::getFont(Style::Font::Medium).pixelSize());
        QCOMPARE(host.size(), windowSize);
        QTRY_COMPARE(row.height(), qRound(54 * factor));
        const auto image = row.grab().toImage();
        // Background must cover the enlarged row, beyond the old fixed 46px pill.
        QCOMPARE(image.pixelColor(row.width() / 2, qRound(7 * factor)),
                 image.pixelColor(row.width() / 2, row.height() / 2));
    }
    page->hide();
    style.setUiScale(4);
    QCoreApplication::processEvents();
    page->QWidget::show();
    QTRY_COMPARE(avatar->width(), qRound(88 * Style::uiScaleFactor()));
    QTRY_VERIFY(input->fontMetrics().height() > initialFont);
    QCOMPARE(host.size(), windowSize);
    QStringList labels;
    for (auto* button : page->findChildren<QPushButton*>()) labels << button->text();
    QVERIFY(labels.contains(QStringLiteral("手动备份数据库")));
    QVERIFY(labels.contains(QStringLiteral("退出账号")));
    QVERIFY(labels.contains(QStringLiteral("注销账号")));
    QVERIFY(labels.contains(QStringLiteral("导出数据库")));
    QVERIFY(labels.contains(QStringLiteral("修改密码")));
    QVERIFY(!labels.contains(QStringLiteral("保存二维码")));
    QVERIFY(!labels.contains(QStringLiteral("复制二维码")));
    auto* danger = page->findChild<QToolButton*>("dangerToggle");
    QVERIFY(danger);
    QVERIFY(!danger->isChecked());
    QVERIFY(page->findChild<QPushButton*>("rowItemDanger")->isHidden()
            || !page->findChild<QPushButton*>("rowItemDanger")->isVisible());
    for (const auto& removed : {"复制 ID", "分享ID", "选择位置", "重命名档案", "删除档案", "立即备份一次", "打开备份文件夹"})
        QVERIFY2(!labels.contains(QString::fromUtf8(removed)), removed);
    style.setUiScale(previousScale);
    QTest::qWait(100);
    const QString capture = qEnvironmentVariable("QTOX_PROFILE_CAPTURE");
    if (!capture.isEmpty()) QVERIFY(host.grab().save(capture));
}

void TestProfileForm::profileLayoutAndThemeStayConsistent()
{
    QTemporaryDir data;
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    ProfileInfo info;
    Style style;
    style.setUiScale(1);
    style.setThemeColor(0, 0);
    QWidget host;
    host.resize(900, 850);
    auto* layout = new QVBoxLayout(&host);
    auto* page = new ProfileForm(&info, settings, style, messages, &host);
    layout->addWidget(page);
    host.show();
    auto* avatar = page->findChild<MaskablePixmapWidget*>("selfAvatar");
    auto* identity = page->findChild<QWidget*>("profileIdentityCard");
    auto* toggle = page->findChild<ToggleSwitch*>("profileAutoBackup");
    auto* backup = page->findChild<QPushButton*>("profileBackupButton");
    auto buttons = page->findChildren<QPushButton*>("rowItemBtnSm");
    QCOMPARE(buttons.size(), 4);
    QVERIFY(avatar && identity && toggle && backup);
    auto* id = page->findChild<ClickableTE*>("toxIdText");
    QVERIFY(id);
    QTest::mouseClick(id, Qt::LeftButton);
    QCOMPARE(info.copies, 1);
    const QSize size = host.size();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        settings.setThemeColor(theme);
        style.setThemeColor(theme, theme);
        style.applyTheme();
        QTest::qWait(30);
        const QPoint center = avatar->mapTo(page, avatar->rect().center());
        QVERIFY(qAbs(center.x() - page->width() / 2) <= 15);
        QVERIFY(identity->mapTo(page, QPoint()).y() > avatar->mapTo(page, QPoint(0, avatar->height())).y());
        QVERIFY(qAbs(buttons[0]->width() - buttons[1]->width()) <= 1);
        QVERIFY(qAbs(buttons[2]->width() - buttons[3]->width()) <= 1);
        QCOMPARE(buttons[0]->y(), buttons[1]->y());
        QVERIFY(buttons[2]->y() > buttons[0]->y());
        QVERIFY(toggle->width() >= backup->width() - 4);
        QCOMPARE(toggle->palette().color(QPalette::Window), style.getColor(Style::ColorPalette::CardBackground));
        QCOMPARE(host.size(), size);
    }
    style.setThemeColor(0, 0);
    settings.setThemeColor(0);
    for (int scale : {4, 1, 4, 1}) {
        style.setUiScale(scale);
        QTest::qWait(30);
        QVERIFY(qAbs(buttons[0]->width() - buttons[1]->width()) <= 1);
        QCOMPARE(host.size(), size);
    }
}

void TestProfileForm::backgroundSelectorPerformanceProbe()
{
    const QString output = qEnvironmentVariable("QTOX_SELECTOR_PERF_OUTPUT");
    if (output.isEmpty()) QSKIP("Performance probe runs in its own fresh process");

    Style style;
    style.setThemeColor(0, 0);
    style.setUiScale(1);
    const qint64 before = residentBytes();
    QElapsedTimer timer;
    timer.start();
    auto first = std::make_unique<ChatBackgroundSelector>(style);
    auto second = std::make_unique<ChatBackgroundSelector>(style);
    const qint64 constructMs = timer.elapsed();
    const qint64 hiddenBytes = residentBytes();
    timer.restart();
    first->resize(640, 700); first->show();
    second->resize(640, 700); second->show();
    QCoreApplication::processEvents();
    const qint64 visibleMs = timer.elapsed();
    QFile report(output);
    QVERIFY(report.open(QIODevice::WriteOnly));
    report.write(QJsonDocument(QJsonObject{{"initial_rss_bytes", before}, {"hidden_rss_bytes", hiddenBytes},
        {"visible_rss_bytes", residentBytes()}, {"construct_ms", constructMs}, {"show_ms", visibleMs}}).toJson());
}

void TestProfileForm::imageCachePerformanceProbe()
{
    const QString output = qEnvironmentVariable("QTOX_IMAGE_CACHE_PERF_OUTPUT");
    if (output.isEmpty()) QSKIP("Performance probe runs in its own fresh process");
    QTemporaryDir data;
    QStringList paths;
    for (int i = 0; i < 8; ++i) {
        QImage image(2048, 2048, QImage::Format_ARGB32);
        image.fill(QColor::fromHsv(i * 30, 180, 220));
        const QString path = data.filePath(QString::number(i) + ".png");
        QVERIFY(image.save(path));
        paths.append(path);
    }
    const qint64 before = residentBytes();
    QElapsedTimer timer;
    timer.start();
    for (const auto& path : paths) {
        const QPixmap image = PixmapCache::getInstance().get(path, QSize(64, 64));
        QVERIFY(!image.isNull());
        QCOMPARE(image.size(), QSize(64, 64));
    }
    QFile report(output);
    QVERIFY(report.open(QIODevice::WriteOnly));
    report.write(QJsonDocument(QJsonObject{{"initial_rss_bytes", before},
        {"loaded_rss_bytes", residentBytes()}, {"load_ms", timer.elapsed()}}).toJson());
}

void TestProfileForm::imageCachePreservesSizesAndFormats()
{
    QTemporaryDir files;
    QImage image(96, 48, QImage::Format_ARGB32);
    image.fill(QColor(45, 123, 210));
    QStringList paths{QStringLiteral(":/img/contact_dark.svg")};
    for (const auto& format : {"png", "jpg", "bmp"}) {
        const QString path = files.filePath(QStringLiteral("sample.") + QString::fromLatin1(format));
        QVERIFY(image.save(path));
        paths.append(path);
    }
    auto& cache = PixmapCache::getInstance();
    for (const auto& path : paths) {
        for (const QSize size : {QSize(24, 24), QSize(64, 64), QSize(24, 24)}) {
            const auto expected = QIcon(path).pixmap(size);
            const auto actual = cache.get(path, size);
            QVERIFY(!actual.isNull());
            QCOMPARE(actual.toImage(), expected.toImage());
            QCOMPARE(actual.cacheKey(), cache.get(path, size).cacheKey());
        }
    }
    QVERIFY(cache.get(files.filePath("missing.png"), QSize(24, 24)).isNull());
}

void TestProfileForm::previewsLoadOnlyWhenShownAndSharePixels()
{
    Style style;
    style.setThemeColor(0, 0);
    style.setUiScale(1);
    ChatBackgroundSelector first(style), second(style);
    QList<QPushButton*> firstButtons, secondButtons;
    for (auto* button : first.findChildren<QPushButton*>())
        if (button->property("backgroundPath").isValid()) firstButtons.append(button);
    for (auto* button : second.findChildren<QPushButton*>())
        if (button->property("backgroundPath").isValid()) secondButtons.append(button);
    QVERIFY(!firstButtons.isEmpty());
    QCOMPARE(firstButtons.size(), secondButtons.size());
    for (auto* button : firstButtons) QVERIFY(button->icon().isNull());
    first.resize(640, 700); first.show();
    second.resize(640, 700); second.show();
    QCoreApplication::processEvents();
    for (int i = 0; i < qMin(firstButtons.size(), secondButtons.size()); ++i) {
        const auto* left = firstButtons[i];
        const auto* right = secondButtons[i];
        QVERIFY(!left->icon().isNull());
        QCOMPARE(left->icon().pixmap(56, 56).cacheKey(), right->icon().pixmap(56, 56).cacheKey());
    }
    QSignalSpy changed(&first, &ChatBackgroundSelector::backgroundChanged);
    firstButtons.first()->click();
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.first().first().toString(), firstButtons.first()->property("backgroundPath").toString());
}

void TestProfileForm::backgroundRowsStayCentered()
{
    Style style;
    style.setUiScale(1);
    ChatBackgroundSelector selector(style);
    selector.show();
    QSignalSpy changed(&selector, &ChatBackgroundSelector::backgroundChanged);
    for (int width : {480, 345, 660, 480}) {
        selector.resize(width, 1000);
        QCoreApplication::processEvents();
        QMap<int, QList<QPushButton*>> rows;
        QPushButton* clear = nullptr;
        for (auto* button : selector.findChildren<QPushButton*>()) {
            if (button->text() == QStringLiteral("清除")) clear = button;
            if (button->property("backgroundPath").isValid()) rows[button->y()].append(button);
            QCOMPARE(button->width(), button->height());
        }
        QVERIFY(clear);
        for (const auto& row : rows) {
            const auto* first = row.first();
            const auto* last = row.last();
            QVERIFY(qAbs(first->x() - (first->parentWidget()->width() - last->geometry().right() - 1)) <= 1);
        }
        clear->click();
        QCOMPARE(changed.last().at(0).toString(), QString());
    }
}

void TestProfileForm::pageHeadingsFollowGlobalScale()
{
    QTemporaryDir data;
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    const int previous = Style::getUiScale();
    MockSettings coreSettings;
    coreSettings.setProxyType(ICoreSettings::ProxyType::ptNone);
    coreSettings.setProxyAddr({});
    coreSettings.setProxyPort(0);
    MockBootstrapListGenerator nodes;
    auto [core, error] = Core::makeToxCore({}, coreSettings, nodes);
    QCOMPARE(error, Core::ToxCoreErrors::OK);
    QVERIFY(core);
    QWidget host;
    host.resize(900, 700);
    ContentLayout content(settings, style, &host);
    AddFriendForm add(core->getSelfId(), settings, style, messages, *core);
    ConferenceInviteForm groups(settings, style, *core);
    host.show();
    auto checkPage = [&](auto& page, const QString& title) {
        style.setUiScale(1);
        page.show(&content);
        QCoreApplication::processEvents();
        QLabel* heading = nullptr;
        for (auto* label : content.mainHead->findChildren<QLabel*>())
            if (label->text() == title) heading = label;
        QVERIFY(heading);
        const int normal = heading->fontMetrics().height();
        style.setUiScale(6);
        QTRY_VERIFY(heading->fontMetrics().height() > normal * 1.6);
        style.setUiScale(1);
        QTRY_COMPARE(heading->fontMetrics().height(), normal);
        content.clear();
    };
    checkPage(add, QStringLiteral("添加好友"));
    checkPage(groups, QStringLiteral("群聊"));
    style.setUiScale(previous);
}

void TestProfileForm::requestsShareOnePageAndKeepTheirIdentity()
{
    QTemporaryDir data;
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    MockSettings coreSettings;
    coreSettings.setProxyType(ICoreSettings::ProxyType::ptNone);
    coreSettings.setProxyAddr({});
    coreSettings.setProxyPort(0);
    MockBootstrapListGenerator nodes;
    auto [core, error] = Core::makeToxCore({}, coreSettings, nodes);
    QCOMPARE(error, Core::ToxCoreErrors::OK);
    QVERIFY(core);
    QWidget host;
    host.resize(750, 800);
    ContentLayout content(settings, style, &host);
    AddFriendForm form(core->getSelfId(), settings, style, messages, *core);
    QSignalSpy seen(&form, &AddFriendForm::friendRequestsSeen);
    QSignalSpy accepted(&form, &AddFriendForm::friendRequestAccepted);
    host.show();
    form.show(&content);
    QCoreApplication::processEvents();
    auto* send = host.findChild<QPushButton*>("friendRequestSendButton");
    auto* id = host.findChild<QLineEdit*>("friendRequestToxId");
    auto* editor = host.findChild<QTextEdit*>("friendRequestMessage");
    QVERIFY(send && id && editor);
    QVERIFY(send->geometry().bottom() < id->y());
    QVERIFY(id->geometry().bottom() < editor->y());
    QVERIFY(host.findChild<QLabel*>("friendRequestsTitle")->isHidden());
    const int initialEditorHeight = editor->height();
    host.resize(750, 920);
    QCoreApplication::processEvents();
    QVERIFY(editor->height() >= initialEditorHeight + 100);
    QVERIFY(editor->parentWidget()->height() - editor->geometry().bottom() <= 16);
    const QString first(64, 'A'), second(64, 'B'), third(64, 'C');
    QVERIFY(form.addFriendRequest(first, "first"));
    QVERIFY(form.addFriendRequest(second, "second"));
    QVERIFY(form.addFriendRequest(third, "third"));
    host.show();
    form.show(&content);
    form.setMode(AddFriendForm::FriendRequest);
    QCoreApplication::processEvents();
    QVERIFY(host.findChildren<QTabWidget*>().isEmpty());
    QVERIFY(host.findChild<QLabel*>("friendRequestsTitle"));
    QVERIFY(host.findChild<QLineEdit*>());
    QVERIFY(seen.count() > 0);
    QCOMPARE(settings.getUnreadFriendRequests(), 0);
    auto clickRequest = [&](const QString& address, const QString& action) {
        for (auto* widget : host.findChildren<QWidget*>()) {
            if (widget->property("requestAddress").toString() != address) continue;
            for (auto* button : widget->findChildren<QPushButton*>())
                if (button->text() == action) { button->click(); return true; }
        }
        return false;
    };
    QVERIFY(clickRequest(second, QStringLiteral("拒绝")));
    QCOMPARE(settings.getFriendRequestSize(), 2);
    QVERIFY(clickRequest(first, QStringLiteral("接受")));
    QCOMPARE(accepted.count(), 1);
    QCOMPARE(qvariant_cast<ToxPk>(accepted.first().at(0)), ToxPk(first));
    QCOMPARE(settings.getFriendRequestSize(), 1);
    QCOMPARE(settings.getFriendRequest(0).address, third);
}

void TestProfileForm::installProgressNeverInventsPercentages()
{
    InstallProgressDialog progress(QString{});
    auto* bar = progress.findChild<QProgressBar*>("installProgress");
    auto* label = progress.findChild<QLabel*>("installStage");
    QVERIFY(bar && label);
    for (const auto* stage : {"waiting", "authorizing", "installing", "verifying", "starting", "unknown"}) {
        progress.setStage(QString::fromLatin1(stage));
        QCOMPARE(bar->minimum(), 0);
        QCOMPARE(bar->maximum(), 0);
        QVERIFY(!bar->isTextVisible());
        QVERIFY(!label->text().contains('%'));
    }
    progress.setStage("failed", QStringLiteral("授权被取消"));
    QVERIFY(bar->value() != 100);
    QVERIFY(!bar->isTextVisible());
    progress.setStage("complete"); // 失败状态不得被迟到通知改成成功。
    QVERIFY(bar->value() != 100);
    InstallProgressDialog completed(QString{});
    completed.setStage("complete");
    auto* finished = completed.findChild<QProgressBar*>("installProgress");
    QCOMPARE(finished->maximum(), 100);
    QCOMPARE(finished->value(), 100);
}

void TestProfileForm::simplifiedSettingsAndEmojiOpening()
{
    QTemporaryDir data;
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    style.setUiScale(1);
    style.setThemeColor(0, 0);
    GeneralForm general(settings, style, nullptr);
    QVERIFY(!general.findChild<ToggleSwitch*>("statusChanges"));
    QVERIFY(!general.findChild<ToggleSwitch*>("conferenceJoinLeaveMessages"));
    QImage icon(24, 24, QImage::Format_ARGB32);
    icon.fill(Qt::green);
    QVERIFY(icon.save(data.filePath("emoji.png")));
    QFile definition(data.filePath("emoticons.xml"));
    QVERIFY(definition.open(QIODevice::WriteOnly));
    QByteArray xml("<messaging-emoticon-map>");
    for (int i = 0; i < 64; ++i)
        xml += "<emoticon file=\"emoji.png\"><string>&#" + QByteArray::number(0x1f600 + i)
               + ";</string></emoticon>";
    xml += "</messaging-emoticon-map>";
    definition.write(xml);
    definition.close();
    settings.setSmileyPack(definition.fileName());
    SmileyPack smileys(settings);
    UserInterfaceForm ui(smileys, settings, style, nullptr);
    auto* messageSize = ui.findChild<QSpinBox*>("chatMessageFontSize");
    QVERIFY(messageSize);
    messageSize->setValue(22);
    QTRY_COMPARE(settings.getChatMessageFontSize(), 22);
    settings.setChatMessageFontSize(18);
    QTRY_COMPARE(messageSize->value(), 18);
    QVERIFY(!ui.findChild<ToggleSwitch*>("useNameColors"));
    QVERIFY(ui.findChild<ToggleSwitch*>("cbHidePostNullSuffix"));
    ui.show();
    QCoreApplication::processEvents();
    int outlinedButtons = 0;
    for (auto* button : ui.findChildren<QPushButton*>())
        if (button->property("qtoxCapsuleOutline").toBool()) ++outlinedButtons;
    QCOMPARE(outlinedButtons, 5);
    for (auto* button : ui.findChildren<QPushButton*>())
        if (button->text() == QStringLiteral("默认")
            || button->text() == QStringLiteral("恢复气泡颜色为主题默认"))
            QCOMPARE(button->height(), 28);
    QVERIFY(!smileys.getEmoticons().isEmpty());
    EmoticonsWidget popup(smileys, settings, style);
    QVERIFY(!popup.isBuildFinished());
    bool hasFirstIcons = false;
    for (auto* button : popup.findChildren<QPushButton*>())
        hasFirstIcons |= button->property("sequence").isValid();
    QVERIFY(hasFirstIcons);
    popup.popup(QPoint(20, 20));
    QVERIFY(popup.isVisible());
    const QSize initialSize = popup.size();
    QTRY_VERIFY_WITH_TIMEOUT(popup.isBuildFinished(), 15000);
    QCOMPARE(popup.size(), initialSize);
    popup.hide();
}

void TestProfileForm::avatarRowsKeepCenteredAcrossModesAndScaling()
{
    QTemporaryDir data;
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    const int previousScale = Style::getUiScale();
    CategoryWidget category(false, settings, style, nullptr);
    category.setName("Saved group", false);
    category.setExpanded(false, false);
    category.setAvatarOnly(true);
    QVERIFY(category.isExpanded());
    category.setExpanded(false);
    category.setExpanded(true);
    category.setAvatarOnly(false);
    QVERIFY(!category.isExpanded());
    QCOMPARE(category.getName(), QString("Saved group"));
    for (int scale : {0, 4, 6}) {
        style.setUiScale(scale);
        ChatRow row(settings, style);
        row.setName("Avatar name");
        row.setStatusMsg("Status text");
        row.setAvatarOnly(true);
        const qreal factor = Style::uiScaleFactor();
        row.resize(qRound(64 * factor), row.height());
        row.show();
        QCoreApplication::processEvents();
        auto* avatar = row.findChild<MaskablePixmapWidget*>();
        QVERIFY(avatar);
        QCOMPARE(avatar->width(), qRound(40 * factor));
        const QRect bounds(avatar->mapTo(&row, QPoint()), avatar->size());
        QVERIFY(row.rect().contains(bounds));
        QVERIFY(qAbs(bounds.center().x() - row.rect().center().x()) <= 1);
        row.compactChange(true);
        QCoreApplication::processEvents();
        QCOMPARE(avatar->width(), qRound(40 * factor));
        row.setAvatarOnly(false);
        row.resize(qRound(260 * factor), row.height());
        QCoreApplication::processEvents();
        QVERIFY(!row.isAvatarOnly());
        QCOMPARE(row.getName(), QString("Avatar name"));
        QCOMPARE(row.getStatusMsg(), QString("Status text"));
    }
    style.setUiScale(previousScale);
}

void TestProfileForm::profileReflowsAtNarrowWidthsWithoutChangingScale()
{
    QTemporaryDir data;
    Messages messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    ProfileInfo info;
    Style style;
    style.setThemeColor(0, 0);
    style.setUiScale(1);
    QWidget host;
    host.resize(900, 700);
    auto* layout = new QVBoxLayout(&host);
    auto* page = new ProfileForm(&info, settings, style, messages, &host);
    layout->addWidget(page);
    host.show();
    auto* scroll = page->findChild<QScrollArea*>();
    QVERIFY(scroll);
    auto* id = page->findChild<ClickableTE*>("toxIdText");
    QVERIFY(id);
    id->setText(QString(76, QLatin1Char('A')));
    for (int level : {1, 4, 6, 1}) {
        style.setUiScale(level);
        style.applyTheme();
        QTest::qWait(40);
        const qreal scale = Style::uiScaleFactor();
        QCOMPARE(scale, Style::requestedUiScaleFactor(level));
        const QSize avatarSize = page->findChild<MaskablePixmapWidget*>("selfAvatar")->size();
        for (int width : {900, 480, 320, 280, 900}) {
            host.resize(width, 700);
            QTest::qWait(40);
            QCOMPARE(host.width(), width);
            QCOMPARE(Style::uiScaleFactor(), scale);
            QCOMPARE(page->findChild<MaskablePixmapWidget*>("selfAvatar")->size(), avatarSize);
            QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
            QVERIFY(scroll->widget()->width() <= scroll->viewport()->width());
            for (auto* button : page->findChildren<QPushButton*>()) {
                if (!button->isVisible()) continue;
                const QPoint point = button->mapTo(scroll->widget(), QPoint());
                QVERIFY2(point.x() >= 0 && point.x() + button->width() <= scroll->widget()->width(),
                         qPrintable(button->objectName() + QString(" width=%1 at scale=%2").arg(width).arg(scale)));
                QVERIFY(point.y() + button->height() <= scroll->widget()->height());
            }
            for (auto* input : page->findChildren<QLineEdit*>("rowInput")) {
                const QPoint point = input->mapTo(scroll->widget(), QPoint());
                QVERIFY(point.x() >= 0 && point.x() + input->width() <= scroll->widget()->width());
            }
            const QString captures = qEnvironmentVariable("QTOX_PROFILE_RESPONSIVE_CAPTURE_DIR");
            if (!captures.isEmpty() && width != 900) {
                QDir().mkpath(captures);
                QVERIFY(host.grab().save(captures + QString("/profile-%1-%2.png").arg(level).arg(width)));
            }
        }
    }
    style.setUiScale(1);
}

QTEST_MAIN(TestProfileForm)
#include "profileform_test.moc"
