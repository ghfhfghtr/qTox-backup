/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QColor>
#include <QBrush>
#include <QRectF>
#include <QIcon>
#include <QFont>
#include <QMap>
#include <QObject>
#include <QSize>
#include <functional>

class QString;
class QWidget;
class QTimer;
class Settings;
class QMenu;
class QPushButton;
class QMessageBox;
class QProgressBar;
class QLineEdit;
class QToolButton;
class QAbstractButton;
class RoundedFrame;

class Style : public QObject
{
    Q_OBJECT
public:
    enum class ColorPalette
    {
        TransferGood,
        TransferWait,
        TransferBad,
        TransferMiddle,
        MainText,
        NameActive,
        StatusActive,
        GroundExtra,
        GroundBase,
        Orange,
        Yellow,
        ThemeDark,
        ThemeMediumDark,
        ThemeMedium,
        ThemeLight,
        Action,
        Link,
        SearchHighlighted,
        SelectText,
        ChatBubbleIncoming,
        ChatBubbleOutgoing,
        ChatBubbleIncomingText,
        ChatBubbleOutgoingText,
        CardBackground,
        CardBorder,
        HighlightHover,
        HighlightActive
    };

    enum class Font
    {
        ExtraBig,
        Big,
        BigBold,
        Medium,
        MediumBold,
        Small,
        SmallLight
    };

    enum class MainTheme
    {
        Light,
        Dark
    };
    Q_ENUM(MainTheme)

    static int defaultThemeColor(MainTheme theme);

    // Names use persistent IDs; retired IDs have an empty name.
    static QStringList getThemeColorNames();
    static bool isThemeColorAvailable(int id);
    struct ThemeColors {
        QColor canvas, surface, input, border, text, secondary;
        QColor navigation, navigationRaised, navigationText, navigationMuted;
        QColor accent, accentHover, accentPressed, accentSoft, incoming, outgoing;
    };
    static const ThemeColors& defaultThemeColors();
    static const ThemeColors& darkThemeColors();
    static const ThemeColors& lavenderThemeColors();
    static const ThemeColors& roseThemeColors();
    static const ThemeColors& mochaThemeColors();
    static const ThemeColors& starNightThemeColors();
    static const ThemeColors& phantomVioletThemeColors();
    static const ThemeColors& crystalGlassThemeColors();
    static const ThemeColors& neonPrismThemeColors();
    bool isCrystalGlassTheme() const;
    bool isTintedTheme() const;
    bool isLavenderTheme() const;
    const ThemeColors* controlThemeColors() const;
    bool isDarkTheme() const;
    QIcon disclosureIcon(bool expanded, int size, qreal dpr = 1.0, bool filled = false, bool themedAccent = false);
    QColor expandHandleColor();
    QColor controlAccent(ColorPalette original);
    QColor controlAccent(const QColor& original) const;
    bool isDefaultTheme() const;
    QString themeControlStyleSheet(const QString& scope) const;
    // 标签页与数据列表共用同一份主题配色规则（传输的文件 / 共享文件柜共用）
    QString tabbedPageStyleSheet() const;
    // 深色参考方案的渐变轮廓与控件表面统一入口，其他主题返回空样式。
    QString darkReferenceStyleSheet(const QString& scope) const;
    QString actionSurfaceStyleSheet(const QString& selector) const;
    static QBrush darkControlPaintBrush(const QRectF& area, int state = 0);
    static QColor darkControlInk();
    static QString darkOutlineBrush(bool emphasis = false);
    static QBrush darkOutlinePaintBrush(const QRectF& area, bool emphasis = false);
    void applyToggleColors(QWidget* root);
    void applyContactTabIcons(QWidget* root);
    void applyComposerExpandButton(QAbstractButton* button, bool expanded);
    static QString getThemeFolder(int themeColor);
    static QString getThemeName();
    static QFont getFont(Font font);
    static void repolish(QWidget* w);
    void applyTheme();
    static constexpr int AutomaticUiScale = -1;
    static constexpr int MaximumUiScale = 6;
    // 原有 0~4 档保持含义，新增 1.75~3 倍，-1 为自动。
    void setUiScale(int level);
    // 隐藏页面合并主题刷新，显示前补齐，避免缩放遍历全部历史消息。
    void connectThemeReload(QWidget* widget, std::function<void()> refresh);
    // 主题重建只替换页面内容，不改变页面自身的显示/隐藏状态。
    static void rebuildWidgetContents(QWidget* page, const std::function<void()>& rebuild);
    // 【自定义】当前全局界面大小档位
    static int getUiScale();
    // 【自定义】当前档位对应的缩放系数（1=标准，即 1.0）
    static qreal uiScaleFactor();
    static qreal selectionIndicatorWidth() { return 2.5 * uiScaleFactor(); }
    static qreal requestedUiScaleFactor(int level);
    static int steppedUiScaleLevel(int level, int direction);
    static qreal fittedUiScaleFactor(int level, const QSize& availableLogicalSize);
    static QSize fittedWindowSize(const QSize& preferred, const QSize& availableLogicalSize);
    static QString scaleStyleSheet(const QString& source, qreal factor);
    static QString groupBoxGeometryStyleSheet();
    static void scaleUiTree(QWidget* root);
    static void setScaledFont(QWidget* widget, const QFont& font);
    static void setPageHeadingFont(QWidget* heading);
    static void ensureReadableControls(QWidget* root);
    // 胶囊按钮共用样式，圆角跟随实际高度，支持紧凑与中性外观。
    void ensureButtonShape(QAbstractButton* button);
    void applyCapsuleHover(QAbstractButton* button);
    void applyCapsuleButton(QPushButton* button, bool compact = false, bool accent = true);
    // Shared circular treatment for fixed-size icon actions. Unlike a capsule it preserves a
    // 1:1 footprint, so gallery tools remain visually identical to their thumbnails.
    void applyCircularIconButton(QAbstractButton* button);
    void applyContactSearchStyle(QLineEdit* search, QToolButton* filter);
    static void applyInvitationBannerStyle(QPushButton* button);
    static void fitWindowToScreen(QWidget* window, const QSize& preferred, bool reposition = false);
    static QPixmap scaleSvgImage(const QString& path, uint32_t width, uint32_t height);

    Style();
    QString getStylesheet(const QString& filename, const Settings& settings,
                          const QFont& baseFont = QFont());
    QString getStylesheet(const QString& filename, int themeColor, const QFont& baseFont = QFont());
    QString getImagePath(const QString& filename, const Settings& settings);
    QString getImagePath(const QString& filename, int themeColor);
    QColor getColor(ColorPalette entry) const;
    struct SelectionColors {
        QColor background;
        QColor text;
        QColor accent;
        QColor overlay;
    };
    SelectionColors selectionColors(bool focused = true) const;
    QString resolve(const QString& filename, int themeColor, const QFont& baseFont = QFont());
    void setThemeColor(int themeColor, int color);
    void setThemeColor(const QColor& color);
    void initPalette(int themeColor);
    bool isPaletteEmpty() const { return palette.isEmpty(); }
    void initDictColor();
    static QString getThemePath(int themeColor);

    // 【自定义】气泡背景色覆盖：传入无效色表示恢复主题默认
    void setBubbleColorOverride(const QColor& incoming, const QColor& outgoing);
    // 【自定义】气泡文字颜色覆盖
    void setBubbleTextColorOverride(const QColor& incoming, const QColor& outgoing);
    // 【自定义】返回主题调色板中的原始颜色（忽略气泡覆盖），供设置界面取"默认色"
    QColor getBaseColor(ColorPalette entry);

    // 【自定义修改】统一小窗口圆角半径（固定值），供各弹窗复用
    static int uiStyleRadius();

    // 【自定义修改】判断一个颜色是否为浅色（便于按主题明暗自适应对比度）
    static bool isLightColor(const QColor& color);
    static QColor themedHoverOverlay(const QColor& background);
    static qreal contrastRatio(const QColor& first, const QColor& second);
    static QColor readableTextColor(const QColor& background, const QColor& preferred = QColor());
    static QString timerRadioStyle(int fontSize, const QColor& background,
                                   const QColor& text, const QColor& accent);
    // 【自定义修改】基于主背景色，返回对比合适的输入框/控件背景色
    // （深色主题下比主背景略浅，浅色主题下比主背景略深，保证与文字有足够对比）
    static QColor themedInputBackground(const QColor& base);
    // 【自定义修改】基于主背景色，返回在该背景上清晰可见的边框色
    static QColor themedBorder(const QColor& base);
    // 音频设置与变声参数共用的横向滑杆外观，统一主题和缩放行为。
    QString audioSliderStyle();
    struct ToggleColors {
        QColor track;
        QColor border;
        QColor knob;
        QColor knobBorder;
    };
    static QBrush toggleTrackBrush(const QRectF& area, const QColor& background,
                                   const QColor& accent, bool checked, bool enabled);
    static ToggleColors toggleColors(const QColor& background, const QColor& accent,
                                     bool checked, bool enabled);
    // 数值框统一使用主题色三角箭头，调用点不再自行绘制图案。
    QString spinBoxArrowStylesheet();

    /**
     * 【自定义修改】让弹出菜单在任何主题下都清晰可读，且不被背景图的透明规则打掉
     *
     * 颜色取自主题令牌 GroundBase / MainText / HighlightActive，
     * 与 Widget::applyMenuPalette() 同源，故全应用菜单配色一致。
     *
     * 除调色板外还必须写入不透明背景：设置聊天背景图后
     * GenericChatForm::applyChatBackground() 会给自己挂
     * "QWidget { background: transparent; }"，QMenu 会被命中变成全透明，
     * 表现为白底或黑底、与主题无关；且 setStyleSheet() 无法清除，故不会自愈。
     *
     * @param menu 待处理的菜单（可为空）
     */
    void applyThemeToMenu(QMenu* menu);
    QIcon menuIcon(const QString& themeName, const QIcon& fallback) const;
    void applyPreviewCardTheme(RoundedFrame* card);
    void applyThemeToMessageBox(QMessageBox* box);
    void applyThemeToProgressBar(QProgressBar* bar);
    // 顶层提示框显式绘制主题底色和文字，避免继承预览卡片的透明样式。
    void applyThemeToToolTip(QWidget* tooltip);
    void applyThemeToVideoWindow(QWidget* window);
    // 【自定义修改】深色方案下强调控件（开关/主按钮）统一使用的强调色。
    // 与设置页 ToggleSwitch 深色方案开启态完全同色：取 Action 色（即 QPalette::Highlight），
    // 饱和度过低时在同色相上提亮加饱和（算法与 ToggleSwitch::paintEvent 一致）。
    // 仅用于深色主题下替换原来的 TransferGood 绿，浅色主题保持原样。
    QColor darkSchemeAccent();
    // 【自定义修改】按主题明暗取强调色：深色主题返回 darkSchemeAccent()（设置页开关同款蓝），
    // 浅色主题返回 original 指定的原色（保持各浅色主题现有观感不变）
    QColor accentOrOriginal(ColorPalette original);

    // 【自定义修改】返回计算后的强调色（即 QSS 中的 @accentBorder），
    // 用于与设置页滚动条等控件保持一致
    QColor getAccentColor() const;
    // 【自定义修改】返回计算后的按钮高亮色（即 QSS 中的 @btnHighlight），
    // 与主界面按钮完全一致；未计算时回退到 palette.ini 的 action
    QColor getButtonHighlight() const;
// 【自定义修改】当前主题是否由用户彩色主题色派生（默认/深色主题为 false，
    // 彩色主题为 true），供控件区分"无彩色主题的暗边框"
    // 与"跟随主题的彩色边框"
    bool usesThemeColor() const;
    // 【自定义修改】返回当前激活的主题主色；默认/深色主题返回无效色，
    // 供引用消息卡片等按"同色系深色"跟随彩色主题
    QColor getCurrentThemeColor() const;
    // 【自定义修改】引用消息卡片背景色（跟随当前主题）：彩色主题用主题色同系深色，
    // 深色主题用深蓝、默认主题用气泡色压暗；供 Text 在主题切换时重算
    QColor replyCardBackground(const QColor& bubbleBg);
    // 【自定义修改】引用卡片作者名颜色：按卡片背景明度调整发送者色，保证清晰
    static QColor replyCardAuthorColor(const QColor& cardBg, const QColor& senderColor);
    // 【自定义修改】引用卡片正文颜色：按卡片背景明度取黑/白
    static QColor replyCardTextColor(const QColor& cardBg);
    // 【自定义修改】引用卡片背景是否"很浅"（感知亮度 > 0.68 才用黑字，
    // 中等深浅的彩色卡片一律白字）
    static bool isCardColorLight(const QColor& cardBg);

signals:
    void themeReload();

protected:
    /**
     * 【自定义修改】全应用菜单兜底上色
     *
     * 菜单在本项目里有几十处创建点，其中有些是栈上临时对象、没有父对象，
     * 既继承不到祖先样式表，也不在 Widget::findChildren 的扫描范围内。
     * 这里在菜单每次显示时补一次主题（已套用当前主题的直接跳过），
     * 保证任何创建方式都不会漏掉，不再依赖每个调用点自觉调用。
     */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // 【性能优化】把同一轮事件循环内的多次换色/缩放请求合并为一次 themeReload，
    // 避免每个中间步骤都触发全部窗口重建（拖动缩放滑杆时尤其明显）
    void scheduleThemeReload();
    void refreshUiScale();
    QMap<ColorPalette, QColor> palette;
    QMap<QString, QString> dictColor;
    QMap<QString, QString> dictFont;
    QMap<QString, QString> dictTheme;
    // 【自定义】全局界面大小档位（-1=自动，0~9=手动）
    static int uiScaleLevel;
    static qreal effectiveUiScale;
    // 当前激活的主题主色（无效 = 默认/深色主题），供 getCurrentThemeColor() 返回
    QColor currentThemeColor;
    // 气泡背景色覆盖（无效色 = 使用主题默认）
    QColor bubbleIncomingOverride;
    QColor bubbleOutgoingOverride;
    // 气泡文字颜色覆盖（无效色 = 使用主题默认）
    QColor bubbleIncomingTextOverride;
    QColor bubbleOutgoingTextOverride;
    // 【自定义修改】最近一次计算出的强调色（对应 QSS @accentBorder），供控件复用
    QColor accentColor;
    // 【自定义修改】当前主题是否基于用户彩色主题色构建（color.isValid()）
    bool themeColorUsed = false;
    // 【性能优化】最近一次 setThemeColor(themeColor, color) 的入参，-1 表示尚未设置过。
    // 主题与配色都没变时直接返回，跳过这次全量重建
    int lastThemeIdx = -1;
    int lastColorIdx = -1;
    // 【性能优化】已排入本轮事件循环、尚未触发的合并重建定时器（非空表示已有待执行的重建）
    QTimer* themeReloadTimer_ = nullptr;
    // stylesheet filename, font -> stylesheet
    // QString implicit sharing deduplicates stylesheets rather than constructing a new one each time
    std::map<std::pair<const QString, const QFont>, const QString> stylesheetsCache;
    QStringList existingImagesCache;
};
