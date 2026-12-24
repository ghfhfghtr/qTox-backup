/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/chatlog/content/filetransferwidget.h"
#include "src/chatlog/chatlinecontentproxy.h"

#include "src/core/corefile.h"
#include "src/core/toxfile.h"
#include "src/persistence/settings.h"
#include "src/widget/style.h"
#include "src/widget/imagepreviewwidget.h"
#include "src/widget/tool/imessageboxmanager.h"

#include <QDebug>
#include <QImage>
#include <QLabel>
#include <QObject>
#include <QPixmap>
#include <QProgressBar>
#include <QtTest/QtTest>
#include <QTemporaryDir>

class MockMessageBoxManagerFT : public IMessageBoxManager
{
public:
    MockMessageBoxManagerFT();
    ~MockMessageBoxManagerFT() override;
    void showInfo(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    void showWarning(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    void showError(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    bool askQuestion(const QString& title, const QString& msg, bool d = false, bool warning = true,
                     bool yesno = true) override
    {
        std::ignore = title;
        std::ignore = msg;
        std::ignore = warning;
        std::ignore = yesno;
        return d;
    }
    bool askQuestion(const QString& title, const QString& msg, const QString& button1,
                     const QString& button2, bool d = false, bool warning = true) override
    {
        std::ignore = title;
        std::ignore = msg;
        std::ignore = button1;
        std::ignore = button2;
        std::ignore = warning;
        return d;
    }
    void confirmExecutableOpen(const QFileInfo& file) override
    {
        std::ignore = file;
    }
};

MockMessageBoxManagerFT::MockMessageBoxManagerFT() = default;
MockMessageBoxManagerFT::~MockMessageBoxManagerFT() = default;

class TestFileTransferWidget : public QObject
{
    Q_OBJECT
private slots:
    void testRenderingBounds();
    void completedAndFailedCardsKeepSemanticColors();
    void bubbleCardsFollowGlobalScaleWithinAvailableWidth();
    void imageBubbleUsesLargeRectangularPreviewWithoutFilename();
    void quickTransferShowsCompletionBriefly();
};

void TestFileTransferWidget::quickTransferShowsCompletionBriefly()
{
    QTemporaryDir data;
    MockMessageBoxManagerFT messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    QRecursiveMutex mutex;
    CoreFile core(nullptr, mutex);
    ToxFile file(0, 0, "small.txt", "", 100, ToxFile::SENDING);
    file.status = ToxFile::INITIALIZING;
    FileTransferWidget widget(nullptr, core, file, settings, style, messages);
    widget.setBubbleMode(true);
    widget.show();
    auto* progress = widget.findChild<QProgressBar*>(QStringLiteral("bubbleTransferProgress"));
    QVERIFY(progress);
    QVERIFY(!progress->isHidden());
    file.status = ToxFile::FINISHED;
    widget.onFileTransferUpdate(file);
    QCOMPARE(progress->value(), 100);
    QVERIFY(!progress->isHidden());
    QTRY_VERIFY_WITH_TIMEOUT(progress->isHidden(), 1500);
}

void TestFileTransferWidget::imageBubbleUsesLargeRectangularPreviewWithoutFilename()
{
    QTemporaryDir data;
    MockMessageBoxManagerFT messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    QRecursiveMutex mutex;
    CoreFile core(nullptr, mutex);
    QImage image(400, 200, QImage::Format_RGB32);
    image.fill(QColor("#224488"));
    const QString path = data.filePath("long-image-filename.png");
    QVERIFY(image.save(path));
    for (auto direction : {ToxFile::SENDING, ToxFile::RECEIVING}) {
        ToxFile file(0, 0, "long-image-filename.png", path, 100, direction);
        file.status = ToxFile::FINISHED;
        FileTransferWidget widget(nullptr, core, file, settings, style, messages);
        widget.setBubbleMode(true);
        widget.show();
        QCoreApplication::processEvents();
        auto* preview = widget.findChild<ImagePreviewButton*>();
        QVERIFY(preview && preview->isVisible());
        QVERIFY(preview->width() >= 70);
        QCOMPARE(preview->height(), 60);
        QVERIFY(widget.rect().contains(preview->geometry()));
        QVERIFY(preview->mask().isEmpty());
        for (auto* label : widget.findChildren<QLabel*>())
            if (label->isVisible()) QVERIFY(!label->text().contains("long-image"));
        const QImage rendered = preview->grab().toImage();
        QCOMPARE(rendered.pixelColor(rendered.width() - 10, 10).rgb(), QColor("#224488").rgb());
        QCOMPARE(widget.height(), 72);
    }
}

void TestFileTransferWidget::bubbleCardsFollowGlobalScaleWithinAvailableWidth()
{
    QTemporaryDir data;
    MockMessageBoxManagerFT messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    style.setThemeColor(0, 0);
    QRecursiveMutex mutex;
    CoreFile core(nullptr, mutex);
    ToxFile file(0, 0, "test.txt", "", 100, ToxFile::SENDING);
    file.status = ToxFile::FINISHED;
    auto* widget = new FileTransferWidget(nullptr, core, file, settings, style, messages);
    widget->setBubbleMode(true);
    ChatLineContentProxy content(widget, 100, 1.0f);
    content.setFixedWidthMode(true);
    for (int level : {1, 4, 6, 1}) {
        style.setUiScale(level);
        content.setWidth(1000);
        content.fontChanged(settings.getChatMessageFont());
        QCOMPARE(qRound(content.boundingRect().width()), qRound(widget->width() * Style::uiScaleFactor()));
        content.setWidth(180);
        QVERIFY(content.boundingRect().width() <= 180.01);
    }
    style.setUiScale(1);
}

void TestFileTransferWidget::completedAndFailedCardsKeepSemanticColors()
{
    QTemporaryDir data;
    MockMessageBoxManagerFT messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    QRecursiveMutex mutex;
    CoreFile core(nullptr, mutex);
    QImage preview(24, 24, QImage::Format_ARGB32);
    preview.fill(QColor("#243852"));
    QVERIFY(preview.save(data.filePath("test.png")));
    for (int theme : {0, 1, 2, 3, 4, 5, 6}) {
        style.setThemeColor(theme, theme);
        for (auto direction : {ToxFile::SENDING, ToxFile::RECEIVING}) {
            for (auto status : {ToxFile::FINISHED, ToxFile::CANCELED, ToxFile::BROKEN}) {
                ToxFile file(0, 0, "test.png", data.filePath("test.png"), 100, direction);
                file.status = status;
                FileTransferWidget widget(nullptr, core, file, settings, style, messages);
                widget.setBubbleMode(true);
                widget.resize(320, 120);
                widget.show();
                QCoreApplication::processEvents();
                const QColor expected = style.getColor(status == ToxFile::FINISHED
                    ? Style::ColorPalette::TransferGood : Style::ColorPalette::TransferBad);
                const QImage image = widget.grab().toImage();
                int colored = 0;
                for (int y = 0; y < image.height(); ++y)
                    for (int x = 0; x < image.width(); ++x)
                        colored += image.pixelColor(x, y).rgb() == expected.rgb();
                QVERIFY(colored > 20);
                QVERIFY(status == ToxFile::FINISHED ? expected.green() > expected.red() : expected.red() > expected.green());
            }
        }
    }
}

void TestFileTransferWidget::testRenderingBounds()
{
    MockMessageBoxManagerFT messageBoxManager;
    Settings settings(messageBoxManager);
    Style style;
    QRecursiveMutex dummyMutex;
    CoreFile coreFile(nullptr, dummyMutex);

    // ToxFile(uint32_t fileNum_, uint32_t friendId_, QString fileName_, QString filePath_, uint64_t filesize, FileDirection direction)
    ToxFile file(0, 0, "test.txt", "test.txt", 100, ToxFile::SENDING);
    file.status = ToxFile::TRANSMITTING;

    FileTransferWidget widget(nullptr, coreFile, file, settings, style, messageBoxManager);

    // Set geometry with a non-zero origin. This ensures we test that the widget
    // paints itself using its own local coordinate system (rect()) rather than
    // its parent-relative coordinates (geometry()).
    widget.setGeometry(50, 50, 200, 50);

    // Force the widget to layout and be ready to paint
    widget.show();

    // Grab the rendered pixels of the widget into a QImage
    const QImage image = widget.grab().toImage();

    // Check a pixel near the top-left of the widget (10, 10).
    // If the widget incorrectly uses geometry() instead of rect() to draw its
    // background, it would draw the background starting at its parent-relative
    // offset (50, 50), leaving the local (10, 10) pixel completely transparent.
    // By verifying the pixel is opaque, we prove the background fills the widget
    // area starting from its local origin (0, 0).
    const QColor pixelColor = image.pixelColor(10, 10);

    QCOMPARE(pixelColor.alpha(), 255);
}

QTEST_MAIN(TestFileTransferWidget)
#include "filetransferwidget_test.moc"
