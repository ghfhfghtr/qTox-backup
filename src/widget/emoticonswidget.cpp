/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "emoticonswidget.h"

#include "src/persistence/settings.h"
#include "src/persistence/smileypack.h"
#include "src/widget/style.h"

#include <QFile>
#include <QCursor>
#include <QGuiApplication>
#include <QScreen>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QWheelEvent>
#include <QDebug>
#include <QElapsedTimer>
#include <QTimer>

#include <cmath>

namespace {
/* 单片构建的表情数量：1833 个表情一次性建完要 1.4s，会把 GUI 事件循环整段堵死；
 * 每片 64 个约 50ms，与仓库其它地方的 100ms 卡顿阈值相比足够细。 */
constexpr int DEF_EMOTICON_SLICE_SIZE = 8;
constexpr int EMOTICON_SLICE_BUDGET_MS = 3;
constexpr int EMOTICON_SLICE_INTERVAL_MS = 16;
} // namespace

/* 根据 Unicode codepoint 确定分类
 * 分类规则基于 Unicode Emoji 标准分组 */
int EmoticonsWidget::categoryForCodepoint(uint32_t cp)
{
    // 国旗：区域指示符或旗帜图案
    if ((cp >= 0x1F1E6 && cp <= 0x1F1FF)    // 区域指示符 A-Z
        || cp == 0x1F3F4                      // 黑旗
        || cp == 0x1F6A9                      // 红旗
        || cp == 0x1F38C                      // 跨年彩带
        ) {
        return 8; // 国旗
    }

    // 笑脸 & 表情
    if ((cp >= 0x1F600 && cp <= 0x1F64F)     // 表情符号
        || cp == 0x2639 || cp == 0x263A       // ☹ ☺
        || cp == 0x1F920 || cp == 0x1F921     // 牛仔/小丑
        || cp == 0x1F925 || cp == 0x1F922     // 无语/呕吐
        || cp == 0x1F923 || cp == 0x1F924     // 笑哭/口水
        || cp == 0x1F910 || cp == 0x1F911     // 闭嘴/钱嘴
        || (cp >= 0x1F970 && cp <= 0x1F97A)   // 更多笑脸
        || (cp >= 0x1F9D0 && cp <= 0x1F9D9)   // 僵尸/精灵等
        || cp == 0x1F92F) {
        return 0; // 笑脸
    }

    // 人物
    if ((cp >= 0x1F9B0 && cp <= 0x1F9B9)     // 头发/身体部分
        || (cp >= 0x1F9D0 && cp <= 0x1F9FF)   // 人物/奇幻角色
        || (cp >= 0x1F468 && cp <= 0x1F487)   // 各种人物动作
        || (cp >= 0x1F64B && cp <= 0x1F64F)   // 举手/鞠躬等
        || (cp >= 0x1F44A && cp <= 0x1F44F)   // 手势
        || (cp >= 0x1F446 && cp <= 0x1F449)   // 手指方向
        || (cp >= 0x1F590 && cp <= 0x1F596)   // 手掌/手势
        || cp == 0x270A || cp == 0x270B       // 拳头/举手
        || cp == 0x270C || cp == 0x270D       // 胜利/手指
        || (cp >= 0x1FAC0 && cp <= 0x1FAC5)   // 更多人物
        || (cp >= 0x1FAF0 && cp <= 0x1FAF6)   // 手势新
        || (cp >= 0x1F9DE && cp <= 0x1F9DF)   // 精灵/幽灵
        ) {
        return 1; // 人物
    }

    // 动物 & 自然
    if ((cp >= 0x1F400 && cp <= 0x1F43F)     // 动物
        || (cp >= 0x1F980 && cp <= 0x1F984)   // 更多动物
        || (cp >= 0x1F985 && cp <= 0x1F991)   // 虫鱼鸟
        || (cp >= 0x1FAB0 && cp <= 0x1FAB6)   // 新动物
        || (cp >= 0x1F490 && cp <= 0x1F49F)   // 植物/花
        || (cp >= 0x1F330 && cp <= 0x1F331)   // 树苗/常青树
        || cp == 0x1F33F || cp == 0x1F340     // 花/四叶草
        || cp == 0x1F31F || cp == 0x1F320     // 星星/流星
        || cp == 0x2600 || cp == 0x2601       // ☀ ☁
        || cp == 0x2614 || cp == 0x2615       // ☔ ☕
        || cp == 0x26A1 || cp == 0x2744       // ⚡ ❄
        || (cp >= 0x1F300 && cp <= 0x1F30F)   // 自然现象
        || (cp >= 0x1F310 && cp <= 0x1F31E)   // 月亮/星星
        ) {
        return 2; // 动物
    }

    // 食物 & 饮料
    if ((cp >= 0x1F32D && cp <= 0x1F32F)     // 快餐
        || (cp >= 0x1F33D && cp <= 0x1F33E)   // 玉米/米饭
        || (cp >= 0x1F344 && cp <= 0x1F34A)   // 蘑菇/水果
        || (cp >= 0x1F34B && cp <= 0x1F353)   // 更多水果/食物
        || (cp >= 0x1F354 && cp <= 0x1F37F)   // 汉堡至饮料
        || (cp >= 0x1F950 && cp <= 0x1F95F)   // 新食物
        || (cp >= 0x1F960 && cp <= 0x1F96F)   // 更多新食物
        || (cp >= 0x1F9C0 && cp <= 0x1F9C2)   // 奶酪/盐
        || (cp >= 0x1FAD0 && cp <= 0x1FAD6)   // 新食物2
        || cp == 0x1F942 || cp == 0x1F943     // 酒杯/香槟
        || cp == 0x1F37B || cp == 0x1F37C     // 干杯/奶瓶
        ) {
        return 3; // 食物
    }

    // 旅行 & 地点
    if ((cp >= 0x1F680 && cp <= 0x1F6C5)     // 交通/旅行
        || (cp >= 0x1F6D0 && cp <= 0x1F6D2)   // 更多交通
        || (cp >= 0x1F6D5 && cp <= 0x1F6D7)   // 新交通
        || (cp >= 0x1F6EB && cp <= 0x1F6EC)   // 飞机
        || (cp >= 0x1F3E0 && cp <= 0x1F3F0)   // 建筑
        || (cp >= 0x1F30D && cp <= 0x1F30F)   // 地球
        || (cp >= 0x1F3D0 && cp <= 0x1F3DF)   // 地点
        || (cp >= 0x26E9 && cp <= 0x26F5)     // 神社/船
        || cp == 0x26FA || cp == 0x26FD       // 帐篷/油泵
        || cp == 0x2708 || cp == 0x231B       // 飞机/沙漏
        ) {
        return 4; // 旅行
    }

    // 活动
    if ((cp >= 0x1F3A0 && cp <= 0x1F3CF)     // 娱乐/运动
        || (cp >= 0x1F3D0 && cp <= 0x1F3FF)   // 运动/奖杯
        || cp == 0x26BD || cp == 0x26BE       // ⚽ ⚾
        || cp == 0x26F3 || cp == 0x26F4       // 高尔夫/帆船
        || cp == 0x1F4A0 || cp == 0x1F4A1     // 钻石/灯泡
        || cp == 0x1F525 || cp == 0x1F526     // 火/手电
        || cp == 0x1F52E || cp == 0x1F52F     // 水晶/望远镜
        || (cp >= 0x1FA80 && cp <= 0x1FA86)   // 新活动
        ) {
        return 5; // 活动
    }

    // 物品
    if ((cp >= 0x1F4A2 && cp <= 0x1F4F7)     // 物品系列
        || (cp >= 0x1F4F8 && cp <= 0x1F4FC)   // 更多物品
        || (cp >= 0x1F4FD && cp <= 0x1F4FF)   // 投影仪等
        || cp == 0x1F50A || cp == 0x1F50D     // 喇叭/放大镜
        || cp == 0x1F50E || cp == 0x1F511     // 放大镜+ / 钥匙
        || cp == 0x1F512 || cp == 0x1F513     // 🔒 🔓
        || cp == 0x1F516 || cp == 0x1F517     // 书签/链接
        || (cp >= 0x231A && cp <= 0x231B)     // 时钟
        || (cp >= 0x23F0 && cp <= 0x23F3)     // 计时器/闹钟
        || (cp >= 0x1F570 && cp <= 0x1F573)   // 钟表/物品
        || (cp >= 0x1F9E0 && cp <= 0x1F9FF)   // 新物品
        || (cp >= 0x1FA90 && cp <= 0x1FA9F)   // 更多新物品
        || (cp >= 0x1FAA0 && cp <= 0x1FAAF)   // 新物品2
        || (cp >= 0x1FA70 && cp <= 0x1FA74)   // 新物品3
        || cp == 0x2699 || cp == 0x2692       // ⚙ ⚒
        || cp == 0x2694 || cp == 0x2696       // ⚔ ⚖
        ) {
        return 6; // 物品
    }

    // 符号（包括心形、几何符号、箭头等）
    if ((cp >= 0x1F49A && cp <= 0x1F49F)     // 心形
        || cp == 0x2764 || cp == 0x2763       // ❤ ❣
        || cp == 0x1F48B || cp == 0x1F48C     // 唇印/包裹
        || (cp >= 0x1F500 && cp <= 0x1F50C)   // 箭头/符号
        || (cp >= 0x1F51D && cp <= 0x1F53D)   // 更多符号
        || (cp >= 0x1F530 && cp <= 0x1F531)   // 徽章
        || (cp >= 0x1F550 && cp <= 0x1F567)   // 时钟数字
        || (cp >= 0x1F5A4 && cp <= 0x1F5FF)   // 黑心/社交符号
        || (cp >= 0x260E && cp <= 0x2611)     // ☎ ☑
        || (cp >= 0x261D && cp <= 0x262F)     // 手势/符号
        || (cp >= 0x2648 && cp <= 0x2653)     // 星座
        || (cp >= 0x2660 && cp <= 0x2668)     // 牌/音乐符号
        || (cp >= 0x267B && cp <= 0x267F)     // 回收/轮椅
        || (cp >= 0x2695 && cp <= 0x2697)     // 医疗/原子
        || cp == 0x269B || cp == 0x269C       // ♋ ♌
        || cp == 0x26A0 || cp == 0x26A7       // ⚠ ⚧
        || cp == 0x2B05 || cp == 0x2B06       // ⬅ ⬆
        || cp == 0x2B07 || cp == 0x2B1B       // ⬇ ⬛
        || cp == 0x2B1C || cp == 0x2B50       // ⬜ ⭐
        || cp == 0x27A1 || cp == 0x27B0       // ➡ ➰
        || cp == 0x27BF || cp == 0x2934       // ➿ ⤴
        || cp == 0x2935 || cp == 0x25AA       // ⤵ ▪
        || cp == 0x25AB || cp == 0x25B6       // ▫ ▶
        || cp == 0x25C0 || cp == 0x25FB       // ◀ ◻
        || cp == 0x25FC || cp == 0x25FD       // ◼ ◽
        || cp == 0x25FE || cp == 0x303D       // ◾ 〽
        || cp == 0x3297 || cp == 0x3299       // ㊗ ㊙
        || cp == 0x00A9 || cp == 0x00AE       // © ®
        || cp == 0x2122 || cp == 0x2139       // ™ ℹ
        || cp == 0x2328 || cp == 0x23CF       // ⌨ ⏏
        || cp == 0x23ED || cp == 0x23EF       // ⏭ ⏯
        || cp == 0x23F1 || cp == 0x23F2       // ⏱ ⏲
        || cp == 0x23F8 || cp == 0x23F9       // ⏸ ⏹
        || cp == 0x23FA || cp == 0x24C2       // ⏺ Ⓜ
        || cp == 0x203C || cp == 0x2049       // ‼ ⁉
        || cp == 0x20E3 || cp == 0x2122       // 组合键/™
        || cp == 0x267E || cp == 0x267F       // ♾ ♿
        ) {
        return 7; // 符号
    }

    // 默认归类为笑脸
    return 0;
}

/* 从表情 file 属性（如 "1f600"）解析出 codepoint */
uint32_t EmoticonsWidget::parseCodepoint(const QString& fileAttr)
{
    // 可能包含多个 codepoint 用下划线连接（如 "1f1e8_1f1f3" 是中国国旗）
    QStringList parts = fileAttr.split('_');
    if (parts.isEmpty()) return 0;
    // 取第一个主 codepoint 作分类判断
    bool ok = false;
    uint32_t cp = parts[0].toUInt(&ok, 16);
    return ok ? cp : 0;
}

EmoticonsWidget::EmoticonsWidget(SmileyPack& smileyPack_, Settings& settings_, Style& style_,
                                 QWidget* parent)
    : QMenu(parent)
    , smileyPack(smileyPack_)
    , settings(settings_)
    , style(style_)
{
    // 整体背景与文字跟随主题（不再依赖不存在的 .qss 文件），
    // 配色统一走 Style::applyThemeToMenu，与其他菜单同一套规则
    style.applyThemeToMenu(this);
    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const bool light = Style::isLightColor(bg);
    const QString scrollHandle = light ? QStringLiteral("#66404040") : QStringLiteral("#4dc8c8c8");
    const QString scrollHover = light ? QStringLiteral("#a0404040") : QStringLiteral("#80c8c8c8");

    // 主题切换时刷新本窗口配色
    connect(&style, &Style::themeReload, this, [this]() { reloadTheme(); });

    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);

    // 分类标签栏
    buildCategoryButtons();

    // 滚动区域 + 各分类页面
    m_scrollArea = new QScrollArea(this);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setFrameShape(QFrame::NoFrame);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollArea->setStyleSheet(QStringLiteral(
        "QScrollArea { background: transparent; }"
        "QScrollBar:vertical { width: 4px; background: transparent; }"
        "QScrollBar::handle:vertical { background: %1; border-radius: 2px; }"
        "QScrollBar::handle:vertical:hover { background: %2; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
    ).arg(scrollHandle, scrollHover));

    m_scrollContent = new QWidget;
    m_scrollContent->setStyleSheet("background: transparent;");
    auto* scrollLayout = new QVBoxLayout(m_scrollContent);
    scrollLayout->setContentsMargins(6, 6, 6, 6);
    scrollLayout->setSpacing(8);

    // 初始化 9 个分类的网格容器（顶部分类标签已经显示名称，此处不再重复标题）
    for (int i = 0; i < 9; ++i) {
        auto* gridWidget = new QWidget;
        gridWidget->setStyleSheet("background: transparent;");
        auto* gridLayout = new QGridLayout(gridWidget);
        gridLayout->setContentsMargins(0, 0, 0, 0);
        gridLayout->setSpacing(2);
        m_categoryLayouts[i] = gridLayout;
        scrollLayout->addWidget(gridWidget);
    }

    scrollLayout->addStretch();
    m_scrollArea->setWidget(m_scrollContent);
    m_layout->addWidget(m_scrollArea, 1);

    // 将表情按分类填入各网格
    buildCategoryPages();

    // 默认选中第一个分类，滚动到顶部
    m_scrollArea->verticalScrollBar()->setValue(0);
    switchCategory(0);

    updatePopupSize();
}

void EmoticonsWidget::updatePopupSize()
{
    const qreal scale = Style::uiScaleFactor();
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = QGuiApplication::primaryScreen();
    const QSize available = screen ? screen->availableGeometry().size() : QSize(1024, 768);
    const int width = qMin(qRound(340 * scale), available.width());
    setMinimumWidth(width);
    setMaximumWidth(width);
    setMaximumHeight(qMin(qRound(310 * scale), available.height()));
}

/* 构建分类标签按钮栏 */
void EmoticonsWidget::buildCategoryButtons()
{
    m_tabBar = new QWidget(this);
    m_tabBar->setStyleSheet("background: transparent;");
    auto* tabLayout = new QHBoxLayout(m_tabBar);
    tabLayout->setContentsMargins(6, 4, 6, 2);
    tabLayout->setSpacing(0);

    for (int i = 0; i < 9; ++i) {
        static const char* const categoryNames[] = {
            QT_TRANSLATE_NOOP("EmoticonsWidget", "Face"),
            QT_TRANSLATE_NOOP("EmoticonsWidget", "People"),
            QT_TRANSLATE_NOOP("EmoticonsWidget", "Animals"),
            QT_TRANSLATE_NOOP("EmoticonsWidget", "Food"),
            QT_TRANSLATE_NOOP("EmoticonsWidget", "Travel"),
            QT_TRANSLATE_NOOP("EmoticonsWidget", "Activities"),
            QT_TRANSLATE_NOOP("EmoticonsWidget", "Objects"),
            QT_TRANSLATE_NOOP("EmoticonsWidget", "Symbols"),
            QT_TRANSLATE_NOOP("EmoticonsWidget", "Flags"),
        };
        auto* btn = new QPushButton(tr(categoryNames[i]));
        btn->setProperty("qtoxManagedGeometryStyle", true);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFixedHeight(qRound(24 * Style::uiScaleFactor()));
        btn->setStyleSheet(tabButtonStyleSheet());
        btn->setCheckable(true);
        btn->setChecked(i == 0);
        connect(btn, &QPushButton::clicked, this, [this, i]() { switchCategory(i); });
        tabLayout->addWidget(btn, 1);
        m_tabButtons.append(btn);
    }

    m_layout->addWidget(m_tabBar);
}

QString EmoticonsWidget::tabButtonStyleSheet() const
{
    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const bool light = Style::isLightColor(bg);
    const QColor checkedBg = light
        ? style.getColor(Style::ColorPalette::ThemeMedium)
        : style.getColor(Style::ColorPalette::Action);
    const QColor checkedText = Style::isLightColor(checkedBg)
        ? QColor(30, 30, 30) : QColor(255, 255, 255);
    return Style::scaleStyleSheet(QStringLiteral(
        "QPushButton { font-size: 10px; border: none; border-radius: 4px;"
        "  padding: 1px 6px; background: transparent; color: %3; }"
        "QPushButton:hover { background: %1; }"
        "QPushButton:checked { background: %2; color: %4; font-weight: bold; }"
    ).arg(Style::themedInputBackground(bg).name(),
          checkedBg.name(),
          style.getColor(Style::ColorPalette::MainText).name(),
          checkedText.name()), Style::uiScaleFactor());
}

void EmoticonsWidget::reloadTheme()
{
    updatePopupSize();
    style.applyThemeToMenu(this);
    for (QPushButton* btn : m_tabButtons) {
        btn->setFixedHeight(qRound(24 * Style::uiScaleFactor()));
        btn->setStyleSheet(tabButtonStyleSheet());
    }
}

/* 切换分类：显示/隐藏对应网格 */
void EmoticonsWidget::switchCategory(int index)
{
    m_currentCategory = index;
    for (int i = 0; i < 9; ++i) {
        m_tabButtons[i]->setChecked(i == index);
        // 隐藏其他分类的网格
        if (m_categoryLayouts[i] && m_categoryLayouts[i]->parentWidget()) {
            m_categoryLayouts[i]->parentWidget()->setVisible(i == index);
        }
    }
    // 滚动到顶部
    m_scrollArea->verticalScrollBar()->setValue(0);
}

/* 将表情按分类填入网格（分片构建，每片结束让出事件循环） */
void EmoticonsWidget::buildCategoryPages()
{
    m_pendingEmoticonSets = smileyPack.getEmoticons();
    m_emoticonBuildIndex = 0;
    m_emoticonSlowCount = 0;
    m_buildFinished = false;
    m_emoticonBuildTimer.start();

    if (m_emoticonBuildTicker == nullptr) {
        m_emoticonBuildTicker = new QTimer(this);
        m_emoticonBuildTicker->setSingleShot(true);
        connect(m_emoticonBuildTicker, &QTimer::timeout, this, &EmoticonsWidget::buildNextEmoticonSlice);
    }

    // 构建也推迟到下一轮事件循环：点击表情按钮时只创建固定尺寸的面板，
    // 避免任何图标光栅化占住当前鼠标释放事件。
    m_emoticonBuildTicker->start(0);
}

/* 构建一片表情（DEF_EMOTICON_SLICE_SIZE 个），还有剩余就继续下一片 */
void EmoticonsWidget::buildNextEmoticonSlice()
{
    const int px = qMax(24, settings.getEmojiFontPointSize());
    const QSize size(px, px);

    const int end = qMin(m_emoticonBuildIndex + DEF_EMOTICON_SLICE_SIZE, m_pendingEmoticonSets.size());
    QElapsedTimer sliceTimer;
    sliceTimer.start();
    const int begin = m_emoticonBuildIndex;
    for (; m_emoticonBuildIndex < end
           && (m_emoticonBuildIndex == begin || sliceTimer.elapsed() < EMOTICON_SLICE_BUDGET_MS);
         ++m_emoticonBuildIndex) {
        const QStringList& set = m_pendingEmoticonSets.at(m_emoticonBuildIndex);
        if (set.isEmpty() || set.first().isEmpty()) continue;

        // 取第一个字符串（Unicode emoji 字符）的 codepoint 用于分类
        uint32_t cp = 0;
        if (!set.isEmpty() && !set[0].isEmpty()) {
            QVector<uint32_t> ucs4 = set[0].toUcs4();
            cp = ucs4.isEmpty() ? 0 : ucs4[0];
        }

        const int cat = categoryForCodepoint(cp);
        auto* grid = m_categoryLayouts[cat];
        if (!grid) continue;

        auto* button = new QPushButton;
        QElapsedTimer iconTimer;
        iconTimer.start();
        const std::shared_ptr<QIcon> icon = smileyPack.getAsIcon(set[0]);
        const qint64 iconMs = iconTimer.elapsed();
        if (iconMs > 5) {
            ++m_emoticonSlowCount;
        }
        emoticonsIcons.append(icon);
        button->setIcon(icon->pixmap(size));
        button->setToolTip(set.join(" "));
        button->setProperty("sequence", set[0]);
        button->setCursor(Qt::PointingHandCursor);
        button->setFlat(true);
        button->setIconSize(size);
        button->setFixedSize(size);

        connect(button, &QPushButton::clicked, this, &EmoticonsWidget::onSmileyClicked);

        // 计算网格位置（8 列）
        const int count = grid->count();
        const int row2 = count / 8;
        const int col2 = count % 8;
        grid->addWidget(button, row2, col2, 1, 1);
    }

    if (m_emoticonBuildIndex < m_pendingEmoticonSets.size()) {
        // 让渲染、拖动和输入优先于剩余表情的预加载。首屏已经可用，后续图标
        // 只在空闲帧填充，避免 32 位设备连续占满 GUI 线程。
        m_emoticonBuildTicker->start(EMOTICON_SLICE_INTERVAL_MS);
        return;
    }

    const qint64 pageMs = m_emoticonBuildTimer.elapsed();
    if (pageMs > 50 || m_emoticonSlowCount > 0) {
        qWarning().nospace() << "[EmoteLag] buildCategoryPages total " << pageMs << "ms, "
                             << m_pendingEmoticonSets.size() << " icons, " << m_emoticonSlowCount
                             << " slow (>5ms) (THRESHOLD 50ms, 分片构建)";
    }

    // 隐藏空分类的标签按钮
    for (int i = 0; i < 9; ++i) {
        if (m_categoryLayouts[i] && m_categoryLayouts[i]->count() == 0) {
            if (i < m_tabButtons.size()) {
                m_tabButtons[i]->hide();
            }
        }
    }
    // 保留用户当前分类，只有空分类才回退。
    for (int i = 0; i < 9 && m_categoryLayouts[m_currentCategory]->count() == 0; ++i) {
        if (m_categoryLayouts[i] && m_categoryLayouts[i]->count() > 0) {
            switchCategory(i);
            break;
        }
    }

    m_buildFinished = true;
    emit buildFinished();
}

void EmoticonsWidget::resetView()
{
    updatePopupSize();
    m_scrollArea->verticalScrollBar()->setValue(0);
    switchCategory(0);
}

void EmoticonsWidget::onSmileyClicked()
{
    QWidget* sender = qobject_cast<QWidget*>(QObject::sender());
    if (sender != nullptr) {
        const QString sequence =
            sender->property("sequence").toString().replace("&lt;", "<").replace("&gt;", ">");
        emit insertEmoticon(sequence);
    }
}

    QSize EmoticonsWidget::sizeHint() const
    {
        const qreal scale = Style::uiScaleFactor();
        return QSize(qMin(qRound(340 * scale), maximumWidth()),
                     qMin(qRound(300 * scale), maximumHeight()));
    }

void EmoticonsWidget::mouseReleaseEvent(QMouseEvent* ev)
{
    // 不要自行 hide()：表情按钮的 mouse-release 可能被刚弹出的菜单收到，
    // 此处主动隐藏会让窗口“点了没反应”。QMenu 原生会处理菜单外点击关闭。
    QMenu::mouseReleaseEvent(ev);
}

void EmoticonsWidget::wheelEvent(QWheelEvent* e)
{
    // 垂直滚动：透传给 scrollArea，不进行页面切换
    QMenu::wheelEvent(e);
}

void EmoticonsWidget::keyPressEvent(QKeyEvent* e)
{
    std::ignore = e;
    hide();
}
