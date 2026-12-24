/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "installprogressdialog.h"
#include "src/persistence/paths.h"
#include "src/widget/style.h"
#include <QApplication>
#include <QCloseEvent>
#include <QFile>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QVBoxLayout>

InstallProgressDialog::InstallProgressDialog(const QString& statusFile, QWidget* parent)
    : QDialog(parent), path(statusFile), stageLabel(new QLabel(this)), detailLabel(new QLabel(this)),
      progress(new QProgressBar(this)), closeButton(new QPushButton(QStringLiteral("后台运行"), this))
{
    setWindowTitle(QStringLiteral("qTox 安装更新"));
    // 独立更新进度进程不经过 AppManager，主动读取全局缩放与主题并复用 Style 公用组件
    Paths paths(Paths::Portable::Auto);
    QSettings ini(paths.getSettingsDirPath() + QStringLiteral("qtox.ini"), QSettings::IniFormat);
    ini.beginGroup(QStringLiteral("General"));
    const int uiScale = qBound(Style::AutomaticUiScale,
                               ini.value(QStringLiteral("uiScale"), Style::AutomaticUiScale).toInt(),
                               Style::MaximumUiScale);
    const int themeColor = ini.value(QStringLiteral("themeColor"), 0).toInt();
    Style style;
    style.setUiScale(uiScale);
    style.setThemeColor(themeColor, themeColor);

    const qreal s = Style::uiScaleFactor();
    setMinimumWidth(qRound(430 * s));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(qRound(24 * s), qRound(20 * s), qRound(24 * s), qRound(20 * s));
    layout->setSpacing(qRound(14 * s));
    setFont(Style::getFont(Style::Font::Medium));
    stageLabel->setObjectName("installStage");
    stageLabel->setFont(Style::getFont(Style::Font::BigBold));
    detailLabel->setWordWrap(true);
    detailLabel->setTextFormat(Qt::PlainText);
    detailLabel->setFont(Style::getFont(Style::Font::Medium));
    progress->setObjectName("installProgress");
    style.applyThemeToProgressBar(progress);
    closeButton->setFont(Style::getFont(Style::Font::Medium));

    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor text = style.getColor(Style::ColorPalette::MainText);
    const QColor btnBg = Style::themedInputBackground(bg);
    const QColor border = Style::themedBorder(bg);
    const QColor accent = style.getColor(Style::ColorPalette::Action);
    setStyleSheet(Style::scaleStyleSheet(QStringLiteral(
        "QDialog { background-color: %1; color: %2; }"
        "QLabel { color: %2; background: transparent; }"
        "QPushButton { background-color: %3; color: %2; border: 1px solid %4;"
        "  border-radius: 6px; padding: 6px 16px; min-height: 28px; }"
        "QPushButton:hover { border-color: %5; }")
        .arg(bg.name(), text.name(), btnBg.name(), border.name(), accent.name()), s));

    layout->addWidget(stageLabel);
    layout->addWidget(progress);
    layout->addWidget(detailLabel);
    layout->addWidget(closeButton);
    Style::scaleUiTree(this);
    connect(closeButton, &QPushButton::clicked, this, [this] {
        if (terminal) close(); else showMinimized();
    });
    setStage("waiting");
    timer.setInterval(200);
    connect(&timer, &QTimer::timeout, this, &InstallProgressDialog::readStatus);
    if (!path.isEmpty()) {
        timer.start();
        QTimer::singleShot(0, this, [this] {
            QSaveFile ready(path + QStringLiteral(".ui-ready"));
            if (isVisible() && ready.open(QIODevice::WriteOnly)) {
                ready.write("ready\n");
                ready.commit();
            }
        });
    }
}

void InstallProgressDialog::setStage(const QString& stage, const QString& detail)
{
    if (terminal) return;
    QString text;
    if (stage == "waiting") text = QStringLiteral("正在等待旧程序退出…");
    else if (stage == "authorizing") text = QStringLiteral("正在等待安装授权…");
    else if (stage == "installing") text = QStringLiteral("正在安装…");
    else if (stage == "verifying") text = QStringLiteral("正在验证…");
    else if (stage == "starting") text = QStringLiteral("正在启动登录界面…");
    else if (stage == "complete") text = QStringLiteral("更新完成，登录界面已启动");
    else if (stage == "failed") text = QStringLiteral("更新未完成");
    else text = QStringLiteral("正在处理更新…");
    currentStage = stage;
    stageLabel->setText(text);
    detailLabel->setText(detail.left(2048));
    terminal = stage == "complete" || stage == "failed";
    if (terminal) {
        timer.stop();
        progress->setRange(0, 100);
        progress->setValue(stage == "complete" ? 100 : 0);
        progress->setTextVisible(stage == "complete");
        closeButton->setText(QStringLiteral("关闭"));
        if (stage == "complete") QTimer::singleShot(750, this, &QDialog::accept);
    } else {
        // 没有可验证的整体百分比，使用真正的不定进度状态。
        progress->setRange(0, 0);
        progress->setTextVisible(false);
    }
}

void InstallProgressDialog::readStatus()
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return;
    const auto lines = QString::fromUtf8(file.read(4096)).split('\n');
    if (lines.isEmpty()) return;
    setStage(lines.value(0), lines.value(1));
#ifdef Q_OS_LINUX
    bool valid = false;
    const auto pid = lines.value(2).toLongLong(&valid);
    if (!terminal && valid && pid > 0 && !QFile::exists(QStringLiteral("/proc/%1").arg(pid)))
        setStage("failed", QStringLiteral("更新助手已退出，未确认完成。请重新打开软件并导出日志。"));
#endif
}

void InstallProgressDialog::closeEvent(QCloseEvent* event)
{
    if (terminal) QDialog::closeEvent(event);
    else { event->ignore(); showMinimized(); }
}

void watchUpdateStartupReady(const QString& readyFile)
{
    if (readyFile.isEmpty()) return;
    auto* poll = new QTimer(qApp);
    QObject::connect(poll, &QTimer::timeout, poll, [poll, readyFile] {
        for (auto* window : QApplication::topLevelWidgets()) {
            if (!window->isVisible() || window->isMinimized()
                || (!window->inherits("LoginScreen") && !window->inherits("Widget"))) continue;
            QSaveFile ready(readyFile);
            if (ready.open(QIODevice::WriteOnly) && ready.write("ready\n") == 6 && ready.commit()) {
                poll->stop(); poll->deleteLater();
            }
            return;
        }
    });
    poll->start(100);
}
