/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/widget/friendwidget.h"
#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/style.h"
#include "src/widget/tool/messageboxmanager.h"
#include "src/model/friend.h"
#include "src/model/chatroom/friendchatroom.h"
#include "src/conferencelist.h"
#include "src/core/core.h"
#include "src/model/notificationgenerator.h"
#include "src/friendlist.h"
#include "mock/mockconferencequery.h"
#include "src/widget/form/friendinfopage.h"
#include "src/widget/form/groupinfopage.h"
#include "src/model/conference.h"
#include "src/persistence/groupinfomanager.h"
#include "src/widget/tool/identicon.h"
#include "src/widget/form/addfriendform.h"
#include "src/widget/contentlayout.h"
#include <QSplitter>
#include <QVBoxLayout>
#include "src/widget/form/settings/voicechangercard.h"
#include <QTabWidget>
#include "src/widget/form/settingswidget.h"
#include "src/widget/form/settings/genericsettings.h"
#include "src/persistence/smileypack.h"
#include "src/video/camerasource.h"
#include "src/video/netcamview.h"
#include "src/video/videowindow.h"
#include "src/video/videosource.h"
#include "src/net/updatecheck.h"
#include "audio/iaudiocontrol.h"
#include "audio/iaudiosource.h"
#include "audio/iaudiosink.h"
#include "mock/mockcoresettings.h"
#include "mock/mockbootstraplistgenerator.h"
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class PreviewCamera final : public CameraSource
{
public:
    explicit PreviewCamera(Settings& settings) : CameraSource(settings) {}
    int viewers = 0;
    void subscribe() override { ++viewers; }
    void unsubscribe() override { --viewers; }
};
class CallVideoSource final : public VideoSource
{
public:
    int viewers = 0;
    void subscribe() override { ++viewers; }
    void unsubscribe() override { --viewers; }
};

class IdleAudio final : public IAudioControl
{
public:
    int deviceScans = 0;
    void setOutputVolume(qreal) override {}
    qreal maxOutputVolume() const override { return 1; }
    qreal minOutputVolume() const override { return 0; }
    qreal minInputGain() const override { return -30; }
    qreal maxInputGain() const override { return 30; }
    qreal inputGain() const override { return 0; }
    void setInputGain(qreal) override {}
    qreal minInputThreshold() const override { return 0; }
    qreal maxInputThreshold() const override { return 1; }
    qreal getInputThreshold() const override { return 0; }
    void setInputThreshold(qreal) override {}
    void reinitInput(const QString&) override {}
    bool reinitOutput(const QString&) override { return true; }
    bool isOutputReady() const override { return false; }
    QStringList outDeviceNames() override { ++deviceScans; return {}; }
    QStringList inDeviceNames() override { ++deviceScans; return {}; }
    std::unique_ptr<IAudioSink> makeSink() override { return {}; }
    std::unique_ptr<IAudioSource> makeSource() override { return {}; }
};

class TestAvatarSync : public QObject
{
    Q_OBJECT
private:
    MockSettings coreSettings;
    MockBootstrapListGenerator nodes;
    std::unique_ptr<Profile> makeProfile(Settings& settings, bool encrypted = false)
    {
        coreSettings.setProxyType(ICoreSettings::ProxyType::ptNone);
        coreSettings.setProxyAddr({});
        coreSettings.setProxyPort(0);
        auto [core, error] = Core::makeToxCore({}, coreSettings, nodes);
        if (!core || error != Core::ToxCoreErrors::OK) return {};
        auto key = encrypted ? ToxEncrypt::makeToxEncrypt(QStringLiteral("test-password")) : nullptr;
        auto profile = std::unique_ptr<Profile>(new Profile("avatar-test", std::move(key), settings.getPaths(), settings));
        profile->core = std::move(core);
        return profile;
    }
    static QByteArray png(const QColor& color)
    {
        QImage image(48, 48, QImage::Format_ARGB32);
        image.fill(color);
        QByteArray bytes;
        QBuffer output(&bytes);
        output.open(QIODevice::WriteOnly);
        image.save(&output, "PNG");
        return bytes;
    }
    static QColor center(FriendWidget& row)
    {
        auto* avatar = row.findChild<MaskablePixmapWidget*>();
        if (!avatar) return {};
        const auto image = avatar->getPixmap().toImage();
        return image.isNull() ? QColor{} : image.pixelColor(image.width()/2, image.height()/2);
    }
private slots:
    void settingsPagesLoadOnlyWhenVisited();
    void callVideoFillsChatAndPreservesSourcesAcrossModes();
    void voiceAndVideoShareCompactControlsWithoutOpeningCamera();
    void groupNotificationsUseMemberAvatarAndName();
    void friendDetailsKeepContactSidebarWidth();
    void validFriendIdEnablesAccentButton();
    void cachedAndNewAvatarsAppearWithoutOpeningChat();
    void badImagesAndFailedWritesKeepPreviousAvatar();
    void encryptedAvatarRoundTrip();
    void departedGroupAvatarCannotResurrectSharedFriendAvatar();
    void groupDetailsKeepAvatarAndIgnoreUnrelatedRefreshes();
};

void TestAvatarSync::callVideoFillsChatAndPreservesSourcesAcrossModes()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    auto profile = makeProfile(settings); QVERIFY(profile);
    Style style; style.setThemeColor(0, 0);
    PreviewCamera camera(settings);
    CallVideoSource remote;
    QWidget area;
    area.resize(800, 500);
    area.show();
    const auto self = profile->getCore().getSelfPublicKey();
    QVERIFY(profile->saveAvatar(self, png(Qt::blue)));
    auto view = std::make_unique<NetCamView>(self, camera, settings, style, *profile);
    view->show(&remote, QStringLiteral("测试视频"));
    view->attachToChat(&area);
    QCoreApplication::processEvents();
    QCOMPARE(view->geometry(), area.contentsRect());
    QVERIFY(!view->selfPreviewVisible());
    QCOMPARE(camera.viewers, 0);
    QCOMPARE(remote.viewers, 1);
    view->setSelfPreviewVisible(true);
    QVERIFY(view->selfPreviewVisible());
#ifndef Q_OS_ANDROID
    auto* previewSurface = view->findChild<QWidget*>(QStringLiteral("CamVideoSurface"));
    QVERIFY(previewSurface);
    QWidget* previewWindow = previewSurface->parentWidget();
    QVERIFY(previewWindow);
    QVERIFY(previewWindow->isWindow());
    const QPoint outside = area.mapToGlobal(QPoint(area.width() + 20, 20));
    previewWindow->move(outside);
    QCOMPARE(previewWindow->pos(), outside);
#endif
    QCOMPARE(camera.viewers, 1);
    view->setSelfPreviewVisible(false);
    QCOMPARE(camera.viewers, 0);
    QCOMPARE(remote.viewers, 1);
    camera.subscribe(); // 模拟通话发送端已有独立订阅。
    view->setSelfPreviewVisible(true);
    QCOMPARE(camera.viewers, 2);
    view->setSelfPreviewVisible(false);
    QCOMPARE(camera.viewers, 1); // 隐藏本地预览不能取消发送端订阅。
    camera.unsubscribe();
    view->setCompact(true);
    QVERIFY(view->width() < area.width());
    QVERIFY(view->height() < area.height());
    QVERIFY(area.rect().contains(view->geometry()));
    auto* remotePicture = view->findChild<QWidget*>(QStringLiteral("callRemoteVideo"));
    QVERIFY(remotePicture);
    QTest::mouseClick(remotePicture, Qt::LeftButton);
    QVERIFY(!view->isCompact());
    QCOMPARE(view->geometry(), area.contentsRect());
    QCOMPARE(remote.viewers, 1);
    view->setCompact(true);
    area.resize(600, 400);
    QCoreApplication::processEvents();
    QVERIFY(area.rect().contains(view->geometry()));
    view->setCompact(false);
    QCOMPARE(view->geometry(), area.contentsRect());
    {
        VideoWindow window(view.get(), &area);
        window.show();
        QCoreApplication::processEvents();
        QCOMPARE(remote.viewers, 1);
        auto* fullScreen = window.findChild<QPushButton*>(QStringLiteral("callWindowFullScreenButton"));
        QVERIFY(fullScreen);
        QTest::mouseClick(fullScreen, Qt::LeftButton);
        QVERIFY(window.isFullScreen());
        QCOMPARE(remote.viewers, 1);
        QTest::keyClick(&window, Qt::Key_Escape);
        QVERIFY(!window.isFullScreen());
        QSignalSpy merge(&window, &VideoWindow::mergeBackRequested);
        window.close();
        QCOMPARE(merge.count(), 1);
        view->attachToChat(&area);
    }
    QCOMPARE(view->geometry(), area.contentsRect());
    QCOMPARE(remote.viewers, 1);
    view->hide();
    QCOMPARE(remote.viewers, 0);
    QVERIFY(!view->selfPreviewVisible());
}

void TestAvatarSync::voiceAndVideoShareCompactControlsWithoutOpeningCamera()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    auto profile = makeProfile(settings); QVERIFY(profile);
    Style style; style.setThemeColor(0, 0);
    PreviewCamera camera(settings);
    CallVideoSource source;
    QWidget area;
    area.resize(900, 650);
    area.show();
    const auto self = profile->getCore().getSelfPublicKey();
    QVERIFY(profile->saveAvatar(self, png(Qt::blue)));
    NetCamView view(self, camera, settings, style, *profile);
    view.setVideoEnabled(false);
    view.show(&source, QStringLiteral("语音测试"));
    view.setCallStatus(QStringLiteral("通话中 · 00:12"));
    view.attachToChat(&area);
    QCoreApplication::processEvents();
    QCOMPARE(view.geometry(), area.contentsRect());
    QCOMPARE(camera.viewers, 0);
    QCOMPARE(source.viewers, 0);
    auto* avatar = view.findChild<MaskablePixmapWidget*>(QStringLiteral("callVoiceAvatar"));
    auto* preview = view.findChild<QPushButton*>(QStringLiteral("selfPreviewToggle"));
    auto* minimize = view.findChild<QPushButton*>(QStringLiteral("callCompactButton"));
    auto* hangup = view.findChild<QPushButton*>(QStringLiteral("callHangupButton"));
    auto* mic = view.findChild<QPushButton*>(QStringLiteral("callMicrophoneButton"));
    auto* speaker = view.findChild<QPushButton*>(QStringLiteral("callSpeakerButton"));
    QVERIFY(avatar && preview && minimize && hangup && mic && speaker);
    QVERIFY(avatar->isVisible());
    QVERIFY(!preview->isVisible());
    QSignalSpy end(&view, &NetCamView::videoCallEnd);
    QSignalSpy mute(&view, &NetCamView::micMuteToggle);
    QSignalSpy sound(&view, &NetCamView::volMuteToggle);
    QTest::mouseClick(mic, Qt::LeftButton);
    QTest::mouseClick(speaker, Qt::LeftButton);
    QCOMPARE(mute.count(), 1);
    QCOMPARE(sound.count(), 1);
    const QString capture = qEnvironmentVariable("QTOX_CALL_LAYOUT_CAPTURE_DIR");
    if (!capture.isEmpty()) {
        QDir().mkpath(capture);
        QVERIFY(view.grab().save(capture + QStringLiteral("/voice-expanded.png")));
    }
    QTest::mouseClick(minimize, Qt::LeftButton);
    QVERIFY(view.isCompact());
    QVERIFY(area.rect().contains(view.geometry()));
    if (!capture.isEmpty()) QVERIFY(view.grab().save(capture + QStringLiteral("/voice-compact.png")));
    QTest::mouseClick(avatar, Qt::LeftButton);
    QVERIFY(!view.isCompact());
    QCOMPARE(view.geometry(), area.contentsRect());
    const int previousScale = Style::getUiScale();
    for (const int theme : {0, 1, 2, 3, 10, 19}) {
        style.setThemeColor(theme, theme);
        for (const int scale : {1, Style::MaximumUiScale}) {
            style.setUiScale(scale);
            view.applyTheme();
            view.setCompact(true);
            QCoreApplication::processEvents();
            QVERIFY(area.rect().contains(view.geometry()));
            QCOMPARE(mic->width(), mic->height());
            QCOMPARE(hangup->width(), hangup->height());
            QVERIFY(!mic->icon().isNull());
            QVERIFY(!hangup->icon().isNull());
        }
    }
    style.setUiScale(previousScale);
    style.setThemeColor(0, 0);
    view.setCompact(false);
    view.setVideoEnabled(true);
    QCOMPARE(source.viewers, 1);
    QVERIFY(preview->isVisible());
    QVERIFY(!view.selfPreviewVisible());
    QCOMPARE(camera.viewers, 0);
    view.setVideoEnabled(false);
    QCOMPARE(source.viewers, 0);
    QTest::mouseClick(hangup, Qt::LeftButton);
    QCOMPARE(end.count(), 1);
    view.hide();
}

void TestAvatarSync::settingsPagesLoadOnlyWhenVisited()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    auto profile = makeProfile(settings); QVERIFY(profile);
    Style style; style.setThemeColor(0, 0);
    IdleAudio audio;
    CameraSource camera(settings);
    SmileyPack smileys(settings);
    UpdateCheck updates(settings);
    QWidget host;
    ContentLayout content(settings, style, &host);
    SettingsWidget page(updates, audio, &profile->getCore(), smileys, camera,
                        settings, style, messages, *profile);
    auto* tabs = page.findChild<QTabWidget*>(); QVERIFY(tabs);
    QCOMPARE(tabs->findChildren<GenericForm*>().size(), 1); // 仅更新页提前接收信号。
    QCOMPARE(audio.deviceScans, 0);
    page.updateRelayStatus(2); // 代理页尚未创建也能缓存状态。
    page.show(&content);
    host.show();
    QCoreApplication::processEvents();
    QCOMPARE(tabs->findChildren<GenericForm*>().size(), 2);
    for (const int index : {1, 2, 4}) {
        tabs->setCurrentIndex(index);
        QCoreApplication::processEvents();
    }
    QCOMPARE(tabs->findChildren<GenericForm*>().size(), 5);
    tabs->setCurrentIndex(0);
    tabs->setCurrentIndex(1);
    QCOMPARE(tabs->findChildren<GenericForm*>().size(), 5); // 重访复用同一组件。
    QCOMPARE(audio.deviceScans, 0);
    updates.updateAvailable(QStringLiteral("test-version"), QUrl(QStringLiteral("https://example.invalid/test")));
    page.showAbout();
    QVERIFY(tabs->findChildren<GenericForm*>().size() == 5);
    QVERIFY(!tabs->findChild<VoiceChangerCard*>());
    tabs->setCurrentIndex(3);
    QCoreApplication::processEvents();
    auto* voice=tabs->findChild<VoiceChangerCard*>();QVERIFY(voice);
    auto* audioGroup=tabs->findChild<QWidget*>("audioGroup");
    auto* videoGroup=tabs->findChild<QWidget*>("videoGroup");
    auto* layout=qobject_cast<QVBoxLayout*>(voice->parentWidget()->layout());QVERIFY(layout);
    QCOMPARE(layout->indexOf(voice),layout->indexOf(audioGroup)+1);
    QVERIFY(layout->indexOf(videoGroup)>layout->indexOf(voice));
    tabs->hide();
    tabs->setParent(&page); // 宿主先销毁时不让其接管页面所有权。
}

void TestAvatarSync::friendDetailsKeepContactSidebarWidth()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    auto profile = makeProfile(settings); QVERIFY(profile);
    Style style;
    QSplitter split;
    auto* sidebar = new QWidget; sidebar->setMinimumWidth(60);
    auto* host = new QWidget;
    auto* content = new ContentLayout(settings, style, host);
    split.addWidget(sidebar); split.addWidget(host);
    split.resize(900, 700); split.setSizes({260, 640}); split.show();
    QCoreApplication::processEvents();
    const int before = sidebar->width();
    Friend contact(0, ToxPk(QByteArray(ToxPk::size, char(8))));
    contact.setName(QString(120, QLatin1Char('A')));
    FriendInfoPage page(profile->getCore(), settings, style, *profile, host);
    page.setFriend(&contact);
    page.show(content);
    QTest::qWait(30);
    QCOMPARE(sidebar->width(), before);
    QVERIFY(page.width() <= host->width());
    QCOMPARE(split.width(), 900);
}

void TestAvatarSync::validFriendIdEnablesAccentButton()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    auto profile = makeProfile(settings); QVERIFY(profile);
    Style style; style.setThemeColor(0, 0);
    AddFriendForm form({}, settings, style, messages, profile->getCore());
    QPushButton* send = nullptr; QLineEdit* id = nullptr;
    for (auto* widget : QApplication::allWidgets()) {
        if (widget->objectName() == "friendRequestSendButton") send = qobject_cast<QPushButton*>(widget);
        if (widget->objectName() == "friendRequestToxId") id = qobject_cast<QLineEdit*>(widget);
    }
    QVERIFY(send); QVERIFY(id);
    id->clear(); QVERIFY(!send->isEnabled());
    id->setText(profile->getCore().getSelfId().toString());
    QVERIFY(send->isEnabled());
    send->window()->resize(600,600); send->window()->show();
    QCoreApplication::processEvents();
    // 按钮带有轻微渐变，验证主色一致而非要求所有像素为同一实色。
    const QColor actual = send->grab().toImage().pixelColor(20, send->height()/2);
    const QColor accent = style.controlAccent(Style::ColorPalette::TransferGood);
    QVERIFY(qAbs(actual.red() - accent.red()) <= 8);
    QVERIFY(qAbs(actual.green() - accent.green()) <= 8);
    QVERIFY(qAbs(actual.blue() - accent.blue()) <= 8);
}

void TestAvatarSync::groupNotificationsUseMemberAvatarAndName()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    settings.setNotifyHide(false);
    auto profile = makeProfile(settings);
    QVERIFY(profile);
    MockConferenceQuery query;
    FriendList contacts;
    Conference group(0, ConferenceId(QByteArray(32, 7)), "group", "self",
                     query, profile->getCore(), contacts);
    const auto sender = query.getConferencePeerPk(0, 1);
    group.updateUsername(sender, QStringLiteral("小明"));
    NotificationGenerator generator(settings, profile.get());
    const auto fallback = generator.conferenceMessageNotification(&group, sender, "test");
    QCOMPARE(fallback.pixmap.toImage(), profile->loadAvatar(sender, QStringLiteral("小明")).toImage());
    QVERIFY(fallback.pixmap.toImage() != profile->loadAvatar(sender, QString()).toImage());
    const ToxPk identity(QByteArray(ToxPk::size, char(17)));
    settings.setGroupMemberIdentity(sender, identity);
    profile->setFriendAvatar(identity, png(Qt::blue));
    const auto custom = generator.conferenceMessageNotification(&group, sender, "test");
    const auto image = custom.pixmap.toImage();
    QVERIFY(!image.isNull());
    QCOMPARE(image.pixelColor(image.width()/2, image.height()/2), QColor(Qt::blue));
}

void TestAvatarSync::cachedAndNewAvatarsAppearWithoutOpeningChat()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    auto profile = makeProfile(settings);
    QVERIFY(profile);
    const ToxPk peer(QByteArray(ToxPk::size, char(7)));
    Friend contact(0, peer);
    ConferenceList groups;
    auto room = std::make_shared<FriendChatroom>(&contact, nullptr, profile->getCore(), settings, groups);
    Style style;
    FriendWidget first(room, false, settings, style, messages, *profile, nullptr);
    QSignalSpy changed(profile.get(), &Profile::friendAvatarChanged);
    QSignalSpy set(profile.get(), &Profile::friendAvatarSet);
    const QColor pink(211, 44, 123), blue(10, 60, 210);
    profile->setFriendAvatar(peer, png(pink));
    QCOMPARE(set.count(), 1);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(center(first), pink);
    FriendWidget cached(room, false, settings, style, messages, *profile, nullptr);
    QCOMPARE(center(cached), pink);
    profile->setFriendAvatar(peer, png(blue));
    QCOMPARE(center(first), blue);
    QCOMPARE(center(cached), blue);
    contact.setAlias(QStringLiteral("更改备注"));
    QCOMPARE(center(cached), blue);
    profile->removeFriendAvatar(peer);
    QVERIFY(center(first) != blue);
    QVERIFY(center(cached) != blue);
}

void TestAvatarSync::badImagesAndFailedWritesKeepPreviousAvatar()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    auto profile = makeProfile(settings);
    QVERIFY(profile);
    const ToxPk peer(QByteArray(ToxPk::size, char(8)));
    QVERIFY(profile->saveAvatar(peer, "damaged cache"));
    QVERIFY(profile->getAvatarHash(peer).isEmpty());
    const auto good = png(Qt::red);
    profile->setFriendAvatar(peer, good);
    QCOMPARE(profile->loadAvatarData(peer), good);
    QVERIFY(!profile->getAvatarHash(peer).isEmpty());
    QSignalSpy set(profile.get(), &Profile::friendAvatarSet);
    profile->setFriendAvatar(peer, "invalid image");
    QCOMPARE(profile->loadAvatarData(peer), good);
    QCOMPARE(set.count(), 0);
    const auto path = profile->avatarPath(peer);
    QVERIFY(QFile::rename(path, path + ".keep"));
    QVERIFY(QDir().mkdir(path)); // 使用目录阻止原子提交，不依赖管理员权限或平台ACL。
    profile->setFriendAvatar(peer, png(Qt::blue));
    QCOMPARE(set.count(), 0);
    QCOMPARE(profile->loadAvatarData(peer), good);
    QVERIFY(QDir().rmdir(path));
    QVERIFY(QFile::rename(path + ".keep", path));
}

void TestAvatarSync::groupDetailsKeepAvatarAndIgnoreUnrelatedRefreshes()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    GroupInfoManager::init(directory.path() + QDir::separator());
    auto profile = makeProfile(settings); QVERIFY(profile);
    Core& core = profile->getCore();
    core.setUsername(QStringLiteral("自己"));
    const int number = core.createConference(Group::Privacy::Private, {}, 0, QStringLiteral("测试群"));
    QVERIFY(number >= 0);
    const auto id = core.getConferencePersistentId(number);
    const ToxPk peer(QByteArray(32, 31)), unrelated(QByteArray(32, 32));
    GroupInfoManager::getInstance().confirmMemberJoined(core.getSelfPublicKey().toString(), id,
        peer.toString(), QStringLiteral("小明"));
    QVERIFY(profile->saveAvatar(peer, png(Qt::blue)));
    Style style; style.setThemeColor(0, 0);
    FriendList friends;
    auto model = std::make_unique<Conference>(number, id, QStringLiteral("测试群"), core.getUsername(),
                                            core, core, friends);
    GroupInfoPage page(core, settings, style, *profile, friends);
    page.setConference(model.get());
    page.QWidget::show();
    QCoreApplication::processEvents();
    const auto avatars = page.findChildren<MaskablePixmapWidget*>(QStringLiteral("groupMemberAvatar"));
    QCOMPARE(avatars.size(), 2);
    const auto expected = makeGrayscaleAvatar(QPixmap::fromImage(QImage::fromData(png(Qt::blue)))).toImage();
    const QColor expectedColor = expected.pixelColor(expected.width()/2, expected.height()/2);
    bool customFound = false;
    for (auto* avatar : avatars) {
        const auto image = avatar->getPixmap().toImage();
        if (image.pixelColor(image.width()/2, image.height()/2) == expectedColor) customFound = true;
    }
    QVERIFY(customFound);
    QPointer<MaskablePixmapWidget> retained = avatars.first();
    profile->friendAvatarChanged(unrelated, QPixmap());
    QCoreApplication::processEvents();
    QVERIFY(retained); // 其他好友的头像更新不能重建当前群的成员行。
    profile->friendAvatarChanged(peer, QPixmap());
    model.reset(); // 尚未执行的合并刷新不能引用已销毁的群。
    QCoreApplication::processEvents();
    QVERIFY(!page.getConference());
    QVERIFY(!page.isVisible());
    GroupInfoManager::init(QString());
}

void TestAvatarSync::departedGroupAvatarCannotResurrectSharedFriendAvatar()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    auto profile = makeProfile(settings, true); QVERIFY(profile);
    const ToxPk peer(QByteArray(32, 22)), friendIdentity(QByteArray(32, 23));
    const auto groupImage = png(Qt::blue), friendImage = png(Qt::red);
    QVERIFY(profile->saveAvatar(peer, groupImage));
    QVERIFY(profile->saveAvatar(friendIdentity, friendImage));
    QFile legacy(profile->avatarPath(peer, true));
    QVERIFY(legacy.open(QIODevice::WriteOnly));
    QCOMPARE(legacy.write(groupImage), groupImage.size());
    legacy.close();
    settings.setGroupMemberIdentity(peer, friendIdentity);
    profile->groupAvatarReceivedPeers.insert(peer);
    profile->loadAvatar(peer, QStringLiteral("小明"));
    profile->removeAvatar(peer);
    QVERIFY(!QFile::exists(profile->avatarPath(peer)));
    QVERIFY(!QFile::exists(profile->avatarPath(peer, true)));
    QVERIFY(profile->loadAvatarData(peer).isEmpty());
    QCOMPARE(settings.getGroupMemberIdentity(peer), peer);
    QVERIFY(!profile->groupAvatarReceivedPeers.contains(peer));
    QCOMPARE(profile->loadAvatarData(friendIdentity), friendImage);
}

void TestAvatarSync::encryptedAvatarRoundTrip()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    auto profile = makeProfile(settings, true);
    QVERIFY(profile && profile->isEncrypted());
    const ToxPk peer(QByteArray(ToxPk::size, char(9)));
    const auto image = png(Qt::green);
    QSignalSpy set(profile.get(), &Profile::friendAvatarSet);
    profile->setFriendAvatar(peer, image);
    QCOMPARE(set.count(), 1);
    QCOMPARE(profile->loadAvatarData(peer), image);
    QFile disk(profile->avatarPath(peer));
    QVERIFY(disk.open(QIODevice::ReadOnly));
    QVERIFY(disk.readAll() != image);
}

QTEST_MAIN(TestAvatarSync)
#include "avatarsync_test.moc"
