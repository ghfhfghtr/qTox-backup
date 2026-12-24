/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "style.h"
#include "src/widget/tool/glassmaterial.h"
#include "src/persistence/errorlogpath.h"

#include "src/persistence/settings.h"
#include "src/widget/menu/menumetrics.h"
#include "src/widget/tool/combopopuplayout.h"
#include "src/widget/tool/popupwindowshape.h"
#include "src/widget/tool/themeshimmer.h"
#include "src/widget/form/settings/toggleswitch.h"
#ifdef Q_OS_ANDROID
#include "mobile/mobileuiprobe.h"
#include "mobile/mobilescroll.h"
#include "mobile/mobiledialogbuttons.h"
#endif
#include "src/widget/roundedframe.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QFontInfo>
#include <QGuiApplication>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QSettings>
#include <QSaveFile>
#include <QCryptographicHash>
#include <QStandardPaths>
#include <QStringBuilder>
#include <QApplication>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QStyle>
#include <QStyleHints>
#include <QSvgRenderer>
#include <QTimer>
#include <QWidget>
#include <QScreen>
#include <QWindow>
#include <QLayout>
#include <QFormLayout>
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QListView>
#include <QLineEdit>
#include <QLabel>
#include <QTextDocument>
#include <QToolButton>
#include <QPushButton>
#include <QScrollArea>
#include <QFontMetrics>
#include <QVariant>
#include <QDialog>
#include <QPointer>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QPainterPath>
#include <QRegion>
#include <utility>
#include <cmath>

namespace {
constexpr int kCapsuleButtonHeight = 28;
QColor capsuleOutlineColor(Style& theme, QColor candidate)
{
    const QColor ground = theme.getColor(Style::ColorPalette::GroundBase);
    const QColor card = theme.getColor(Style::ColorPalette::CardBackground);
    const auto luminance = [](const QColor& color) {
        const auto linear = [](qreal value) {
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF())
               + 0.0722 * linear(color.blueF());
    };
    const auto contrast = [&](const QColor& surface) {
        const qreal first = luminance(candidate), second = luminance(surface);
        return (qMax(first, second) + 0.05) / (qMin(first, second) + 0.05);
    };
    // 从本主题边框/强调色出发，只调整明度，保留该主题的色相。
    const qreal step = Style::isLightColor(ground) ? -0.025 : 0.025;
    for (int i = 0; i < 40 && (contrast(ground) < 3.0 || contrast(card) < 3.0); ++i)
        candidate.setHslF(candidate.hslHueF(), candidate.hslSaturationF(),
                          qBound(0.0, candidate.lightnessF() + step, 1.0));
    return candidate;
}
int capsuleMenuReserve(const QAbstractButton* button)
{
    const auto* push = qobject_cast<const QPushButton*>(button);
    return push && push->menu() ? qRound(18 * Style::uiScaleFactor()) : 0;
}

QString capsuleMenuStyleSheet(const QAbstractButton* button, int padding, const QColor& background)
{
    if (!capsuleMenuReserve(button)) return {};
    return QStringLiteral(
        "QPushButton { padding-right: %1px; }"
        "QPushButton::menu-indicator { subcontrol-origin: padding;"
        " subcontrol-position: center right; right: %2px; width: %3px; height: %3px;"
        " image: url(:/themes/%4/ui/comboDownArrow.svg); }")
        .arg(padding + capsuleMenuReserve(button)).arg(padding)
        .arg(qMax(1, qRound(12 * Style::uiScaleFactor())))
        .arg(Style::isLightColor(background) ? QStringLiteral("default") : QStringLiteral("dark"));
}

int capsuleMinimumWidth(const QAbstractButton* button, int padding, const QStringList& labels = {})
{
    int textWidth = button->fontMetrics().horizontalAdvance(button->text());
    for (const auto& label : labels)
        textWidth = qMax(textWidth, button->fontMetrics().horizontalAdvance(label));
    const int iconWidth = button->icon().isNull() ? 0
        : button->iconSize().width() + qRound(6 * Style::uiScaleFactor());
    return qMax(qRound(72 * Style::uiScaleFactor()),
                textWidth + iconWidth + 2 * padding + capsuleMenuReserve(button));
}
void ensureCapsuleShape(QWidget* widget, Style& style);
enum class TitleControl { None, Minimize, Maximize, Close };

bool isCloseGlyph(const QAbstractButton* button)
{
    QString text = button->text().trimmed();
    text.remove(QChar(0xfe0f));
    return text == QStringLiteral("\u00d7") || text == QStringLiteral("\u2715")
        || text == QStringLiteral("\u2716") || text == QStringLiteral("\u274c")
        || text.compare(QStringLiteral("\\u00d7"), Qt::CaseInsensitive) == 0;
}

TitleControl detectTitleControl(const QAbstractButton* button)
{
    if (!button) return TitleControl::None;
    const QString name = button->objectName();
    if (name == QStringLiteral("qtoxPopupMinimize")) return TitleControl::Minimize;
    if (name == QStringLiteral("qtoxPopupMaximize")) return TitleControl::Maximize;
    if (name == QStringLiteral("qtoxPopupClose")
        || button->property("qtoxPopupCloseButton").toBool()
        || isCloseGlyph(button)) {
        return TitleControl::Close;
    }
    return TitleControl::None;
}
QString withoutCapsuleSuffix(QString sheet)
{
    const int marker = sheet.indexOf(QStringLiteral("\n/* qtox-capsule */"));
    if (marker >= 0) sheet.truncate(marker);
    return sheet;
}
}

/**
 * @enum Style::Font
 *
 * @var ExtraBig
 * @brief [SystemDefault + 2]px, bold
 *
 * @var Big
 * @brief [SystemDefault]px
 *
 * @var BigBold
 * @brief [SystemDefault]px, bold
 *
 * @var Medium
 * @brief [SystemDefault - 1]px
 *
 * @var MediumBold
 * @brief [SystemDefault - 1]px, bold
 *
 * @var Small
 * @brief [SystemDefault - 2]px
 *
 * @var SmallLight
 * @brief [SystemDefault - 2]px, light
 *
 * @var BuiltinThemePath
 * @brief Path to the theme built into the application binary
 */

namespace {
const QLatin1String ThemeSubFolder{"themes/"};
const QLatin1String BuiltinThemeDefaultPath{":themes/default/"};
const QLatin1String BuiltinThemeDarkPath{":themes/dark/"};
} // namespace

// 全局界面大小：-1 自动，0~9 手动，旧档位含义不变。
int Style::uiScaleLevel = AutomaticUiScale;
qreal Style::effectiveUiScale = 1.0;

namespace {

// 【自定义修改】菜单主题代次：主题/配色每变一次就 +1。
// 菜单显示时据此判断自己身上套的是不是当前主题，避免每次弹出都重算样式。
const char* const kMenuThemeGenerationProperty = "qtoxMenuThemeGeneration";
quint64 g_menuThemeGeneration = 1;

QColor blendColor(const QColor& from, const QColor& to, int toPercent)
{
    const int fromPercent = 100 - toPercent;
    return QColor((from.red() * fromPercent + to.red() * toPercent) / 100,
                  (from.green() * fromPercent + to.green() * toPercent) / 100,
                  (from.blue() * fromPercent + to.blue() * toPercent) / 100);
}

} // namespace

Style::Style()
{
    // 兜底：菜单没有统一的创建入口，这里在显示时补主题
    if (QCoreApplication::instance() != nullptr) {
        QCoreApplication::instance()->installEventFilter(this);
    }
    if (auto* gui = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        connect(gui, &QGuiApplication::screenAdded, this, [this](QScreen* screen) {
            connect(screen, &QScreen::availableGeometryChanged, this, [this] { refreshUiScale(); });
            connect(screen, &QScreen::logicalDotsPerInchChanged, this, [this] { refreshUiScale(); });
            refreshUiScale();
        });
        connect(gui, &QGuiApplication::screenRemoved, this, [this] { refreshUiScale(); });
        for (auto* screen : QGuiApplication::screens()) {
            connect(screen, &QScreen::availableGeometryChanged, this, [this] { refreshUiScale(); });
            connect(screen, &QScreen::logicalDotsPerInchChanged, this, [this] { refreshUiScale(); });
        }

    }
}

bool Style::eventFilter(QObject* watched, QEvent* event)
{
#ifdef Q_OS_ANDROID
    if(event->type()==QEvent::ToolTip){event->accept();return true;}
    MobileUiProbe::record(watched,event);
    if (event->type()==QEvent::Show) { MobileScroll::adapt(watched); MobileDialogButtons::adapt(watched); }
#endif
    if (event->type() == QEvent::Polish || event->type() == QEvent::Show) {
        if (auto* toggle = qobject_cast<ToggleSwitch*>(watched)) applyToggleColors(toggle);
        if (auto* button = qobject_cast<QWidget*>(watched)) ensureCapsuleShape(button, *this);
        if (auto* combo = qobject_cast<QComboBox*>(watched)) ComboPopupLayout::apply(combo, *this);
        if (auto* window = qobject_cast<QWidget*>(watched)) PopupWindowShape::apply(window, *this);
        if (auto* control = qobject_cast<QWidget*>(watched)) ThemeShimmer::apply(control, *this);
        if (auto* surface = qobject_cast<QWidget*>(watched)) GlassMaterial::apply(surface, *this);
    }
    if (event->type() == QEvent::Show || event->type() == QEvent::StyleChange
        || event->type() == QEvent::PaletteChange) {
        if (auto* tooltip = qobject_cast<QWidget*>(watched);
            tooltip && tooltip->windowType() == Qt::ToolTip) {
            applyThemeToToolTip(tooltip);
            // Qt 在显示或复用原生提示后还会重置样式，不能只在第一次 Show 时设置。
            if (!tooltip->property("qtoxToolTipThemePending").toBool()) {
                tooltip->setProperty("qtoxToolTipThemePending", true);
                const QPointer<Style> alive(this);
                QTimer::singleShot(0, tooltip, [alive, tooltip] {
                    tooltip->setProperty("qtoxToolTipThemePending", false);
                    if (alive) alive->applyThemeToToolTip(tooltip);
                });
            }
        }
    }
    // QToolTip 会复用同一个原生 QLabel；换内容时未必再次触发 Show/Resize。
    if (event->type() == QEvent::Paint) {
        if (auto* label = qobject_cast<QLabel*>(watched);
            label && label->windowType() == Qt::ToolTip
            && label->property("qtoxToolTipLayoutText").toString() != label->text())
            applyThemeToToolTip(label);
    }
    if (event->type() == QEvent::ScreenChangeInternal || event->type() == QEvent::WindowActivate) {
        if (auto* widget = qobject_cast<QWidget*>(watched); widget && widget->isWindow()) {
            QTimer::singleShot(0, this, [this] { refreshUiScale(); });
        }
    }
    // 在原生菜单测量尺寸之前完成主题与字体，不能等 Show 后才改变行高。
    if (event->type() == QEvent::Polish || event->type() == QEvent::Show) {
        if (auto* menu = qobject_cast<QMenu*>(watched)) {
            const QVariant applied = menu->property(kMenuThemeGenerationProperty);
            if (!applied.isValid() || applied.toULongLong() != g_menuThemeGeneration)
                applyThemeToMenu(menu);
        }
    }
    if (event->type() == QEvent::Show) {
        if (auto* dialog = qobject_cast<QDialog*>(watched)) {
            ensureReadableControls(dialog);
            if (!dialog->property("qtoxPreserveWindowGeometry").toBool())
                fitWindowToScreen(dialog, dialog->size().expandedTo(dialog->sizeHint()));
        }
    }
    return QObject::eventFilter(watched, event);
}

// helper functions
QFont appFont(int pixelSize, QFont::Weight weight)
{
    QFont font;
    font.setPixelSize(pixelSize);
    font.setWeight(weight);
    return font;
}

QString qssifyFont(QFont font)
{
    return QString("%1 %2px \"%3\"").arg(font.weight()).arg(font.pixelSize()).arg(font.family());
}

using MainTheme = Style::MainTheme;
const Style::ThemeColors& Style::defaultThemeColors()
{
    static const ThemeColors colors{
        QColor("#F4F9FC"), QColor("#EEF4F6"), QColor("#E6EDEF"), QColor("#AABBC0"),
        QColor("#172124"), QColor("#46585E"), QColor("#E7EEF0"), QColor("#DDE8EC"),
        QColor("#344B53"), QColor("#65797F"), QColor("#006B7A"), QColor("#005D6B"),
        QColor("#004C58"), QColor("#CEE7EC"), QColor("#E6EFF1"), QColor("#CCE6EB")};
    return colors;
}

const Style::ThemeColors& Style::darkThemeColors()
{
    static const ThemeColors colors{
        QColor("#050C17"), QColor("#0A1729"), QColor("#081322"), QColor("#29466B"),
        QColor("#BED0F4"), QColor("#859ABF"), QColor("#030912"), QColor("#0B1A30"),
        QColor("#BED0F4"), QColor("#859ABF"), darkControlInk(), darkControlInk().lighter(110),
        darkControlInk().darker(125), QColor("#112D52"), QColor("#323232"), QColor("#2267F5")};
    return colors;
}

const Style::ThemeColors& Style::lavenderThemeColors()
{
    static const ThemeColors colors{
        QColor("#E8E2F0"), QColor("#E2DAEB"), QColor("#F0E9F6"), QColor("#B1A1C2"),
        QColor("#40374C"), QColor("#756A83"), QColor("#D9D0E4"), QColor("#CEC1DC"),
        QColor("#40374C"), QColor("#756A83"), QColor("#7C6996"), QColor("#6E5C87"),
        QColor("#615077"), QColor("#D7CCE4"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& Style::roseThemeColors()
{
    static const ThemeColors colors{
        QColor("#F8D2E7"), QColor("#FCE6F2"), QColor("#FFF1F8"), QColor("#DCA5C6"),
        QColor("#56334B"), QColor("#8F6681"), QColor("#F3A5CB"), QColor("#DAB3EB"),
        QColor("#62344F"), QColor("#82506F"), QColor("#BE3F8A"), QColor("#AA327A"),
        QColor("#922568"), QColor("#EDB4D5"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& Style::mochaThemeColors()
{
    static const ThemeColors colors{
        QColor("#EEE5DC"), QColor("#E4D6C8"), QColor("#F5EDE4"), QColor("#B79D85"),
        QColor("#514336"), QColor("#85715F"), QColor("#DFCEBD"), QColor("#D4BFA9"),
        QColor("#514336"), QColor("#85715F"), QColor("#8D6B4E"), QColor("#7E5D42"),
        QColor("#6F5036"), QColor("#D9C2AB"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& Style::starNightThemeColors()
{
    static const ThemeColors colors{
        QColor("#070B18"), QColor("#0C1326"), QColor("#1D2939"), QColor("#344257"),
        QColor("#F4F6FC"), QColor("#91A0B7"), QColor("#0B1224"), QColor("#101B31"),
        QColor("#F4F6FC"), QColor("#8FA0B8"), QColor("#18C6DE"), QColor("#38D4E7"),
        QColor("#0C758C"), QColor("#23274F"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& Style::phantomVioletThemeColors()
{
    static const ThemeColors colors{
        QColor("#0B0817"), QColor("#171025"), QColor("#211830"), QColor("#554467"),
        QColor("#F6F0FC"), QColor("#B3A1C6"), QColor("#10091F"), QColor("#291342"),
        QColor("#F6F0FC"), QColor("#B5A0CC"), QColor("#AC7BF4"), QColor("#C59AFF"),
        QColor("#6D3DA6"), QColor("#39204F"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& Style::crystalGlassThemeColors()
{
    static const ThemeColors colors{
        QColor("#E9ECFC"), QColor("#F3F5FF"), QColor("#FAFBFF"), QColor("#B5BDE9"),
        QColor("#29345A"), QColor("#5D688A"), QColor("#D9DDF6"), QColor("#EBF1FF"),
        QColor("#29345A"), QColor("#61709B"), QColor("#5E58C2"), QColor("#6865D4"),
        QColor("#494CA4"), QColor("#DADFFA"), QColor("#ECEBFF"), QColor("#DDEAFF")};
    return colors;
}

bool Style::isCrystalGlassTheme() const
{
    return isTintedTheme() && lastColorIdx == 20;
}

const Style::ThemeColors& Style::neonPrismThemeColors()
{
    static const ThemeColors colors{
        QColor("#180E3A"), QColor("#24164A"), QColor("#2D1D55"), QColor("#456A99"),
        QColor("#F2EEFF"), QColor("#B4A8D3"), QColor("#120A2D"), QColor("#2D1556"),
        QColor("#EBEFFF"), QColor("#8D9BC1"), QColor("#43DAE7"), QColor("#77F0F6"),
        QColor("#268FAF"), QColor("#352B65"), QColor("#2B2151"), QColor("#1C506D")};
    return colors;
}

namespace {
const Style::ThemeColors& apricotClayThemeColors()
{
    static const Style::ThemeColors colors{
        QColor("#FFF8F5"), QColor("#FFF0E9"), QColor("#FFF9F6"), QColor("#D9B6A6"),
        QColor("#2B201C"), QColor("#6C4F43"), QColor("#FBE9E1"), QColor("#F7DED2"),
        QColor("#684B3D"), QColor("#987566"), QColor("#934D30"), QColor("#803F27"),
        QColor("#6A321F"), QColor("#FFDACA"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& mossMistThemeColors()
{
    static const Style::ThemeColors colors{
        QColor("#F5F8EE"), QColor("#EDF1E6"), QColor("#F9FBF4"), QColor("#A5B29A"),
        QColor("#182119"), QColor("#465443"), QColor("#E9EDE1"), QColor("#DDE6D2"),
        QColor("#31432F"), QColor("#60715B"), QColor("#3B6838"), QColor("#31592F"),
        QColor("#274B27"), QColor("#D7E8CC"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& duskyMauveThemeColors()
{
    static const Style::ThemeColors colors{
        QColor("#141218"), QColor("#211F26"), QColor("#29262F"), QColor("#69616F"),
        QColor("#E6E0E9"), QColor("#CAC4D0"), QColor("#211F26"), QColor("#2B2731"),
        QColor("#E6E0E9"), QColor("#CAC4D0"), QColor("#D0BCFF"), QColor("#DFCEFF"),
        QColor("#675084"), QColor("#4A4458"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& crimsonPulseThemeColors()
{
    static const Style::ThemeColors colors{
        QColor("#0D0A0D"), QColor("#1B1219"), QColor("#21151D"), QColor("#70404E"),
        QColor("#F5E9ED"), QColor("#BE9DA7"), QColor("#0B080C"), QColor("#2E1220"),
        QColor("#FCEBF0"), QColor("#C397A5"), QColor("#F05A79"), QColor("#FF829B"),
        QColor("#963249"), QColor("#3D1C2A"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& gildedOnyxThemeColors()
{
    static const Style::ThemeColors colors{
        QColor("#111212"), QColor("#20211F"), QColor("#292B27"), QColor("#6D6545"),
        QColor("#F2EDDA"), QColor("#BBB49A"), QColor("#0D100E"), QColor("#2A3028"),
        QColor("#F9F1D5"), QColor("#C0B898"), QColor("#D4B65B"), QColor("#E6CF85"),
        QColor("#766025"), QColor("#3D3827"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& moonlitDreamThemeColors()
{
    static const Style::ThemeColors colors{
        QColor("#241E43"), QColor("#4A3D67"), QColor("#30264E"), QColor("#7F6A9A"),
        QColor("#F7EBFA"), QColor("#C9B9D6"), QColor("#1E1838"), QColor("#352951"),
        QColor("#F8EDFA"), QColor("#C7B8D9"), QColor("#C6A2DB"), QColor("#E2C5ED"),
        QColor("#71568D"), QColor("#55416C"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& goldenOrbitThemeColors()
{
    static const Style::ThemeColors colors{
        QColor("#09090F"), QColor("#11121D"), QColor("#191B2C"), QColor("#60536A"),
        QColor("#F5EDE3"), QColor("#B6A89C"), QColor("#100D14"), QColor("#19233E"),
        QColor("#F5EDE3"), QColor("#BDB0A3"), QColor("#E4B47C"), QColor("#F2CCA3"),
        QColor("#79532D"), QColor("#332638"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& oceanThemeColors()
{
    static const Style::ThemeColors colors{
        QColor("#060E30"), QColor("#0B1C4A"), QColor("#102756"), QColor("#35558A"),
        QColor("#E4F3FF"), QColor("#90AFD0"), QColor("#040C2A"), QColor("#102E6B"),
        QColor("#EEF8FF"), QColor("#87B9DA"), QColor("#4A9EF2"), QColor("#6CB8FF"),
        QColor("#184B98"), QColor("#163C74"), QColor(), QColor()};
    return colors;
}

const Style::ThemeColors& referenceThemeColors(int index)
{
    static const Style::ThemeColors themes[] = {
        {QColor("#080D20"), QColor("#10182D"), QColor("#18243C"), QColor("#405475"),
         QColor("#F2F6FF"), QColor("#ADBAD0"), QColor("#070B18"), QColor("#101B35"),
         QColor("#F3F6FF"), QColor("#A6B4CE"), QColor("#3975E7"), QColor("#6397F2"),
         QColor("#174092"), QColor("#263A63"), QColor("#18243A"), QColor("#273D70")},
        {QColor("#0B0D32"), QColor("#11143D"), QColor("#1A1D4A"), QColor("#444879"),
         QColor("#F0F0FF"), QColor("#A7AED4"), QColor("#090B2B"), QColor("#11163E"),
         QColor("#F2F4FF"), QColor("#A6AED2"), QColor("#A766EF"), QColor("#C08AF8"),
         QColor("#61369F"), QColor("#302550"), QColor("#1B1D46"), QColor("#34265D")},
        {QColor("#210B2D"), QColor("#30113F"), QColor("#3B194B"), QColor("#725078"),
         QColor("#FFF1FA"), QColor("#D0AACD"), QColor("#1A0824"), QColor("#32113D"),
         QColor("#FFF1FA"), QColor("#CCA7CC"), QColor("#DF68BA"), QColor("#F18ACD"),
         QColor("#813B8D"), QColor("#51254F"), QColor("#35173F"), QColor("#54275B")},
        {QColor("#10100F"), QColor("#1B1815"), QColor("#28221D"), QColor("#695341"),
         QColor("#FFF4E9"), QColor("#C9AD98"), QColor("#090909"), QColor("#20170F"),
         QColor("#FFF5EA"), QColor("#C8AD97"), QColor("#F18525"), QColor("#FFA34A"),
         QColor("#A84912"), QColor("#573018"), QColor("#29211C"), QColor("#58301A")},
        {QColor("#1D1110"), QColor("#2A1915"), QColor("#3A241D"), QColor("#795542"),
         QColor("#FFF2DD"), QColor("#D2B393"), QColor("#160D0B"), QColor("#311A16"),
         QColor("#FFF0D7"), QColor("#D0AD88"), QColor("#D69A4A"), QColor("#EABF7A"),
         QColor("#8B5524"), QColor("#583629"), QColor("#39251F"), QColor("#684127")}
    };
    return themes[index];
}

int referenceThemeIndex(const Style::ThemeColors* colors)
{
    for (int i = 0; i < 5; ++i) if (colors == &referenceThemeColors(i)) return i;
    return -1;
}

QString referenceGradientEnd(const Style::ThemeColors& colors)
{
    static const char* const ends[] = {"#C7334F", "#AC5EF0", "#EF6AB4", "#F99536", "#D7A85E"};
    const int index = referenceThemeIndex(&colors);
    return QString::fromLatin1(index >= 0 ? ends[index] : "#6965F2");
}

bool nightReferencePalette(const Style::ThemeColors* colors)
{
    return referenceThemeIndex(colors) >= 0 || colors == &Style::starNightThemeColors() || colors == &Style::phantomVioletThemeColors()
        || colors == &oceanThemeColors() || colors == &goldenOrbitThemeColors() || colors == &moonlitDreamThemeColors() || colors == &gildedOnyxThemeColors() || colors == &crimsonPulseThemeColors() || colors == &duskyMauveThemeColors() || colors == &Style::neonPrismThemeColors();
}

const Style::ThemeColors& lotusThemeColors()
{
    static const Style::ThemeColors colors{
        QColor("#D7E9C4"), QColor("#E6F0D7"), QColor("#EDF5E1"), QColor("#86A775"),
        QColor("#1D442B"), QColor("#547247"), QColor("#154B30"), QColor("#6FA947"),
        QColor("#F3F9E9"), QColor("#C7E0AE"), QColor("#397A3B"), QColor("#2B652F"),
        QColor("#205027"), QColor("#C4DDA5"), QColor(), QColor()};
    return colors;
}
}

namespace {
bool lightReferencePalette(const Style::ThemeColors* colors)
{
    return colors == &Style::lavenderThemeColors() || colors == &Style::roseThemeColors()
        || colors == &Style::mochaThemeColors() || colors == &lotusThemeColors()
        || colors == &mossMistThemeColors() || colors == &apricotClayThemeColors()
        || colors == &Style::crystalGlassThemeColors();
}
}

bool Style::isTintedTheme() const
{
    if (lastThemeIdx != lastColorIdx) return false;
    switch (lastColorIdx) {
    case 2: return currentThemeColor == QColor("#F3E8FF");
    case 3: return currentThemeColor == QColor("#FFE4E6");
    case 5: return currentThemeColor == QColor("#F5F0EB");
    case 7: return currentThemeColor == QColor("#070B18");
    case 8: return currentThemeColor == QColor("#0B0817");
    case 9: return currentThemeColor == QColor("#D7E9C4");
    case 10: return currentThemeColor == QColor("#060E30");
    case 11: return currentThemeColor == QColor("#09090F");
    case 12: return currentThemeColor == QColor("#241E43");
    case 13: return currentThemeColor == QColor("#111212");
    case 14: return currentThemeColor == QColor("#07517C");
    case 15: return currentThemeColor == QColor("#0D0A0D");
    case 17: return currentThemeColor == QColor("#141218");
    case 18: return currentThemeColor == QColor("#F5F8EE");
    case 19: return currentThemeColor == QColor("#FFF8F5");
    case 20: return currentThemeColor == QColor("#E9ECFC");
    case 21: return currentThemeColor == QColor("#180E3A");
    case 22: return currentThemeColor == referenceThemeColors(0).canvas;
    case 23: return currentThemeColor == referenceThemeColors(1).canvas;
    case 24: return currentThemeColor == referenceThemeColors(2).canvas;
    case 25: return currentThemeColor == referenceThemeColors(3).canvas;
    case 26: return currentThemeColor == referenceThemeColors(4).canvas;
    default: return false;
    }
}

namespace {
const Style::ThemeColors* tintedSurfaceColors(const QColor& base, bool border)
{
    for (const auto* c : {&Style::lavenderThemeColors(), &Style::roseThemeColors(), &Style::mochaThemeColors(), &Style::starNightThemeColors(), &Style::phantomVioletThemeColors(), &lotusThemeColors(), &oceanThemeColors(), &goldenOrbitThemeColors(), &moonlitDreamThemeColors(), &gildedOnyxThemeColors(), &crimsonPulseThemeColors(), &duskyMauveThemeColors(), &mossMistThemeColors(), &apricotClayThemeColors(), &Style::crystalGlassThemeColors(), &Style::neonPrismThemeColors()})
        if (base == c->canvas || base == c->surface || base == c->navigation || (border && base == c->input)) return c;
    for (int i = 0; i < 5; ++i) {
        const auto& c = referenceThemeColors(i);
        if (base == c.canvas || base == c.surface || base == c.navigation || (border && base == c.input)) return &c;
    }
    return nullptr;
}
}

bool Style::isLavenderTheme() const
{
    return lastThemeIdx == 2 && lastColorIdx == 2 && currentThemeColor == QColor("#F3E8FF");
}

const Style::ThemeColors* Style::controlThemeColors() const
{
    if (isDefaultTheme()) return &defaultThemeColors();
    if (isDarkTheme()) return &darkThemeColors();
    if (isLavenderTheme()) return &lavenderThemeColors();
    if (isTintedTheme()) {
        switch (lastColorIdx) {
        case 3: return &roseThemeColors();
        case 5: return &mochaThemeColors();
        case 7: return &starNightThemeColors();
        case 8: return &phantomVioletThemeColors();
        case 9: return &lotusThemeColors();
        case 10: return &oceanThemeColors();
        case 11: return &goldenOrbitThemeColors();
        case 12: return &moonlitDreamThemeColors();
        case 13: return &gildedOnyxThemeColors();
        case 15: return &crimsonPulseThemeColors();
        case 17: return &duskyMauveThemeColors();
        case 18: return &mossMistThemeColors();
        case 19: return &apricotClayThemeColors();
        case 20: return &crystalGlassThemeColors();
        case 21: return &neonPrismThemeColors();
        case 22: return &referenceThemeColors(0);
        case 23: return &referenceThemeColors(1);
        case 24: return &referenceThemeColors(2);
        case 25: return &referenceThemeColors(3);
        case 26: return &referenceThemeColors(4);
        default: break;
        }
    }
    return nullptr;
}

bool Style::isDarkTheme() const
{
    return lastThemeIdx == 1 && lastColorIdx == 1 && !themeColorUsed;
}

QColor Style::expandHandleColor()
{
    const auto* colors = controlThemeColors();
    return capsuleOutlineColor(*this, colors ? colors->accent : getColor(ColorPalette::Action));
}

QIcon Style::disclosureIcon(bool expanded, int size, qreal dpr, bool filled, bool themedAccent)
{
    QIcon result;
    for (auto mode : {QIcon::Normal, QIcon::Active, QIcon::Selected, QIcon::Disabled}) {
        QColor color = themedAccent ? expandHandleColor() : getColor(ColorPalette::MainText);
        if (mode == QIcon::Disabled) color.setAlpha(130);
        QPixmap pixmap(qRound(size * dpr), qRound(size * dpr));
        pixmap.setDevicePixelRatio(dpr);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(size / 16.0, size / 16.0);
        QPainterPath path;
        if (expanded) { path.moveTo(4, 6); path.lineTo(8, 10); path.lineTo(12, 6); }
        else { path.moveTo(6, 4); path.lineTo(10, 8); path.lineTo(6, 12); }
        if (filled) path.closeSubpath();
        painter.setPen(filled ? QPen(Qt::NoPen) : QPen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(filled ? QBrush(color) : QBrush(Qt::NoBrush));
        painter.drawPath(path);
        painter.end();
        result.addPixmap(pixmap, mode, QIcon::Off);
        result.addPixmap(pixmap, mode, QIcon::On);
    }
    return result;
}

QColor Style::controlAccent(ColorPalette original)
{
    return controlAccent(getColor(original));
}

QColor Style::controlAccent(const QColor& original) const
{
    if (isDefaultTheme()) return defaultThemeColors().accent;
    if (isDarkTheme()) return darkControlInk();
    return isTintedTheme() ? controlThemeColors()->accent : original;
}

bool Style::isDefaultTheme() const
{
    return lastThemeIdx == 0 && lastColorIdx == 0 && !themeColorUsed;
}

void Style::applyComposerExpandButton(QAbstractButton* button, bool expanded)
{
    if (!button) return;
    const qreal scale = uiScaleFactor();
    const QSize size(qRound(46 * scale), qRound(22 * scale));
    const qreal dpr = button->devicePixelRatioF();
    QPixmap image(qRound(size.width() * dpr), qRound(size.height() * dpr));
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(scale, scale);
    painter.setPen(QPen(expandHandleColor(), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    QPolygonF arrow;
    arrow << QPointF(16.0, expanded ? 8.5 : 14.0)
          << QPointF(23.0, expanded ? 14.5 : 8.0)
          << QPointF(30.0, expanded ? 8.5 : 14.0);
    painter.drawPolyline(arrow);
    painter.end();
    const QColor ground = getColor(ColorPalette::GroundBase);
    const QColor bg = themedInputBackground(ground);
    const QColor hoverBg = isLightColor(bg) ? bg.darker(105) : bg.lighter(115);
    const QColor border = themedBorder(ground);
    const int radius = qMax(6, qRound(11 * scale));
    button->setProperty("qtoxManagedGeometryStyle", true);
    button->clearMask();
    button->setFixedSize(size);
    button->setIcon(QIcon(image));
    button->setIconSize(size);
    button->setToolTip(expanded ? tr("收起输入框") : tr("展开输入框"));
    button->setStyleSheet(QStringLiteral(
        "QAbstractButton {"
        " background-color: %1;"
        " background-image: none;"
        " border: 1px solid %2;"
        " border-bottom: none;"
        " border-top-left-radius: %3px;"
        " border-top-right-radius: %3px;"
        " border-bottom-left-radius: 0px;"
        " border-bottom-right-radius: 0px;"
        " padding: 0px;"
        "}"
        "QAbstractButton:hover {"
        " background-color: %4;"
        "}")
        .arg(bg.name(), border.name())
        .arg(radius)
        .arg(hoverBg.name()));
}

void Style::applyToggleColors(QWidget* root)
{
    if (!root) return;
    auto toggles = root->findChildren<ToggleSwitch*>();
    if (auto* toggle = qobject_cast<ToggleSwitch*>(root)) toggles.prepend(toggle);
    for (auto* toggle : toggles)
        toggle->setThemeColors(getColor(ColorPalette::CardBackground), getColor(ColorPalette::MainText),
                               getColor(ColorPalette::Action));
}

void Style::applyContactTabIcons(QWidget* root)
{
    if (!root) return;
    const QList<QPair<QString, QString>> icons{
        {QStringLiteral("filterFriendsTab"), QStringLiteral(":/img/contact.svg")},
        {QStringLiteral("filterGroupsTab"), QStringLiteral(":/img/conference.svg")},
        {QStringLiteral("filterAllTab"), QStringLiteral(":/img/message.svg")}};
    for (const auto& item : icons) {
        auto* button = root->findChild<QPushButton*>(item.first);
        if (!button) continue;
        if (!controlThemeColors()) { button->setIcon(QIcon(item.second)); continue; }
        const auto& colors = *controlThemeColors();
        QIcon icon;
        for (auto mode : {QIcon::Normal, QIcon::Active, QIcon::Disabled, QIcon::Selected}) {
            for (auto state : {QIcon::Off, QIcon::On}) {
                const QColor color = mode == QIcon::Disabled ? colors.secondary
                    : state == QIcon::On || mode == QIcon::Active ? colors.accent : colors.text;
                QPixmap pixmap = scaleSvgImage(item.second, 64, 64);
                QPainter painter(&pixmap);
                painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
                painter.fillRect(pixmap.rect(), color);
                painter.end();
                icon.addPixmap(pixmap, mode, state);
            }
        }
        button->setIcon(icon);
    }
}

namespace {
const QGradientStops& referenceOutlineStops(bool emphasis)
{
    static const QGradientStops stops{{0, QColor("#B9BFF2")}, {.38, QColor("#8BABEA")},
                                     {.72, QColor("#2879E5")}, {1, QColor("#123664")}};
    static const QGradientStops subdued{{0, QColor("#425578")}, {.38, QColor("#384E73")},
                                       {.72, QColor("#285082")}, {1, QColor("#1B3457")}};
    return emphasis ? stops : subdued;
}
}

QString Style::darkOutlineBrush(bool emphasis)
{
    QString brush = QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:0");
    for (const auto& stop : referenceOutlineStops(emphasis))
        brush += QStringLiteral(",stop:%1 %2").arg(stop.first).arg(stop.second.name());
    return brush + QLatin1Char(')');
}

QBrush Style::darkOutlinePaintBrush(const QRectF& area, bool emphasis)
{
    QLinearGradient gradient(area.topLeft(), area.topRight());
    gradient.setStops(referenceOutlineStops(emphasis));
    return QBrush(gradient);
}

namespace {
const QGradientStops& darkControlStops(int state)
{
    static const QGradientStops normal{{0,QColor("#071321")},{.55,QColor("#103367")},{1,QColor("#0752AC")}};
    static const QGradientStops hover{{0,QColor("#0B203B")},{.55,QColor("#164780")},{1,QColor("#1269CA")}};
    static const QGradientStops pressed{{0,QColor("#06101D")},{.55,QColor("#0C294F")},{1,QColor("#074188")}};
    return state == 1 ? hover : state == 2 ? pressed : normal;
}
QString darkControlFill(int state)
{
    QString result = QStringLiteral("qlineargradient(x1:0,y1:1,x2:1,y2:0");
    for (const auto& stop : darkControlStops(state))
        result += QStringLiteral(",stop:%1 %2").arg(stop.first).arg(stop.second.name());
    return result + QLatin1Char(')');
}
QString referenceActionSurface(const QString& selector, const Style::ThemeColors& c,
    const QString& fill, const QString& hover, const QString& pressed, const QString& outline,
    const QColor& foreground = QColor())
{
    QString sheet = QStringLiteral(
        "/* qtox-action-surface */ __SELECTOR__, __SELECTOR__:enabled { background: __FILL__; color: __TEXT__; border: 1px solid __OUTLINE__; }"
        "__SELECTOR__:hover { background: __HOVER__; border-color: __OUTLINE__; }"
        "__SELECTOR__:pressed { background: __PRESSED__; border-color: __OUTLINE__; }"
        "__SELECTOR__:disabled { background: __INPUT__; color: __SECONDARY__; border-color: __BORDER__; }");
    return sheet.replace(QStringLiteral("__SELECTOR__"), selector)
        .replace(QStringLiteral("__FILL__"), fill)
        .replace(QStringLiteral("__HOVER__"), hover)
        .replace(QStringLiteral("__PRESSED__"), pressed)
        .replace(QStringLiteral("__TEXT__"), (foreground.isValid() ? foreground : c.text).name())
        .replace(QStringLiteral("__OUTLINE__"), outline)
        .replace(QStringLiteral("__INPUT__"), c.input.name())
        .replace(QStringLiteral("__SECONDARY__"), c.secondary.name())
        .replace(QStringLiteral("__BORDER__"), c.border.name());
}
QString darkActionSurface(const QString& selector)
{
    return referenceActionSurface(selector, Style::darkThemeColors(), darkControlFill(0),
        darkControlFill(1), darkControlFill(2), Style::darkOutlineBrush());
}
const QGradientStops& neonControlStops(int state)
{
    static const QGradientStops normal{{0,QColor("#53E4ED")},{.5,QColor("#38C7E5")},{1,QColor("#78ACF2")}};
    static const QGradientStops hover{{0,QColor("#8BF4F5")},{.55,QColor("#58D8EE")},{1,QColor("#94BCF8")}};
    static const QGradientStops pressed{{0,QColor("#34B6C9")},{1,QColor("#5F8EC8")}};
    return state == 1 ? hover : state == 2 ? pressed : normal;
}
QString neonControlFill(int state)
{
    QString fill = QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1");
    for (const auto& stop : neonControlStops(state))
        fill += QStringLiteral(",stop:%1 %2").arg(stop.first).arg(stop.second.name());
    return fill + QLatin1Char(')');
}
QString nightActionSurface(const QString& selector, const Style::ThemeColors& c)
{
    if (referenceThemeIndex(&c) >= 0) {
        const auto gradient = [&](const QColor& left, const QColor& right) {
            return QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 %1,stop:0.7 %2,stop:1 %3)")
                .arg(left.name(), right.name(), referenceGradientEnd(c));
        };
        return referenceActionSurface(selector, c, gradient(c.accentPressed, c.accent.darker(135)),
            gradient(c.accentPressed.lighter(120), c.accent.darker(115)),
            gradient(c.accentPressed.darker(115), c.accent.darker(150)), c.border.name(), c.text);
    }
    if (&c == &Style::neonPrismThemeColors())
        return referenceActionSurface(selector, c,
            neonControlFill(0),
            neonControlFill(1),
            neonControlFill(2),
            c.border.name(), QColor("#102841"));
    if (&c == &duskyMauveThemeColors())
        return referenceActionSurface(selector, c,
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #D0BCFF,stop:1 #C7B2F3)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #DFCEFF,stop:1 #D6C2FB)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #BDA7E7,stop:1 #B39BDC)"),
            c.border.name(), QColor("#381E72"));
    if (&c == &crimsonPulseThemeColors())
        return referenceActionSurface(selector, c,
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #70223B,stop:0.48 #9C2C49,stop:1 #B13B58)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #8A2E48,stop:1 #C94D69)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #51192C,stop:1 #84243D)"), c.border.name());
    if (&c == &gildedOnyxThemeColors())
        return referenceActionSurface(selector, c,
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #B58A2F,stop:0.25 #E0C464,stop:0.48 #FFF0AB,stop:0.72 #D6B64C,stop:1 #A17A27)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #C59A42,stop:0.45 #FFF4BF,stop:0.75 #E7CC70,stop:1 #B58A35)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #A18032,stop:0.48 #D7BC62,stop:1 #A08736)"),
            c.border.name(), QColor("#201A0C"));
    if (&c == &moonlitDreamThemeColors())
        return referenceActionSurface(selector, c,
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #F7E6FA,stop:1 #D6B6E7)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #FFF2FF,stop:1 #E5C9F0)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #D3B3E2,stop:1 #BD98D0)"),
            c.border.name(), QColor("#2D2144"));
    if (&c == &goldenOrbitThemeColors())
        return referenceActionSurface(selector, c,
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #715039,stop:0.48 #3B365D,stop:1 #254E94)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #896246,stop:0.48 #4E467A,stop:1 #3266B1)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #523926,stop:0.48 #2C2846,stop:1 #1C396D)"), c.border.name());
    if (&c == &oceanThemeColors())
        return referenceActionSurface(selector, c,
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #123E8A,stop:0.5 #1955A7,stop:1 #176EC2)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #1C50A1,stop:1 #2589D7)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #0B2C66,stop:1 #125192)"), c.border.name());
    if (&c == &Style::phantomVioletThemeColors())
        return referenceActionSurface(selector, c,
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #602DB1,stop:0.55 #482174,stop:1 #623348)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #7540CA,stop:0.55 #5A2C8C,stop:1 #79445B)"),
            QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #472080,stop:1 #472338)"), c.border.name());
    return referenceActionSurface(selector, c,
        QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #273563,stop:1 #145363)"),
        QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #31457B,stop:1 #176B7B)"),
        QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #1D294D,stop:1 #103F4B)"), c.border.name());
}
QString nightReferenceStyleSheet(const QString& scope, const Style::ThemeColors& c)
{
    const bool controls = scope == QStringLiteral("window/general.qss") || scope == QStringLiteral("settings")
        || scope == QStringLiteral("button") || scope == QStringLiteral("primaryButton")
        || scope == QStringLiteral("login") || scope == QStringLiteral("loginActions")
        || scope == QStringLiteral("profile") || scope == QStringLiteral("dialog")
        || scope == QStringLiteral("progress") || scope == QStringLiteral("navRail/navRail.qss");
    if (!controls) return {};
    static const QString source = [] {
        QFile file(QStringLiteral(":/themes/dark/star-night.qss"));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }();
    QString sheet = source;
    sheet.replace(QStringLiteral("__BUTTON_SURFACE__"), nightActionSurface(QStringLiteral("QPushButton"), c)
        + nightActionSurface(QStringLiteral("QPushButton#loginButton"), c)
        + nightActionSurface(QStringLiteral("QPushButton#createAccountButton"), c)
        + nightActionSurface(QStringLiteral("QPushButton#rowItemBtnSm"), c)
        + nightActionSurface(QStringLiteral("QPushButton#profileBackupButton"), c))
        .replace(QStringLiteral("__NAV__"), c.navigation.name()).replace(QStringLiteral("__NAVRAISED__"), c.navigationRaised.name())
        .replace(QStringLiteral("__SURFACE__"), c.surface.name()).replace(QStringLiteral("__INPUT__"), c.input.name())
        .replace(QStringLiteral("__TEXT__"), c.text.name()).replace(QStringLiteral("__SECONDARY__"), c.secondary.name())
        .replace(QStringLiteral("__BORDER__"), c.border.name()).replace(QStringLiteral("__ACCENT__"), c.accent.name())
        .replace(QStringLiteral("__SOFT__"), c.accentSoft.name()).replace(QStringLiteral("__VIOLET__"), &c == &Style::phantomVioletThemeColors() ? QStringLiteral("#C06F9B") : &c == &oceanThemeColors() ? QStringLiteral("#46CADB") : &c == &goldenOrbitThemeColors() ? QStringLiteral("#6CA6FF") : &c == &moonlitDreamThemeColors() ? QStringLiteral("#E9C4ED") : &c == &gildedOnyxThemeColors() ? QStringLiteral("#F7E8A7") : &c == &crimsonPulseThemeColors() ? QStringLiteral("#BE405A") : &c == &duskyMauveThemeColors() ? QStringLiteral("#B9A4DE") : referenceGradientEnd(c))
        .replace(QStringLiteral("__CARD_FILL__"), &c == &Style::neonPrismThemeColors()
            ? QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #352266,stop:0.5 #24164A,stop:1 #1C2851)") : &c == &Style::phantomVioletThemeColors()
            ? QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #2B1743,stop:0.38 #1C122D,stop:1 #211423)") : &c == &oceanThemeColors() ? QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #10347A,stop:0.48 #0C2357,stop:1 #0B1C4A)") : &c == &goldenOrbitThemeColors() ? QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #3D2B23,stop:0.35 #12121E,stop:0.72 #11121D,stop:1 #1E2440)") : &c == &moonlitDreamThemeColors() ? QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #54406F,stop:0.5 #413458,stop:1 #665078)") : &c == &gildedOnyxThemeColors() ? QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #34362D,stop:0.5 #1C1E1B,stop:1 #2C2A20)") : &c == &crimsonPulseThemeColors() ? QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #2D1722,stop:0.5 #191117,stop:1 #23121B)") : &c == &duskyMauveThemeColors() ? QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #25222C,stop:0.5 #211F26,stop:1 #24212B)") : c.surface.name());
    return Style::scaleStyleSheet(sheet, Style::uiScaleFactor());
}

}

QString Style::actionSurfaceStyleSheet(const QString& selector) const
{
    if ((nightReferencePalette(controlThemeColors())))
        return scaleStyleSheet(nightActionSurface(selector, *controlThemeColors()), uiScaleFactor());
    return isDarkTheme() ? scaleStyleSheet(darkActionSurface(selector), uiScaleFactor()) : QString();
}

QString Style::audioSliderStyle()
{
    const QColor ground = getColor(ColorPalette::GroundBase);
    const QColor fill = themedInputBackground(ground);
    const QColor border = themedBorder(ground);
    const QColor action = getColor(ColorPalette::Action);
    const QColor accent = isTintedTheme() ? controlThemeColors()->accent : action;
    const QColor hover = accent.lighter(115);
    const QColor pressed = accent.darker(112);
    const QColor handleFill = accent.lighter(108);
    return scaleStyleSheet(QStringLiteral(
        "QSlider { min-height: 26px; }"
        "QSlider::groove:horizontal { height: 10px; border: none; border-radius: 5px; background: %1; }"
        "QSlider::sub-page:horizontal { background: %2; border-radius: 5px; }"
        "QSlider::add-page:horizontal { background: %1; border-radius: 5px; }"
        "QSlider::handle:horizontal { background: %3; border: none; width: 20px; height: 20px; margin: -5px 0; border-radius: 10px; }"
        "QSlider::handle:horizontal:hover { background: %4; border: none; width: 20px; height: 20px; margin: -5px 0; border-radius: 10px; }"
        "QSlider::handle:horizontal:pressed { background: %5; border: none; width: 22px; height: 22px; margin: -6px -1px; border-radius: 11px; }"
        "QSlider::sub-page:horizontal:disabled { background: %6; }"
        "QSlider::handle:horizontal:disabled { background: %6; border: none; width: 20px; height: 20px; margin: -5px 0; border-radius: 10px; }")
        .arg(fill.name(), accent.name(), handleFill.name(), hover.name(), pressed.name(), border.name()), uiScaleFactor());
}

QBrush Style::darkControlPaintBrush(const QRectF& area, int state)
{
    if (area.isEmpty()) return QBrush(Qt::NoBrush);
    QLinearGradient gradient(0, 1, 1, 0);
    gradient.setCoordinateMode(QGradient::ObjectBoundingMode);
    gradient.setStops(darkControlStops(state));
    return QBrush(gradient);
}

QColor Style::darkControlInk()
{
    return darkControlStops(1).last().second;
}

QString Style::darkReferenceStyleSheet(const QString& scope) const
{
    if (!isDarkTheme()) return {};
    const bool controls = scope == QStringLiteral("window/general.qss") || scope == QStringLiteral("settings")
        || scope == QStringLiteral("button") || scope == QStringLiteral("primaryButton")
        || scope == QStringLiteral("dialog") || scope == QStringLiteral("login")
        || scope == QStringLiteral("loginActions") || scope == QStringLiteral("progress") || scope == QStringLiteral("profile");
    if (!controls) return {};
    static const QString common = [] {
        QFile file(QStringLiteral(":/themes/dark/reference-controls.qss"));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }();
    static const QString login = [] {
        QFile file(QStringLiteral(":/themes/dark/reference-login.qss"));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }();
    QString sheet = common;
    if (scope == QStringLiteral("login")) sheet += login;
    const auto& c = darkThemeColors();
    sheet.replace(QStringLiteral("__BUTTON_SURFACE__"), darkActionSurface(QStringLiteral("QPushButton"))
        + darkActionSurface(QStringLiteral("QPushButton#loginButton"))
        + darkActionSurface(QStringLiteral("QPushButton#createAccountButton"))
        + darkActionSurface(QStringLiteral("QPushButton#rowItemBtnSm"))
        + darkActionSurface(QStringLiteral("QPushButton#profileBackupButton")))
        .replace(QStringLiteral("__OUTLINE__"), darkOutlineBrush())
        .replace(QStringLiteral("__HERO_OUTLINE__"), darkOutlineBrush(true))
        .replace(QStringLiteral("__FILL__"), darkControlFill(0))
        .replace(QStringLiteral("__HOVER__"), darkControlFill(1))
        .replace(QStringLiteral("__CANVAS__"), c.canvas.name())
        .replace(QStringLiteral("__SURFACE__"), c.surface.name())
        .replace(QStringLiteral("__INPUT__"), c.input.name())
        .replace(QStringLiteral("__BORDER__"), c.border.name())
        .replace(QStringLiteral("__TEXT__"), c.text.name())
        .replace(QStringLiteral("__SECONDARY__"), c.secondary.name())
        .replace(QStringLiteral("__SOFT__"), c.accentSoft.name())
        .replace(QStringLiteral("__ACCENT__"), c.accent.name());
    return scaleStyleSheet(sheet, uiScaleFactor());
}

namespace {
QString lightReferenceStyleSheet(const QString& scope, const Style::ThemeColors& c)
{
    const bool controls = scope == QStringLiteral("window/general.qss") || scope == QStringLiteral("settings")
        || scope == QStringLiteral("button") || scope == QStringLiteral("primaryButton")
        || scope == QStringLiteral("login") || scope == QStringLiteral("loginActions")
        || scope == QStringLiteral("profile") || scope == QStringLiteral("dialog")
        || scope == QStringLiteral("progress") || scope == QStringLiteral("navRail/navRail.qss");
    if (!controls) return {};
    static const QString source = [] {
        QFile file(QStringLiteral(":/themes/default/rose-reference.qss"));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }();
    QString sheet = source;
    if (scope == QStringLiteral("primaryButton"))
        sheet += QStringLiteral("QPushButton:enabled { background: __FILL__; color: white; border-color: __ACCENT__; }");
    const auto gradient = [](const QString& first, const QString& second) {
        return QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 %1,stop:1 %2)").arg(first, second);
    };
    QString navFill = QStringLiteral("qlineargradient(x1:0,y1:1,x2:1,y2:0,stop:0 %1,stop:1 %2)").arg(c.navigation.name(), c.navigationRaised.name());
    QString cardFill = c.surface.name();
    QString fill = gradient(c.accent.name(), c.accentPressed.name());
    QString hover = gradient(c.accentHover.name(), c.accentPressed.name());
    if (&c == &Style::lavenderThemeColors()) {
        navFill = QStringLiteral("qlineargradient(x1:0,y1:1,x2:1,y2:0,stop:0 #BCA0D3,stop:0.5 #D6C0E9,stop:1 #E9DCF8)");
        cardFill = QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #EEE5F8,stop:0.5 #E2D4F0,stop:1 #D8C5EB)");
        fill = gradient(QStringLiteral("#8C6AAD"), QStringLiteral("#654582"));
        hover = gradient(QStringLiteral("#9875B8"), QStringLiteral("#765392"));
    } else if (&c == &Style::roseThemeColors()) {
        navFill = gradient(QStringLiteral("#F9B8DB"), QStringLiteral("#D8A8E6"));
        cardFill = gradient(QStringLiteral("#FFE3F0"), QStringLiteral("#F1C5E4"));
        fill = gradient(QStringLiteral("#C84391"), QStringLiteral("#963471"));
        hover = gradient(QStringLiteral("#D85AA3"), QStringLiteral("#AA3C83"));
    } else if (&c == &Style::mochaThemeColors()) {
        navFill = gradient(QStringLiteral("#EBD6C2"), QStringLiteral("#C9AB90"));
        cardFill = gradient(QStringLiteral("#FAEDDD"), QStringLiteral("#DFC5AD"));
        fill = gradient(QStringLiteral("#916949"), QStringLiteral("#6F4E35"));
        hover = gradient(QStringLiteral("#946D4C"), QStringLiteral("#805C3F"));
    }
    sheet.replace(QStringLiteral("__NAVFILL__"), navFill)
        .replace(QStringLiteral("__CARDFILL__"), cardFill)
        .replace(QStringLiteral("__FILL__"), fill)
        .replace(QStringLiteral("__HOVERFILL__"), hover)
        .replace(QStringLiteral("__SOFTFILL__"), QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 %1,stop:1 %2)").arg(c.input.name(), c.surface.name()))
        .replace(QStringLiteral("__TEXT__"), c.text.name()).replace(QStringLiteral("__SECONDARY__"), c.secondary.name())
        .replace(QStringLiteral("__INPUT__"), c.input.name()).replace(QStringLiteral("__SURFACE__"), c.surface.name())
        .replace(QStringLiteral("__BORDER__"), c.border.name()).replace(QStringLiteral("__ACCENT__"), c.accent.name())
        .replace(QStringLiteral("__HOVER__"), c.accentHover.name()).replace(QStringLiteral("__PRESSED__"), c.accentPressed.name())
        .replace(QStringLiteral("__SOFT__"), c.accentSoft.name());
    return Style::scaleStyleSheet(sheet, Style::uiScaleFactor());
}
}

QString Style::themeControlStyleSheet(const QString& scope) const
{
    if (scope == QStringLiteral("loginLinks")) {
        const auto* colors = controlThemeColors();
        return QStringLiteral(
            "QPushButton#linkBtn, QPushButton#linkBtn:enabled, QPushButton#linkBtn:disabled,"
            "QPushButton#linkBtn:hover, QPushButton#linkBtn:pressed, QPushButton#linkBtn:focus {"
            " background: transparent; background-image: none; border: none; padding: 0; color: %1; }"
            "QPushButton#linkBtn:hover, QPushButton#linkBtn:pressed { color: %2; }")
            .arg((colors ? colors->secondary : palette.value(ColorPalette::MainText)).name(),
                 (colors ? colors->accentHover : palette.value(ColorPalette::Action)).name());
    }
    if ((isDarkTheme() || (nightReferencePalette(controlThemeColors()))) && scope == QStringLiteral("chatForm/buttons.qss"))
        return actionSurfaceStyleSheet(QStringLiteral("QAbstractButton#quickReplyBtn"))
            + actionSurfaceStyleSheet(QStringLiteral("QAbstractButton#startButton"));
    if (scope == QStringLiteral("primaryButton")) {
        if (isCrystalGlassTheme())
            return GlassMaterial::styleSheet(scope, crystalGlassThemeColors(), uiScaleFactor());
        if ((nightReferencePalette(controlThemeColors())))
            return scaleStyleSheet(QStringLiteral("QPushButton { border-radius: 14px; padding: 5px 16px; }"), uiScaleFactor())
                + nightReferenceStyleSheet(scope, *controlThemeColors());
        if (lightReferencePalette(controlThemeColors()))
            return scaleStyleSheet(QStringLiteral("QPushButton { border-radius: 14px; padding: 5px 16px; }"), uiScaleFactor())
                + lightReferenceStyleSheet(scope, *controlThemeColors());
        if (isDarkTheme()) return scaleStyleSheet(QStringLiteral(
            "QPushButton { border-radius: 14px; padding: 5px 16px; }"), uiScaleFactor())
            + darkReferenceStyleSheet(scope);
        const QColor ground = palette.value(ColorPalette::GroundBase);
        const QColor accent = controlAccent(palette.value(ColorPalette::TransferGood));
        const QString foreground = isLightColor(accent) ? QStringLiteral("#202020") : QStringLiteral("#ffffff");
        return ThemeShimmer::gradientBackgrounds(QStringLiteral(
            "QPushButton:enabled { background: %1; color: %2; border: 1px solid %1; border-radius: 14px; padding: 5px 16px; }"
            "QPushButton:enabled:hover { background: %3; border-color: %3; }"
            "QPushButton:enabled:pressed { background: %4; border-color: %4; }"
            "QPushButton:disabled { background: %5; color: %6; border: 1px solid %6; border-radius: 14px; padding: 5px 16px; }")
            .arg(accent.name(), foreground, accent.lighter(108).name(), accent.darker(108).name(),
                 themedInputBackground(ground).name(), themedBorder(ground).name()));
    }
    if (scope == QStringLiteral("comboPopup")) {
        const QColor background = getColor(ColorPalette::CardBackground);
        const QColor text = getColor(ColorPalette::MainText);
        const QColor border = themedBorder(getColor(ColorPalette::GroundBase));
        const auto sel = selectionColors(true);
        const auto hov = selectionColors(false);
        const int radius = PopupWindowShape::radius();
        const int padV = qMax(3, qRound(4 * uiScaleFactor()));
        const int padH = qMax(6, qRound(10 * uiScaleFactor()));
        const int itemRadius = qMax(2, radius - 2);
        return QStringLiteral(
            "QFrame#qtoxComboPopup { background: %1; border: 1px solid %2; border-radius: %6px; padding: 2px; margin: 0; }"
            "QAbstractItemView#qtoxComboPopupView { background: %1; color: %3; border: none; padding: 0; margin: 0; min-height: 0; max-height: 16777215px; outline: none; show-decoration-selected: 1; selection-background-color: %4; selection-color: %5; font-size: %7px; }"
            "QAbstractItemView#qtoxComboPopupView::item { background: transparent; color: %3; min-height: 0; padding: %8px %9px; border-radius: %10px; }"
            "QAbstractItemView#qtoxComboPopupView::item:hover { background: %11; color: %12; }"
            "QAbstractItemView#qtoxComboPopupView::item:selected { background: %4; color: %5; }"
            "QAbstractItemView#qtoxComboPopupView::item:selected:hover { background: %4; color: %5; }")
            .arg(background.name(), isDarkTheme() ? darkOutlineBrush() : border.name(), text.name(),
                 sel.background.name(), sel.text.name())
            .arg(radius).arg(Style::getFont(Font::Medium).pixelSize()).arg(padV).arg(padH).arg(itemRadius)
            .arg(hov.background.name(), hov.text.name());
    }
    if (scope == QStringLiteral("sidebarBoundary")) {
        const QColor border = palette.value(ColorPalette::CardBorder);
        return QStringLiteral("QFrame#sidebarBoundary { background: %1; border: none; margin: 0; padding: 0; }")
            .arg(border.name());
    }
    if (!controlThemeColors()) return {};
    const auto& c = *controlThemeColors();
    QString sheet;
    if (scope == QStringLiteral("navRail/navRail.qss")) {
        // 第一侧栏的内部与右侧分割线统一向导航底色收敛，降低对比而不改几何。
        const QColor divider = blendColor(getAccentColor(), palette.value(ColorPalette::ThemeDark), 35);
        sheet = QStringLiteral("#navRail { border-right-color: %1; } #navRailSeparator { background: %1; }")
            .arg(divider.name());
    } else if (scope == QStringLiteral("window/general.qss") || scope == QStringLiteral("settings")) {
        sheet = QStringLiteral(
            "QPushButton { background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 __INPUT__,stop:1 __SURFACE__); color: __TEXT__; border: 1px solid __BORDER__; }"
            "QPushButton:hover { background: __SOFT__; border-color: __ACCENT__; }"
            "QPushButton:pressed { background: __OUTGOING__; }"
            "QPushButton:disabled { background: __INPUT__; color: __SECONDARY__; border-color: __BORDER__; }"
            "QLineEdit, QComboBox, QAbstractSpinBox { background: __INPUT__; color: __TEXT__; border-color: __BORDER__; }"
            "QLineEdit:focus, QComboBox:focus, QAbstractSpinBox:focus { border-color: __ACCENT__; }"
            "QTabBar::tab { background: __INPUT__; color: __SECONDARY__; }"
            "QTabBar::tab:selected { background: __SURFACE__; color: __ACCENT__; border-bottom: 2px solid __ACCENT__; }"
            "QTabBar::tab:hover { color: __ACCENT__; background: __SOFT__; }");
    } else if (scope == QStringLiteral("window/statusPanel.qss")) {
        sheet = QStringLiteral(
            "#statusPanel, #statusPanel > #statusHead, #statusPanel > #statusHead > #nameLabel { background: __INPUT__; color: __TEXT__; }"
            "#statusPanel > #statusHead > #statusLabel { background: transparent; color: __TEXT__; }"
            "#nameLabel, #statusLabel { color: __TEXT__; }"
            "#statusPanel > #statusHead > #statusButton { background: __INPUT__; }"
            "#statusPanel > #statusHead > #statusButton:hover { background: __SOFT__; }");
    } else if (scope == QStringLiteral("statusButton/statusButton.qss")) {
        sheet = QStringLiteral("QPushButton, QPushButton:default, QPushButton:hover, QPushButton:pressed { background: transparent; border: none; padding: 0px; }"
            "QPushButton::menu-indicator, QPushButton::menu-indicator:pressed, QPushButton::menu-indicator:open { image: none; width: 0px; height: 0px; }");
    } else if (scope == QStringLiteral("loginActions")) {
        sheet = QStringLiteral(
            "#loginButton:disabled, #createAccountButton:disabled { background: __INPUT__; color: __SECONDARY__; }"
            "#loginButton:focus, #createAccountButton:focus { border: 1px solid __ACCENT__; }");
    } else if (scope == QStringLiteral("contactTabs")) {
        sheet = QStringLiteral(
            "QPushButton { background: transparent; color: __SECONDARY__; border: none; border-bottom: 2px solid transparent; }"
            "QPushButton:hover { background: __SOFT__; color: __ACCENT__; }"
            "QPushButton:checked { color: __ACCENT__; border-bottom: 2px solid __ACCENT__; }");
    }
    if (isTintedTheme() && (scope == QStringLiteral("window/general.qss") || scope == QStringLiteral("settings")))
        sheet += QStringLiteral("QTextEdit, QPlainTextEdit, QAbstractItemView { background: __INPUT__; color: __TEXT__; border-color: __BORDER__; }");
    sheet.replace(QStringLiteral("__INPUT__"), c.input.name())
         .replace(QStringLiteral("__TEXT__"), c.text.name())
         .replace(QStringLiteral("__BORDER__"), c.border.name())
         .replace(QStringLiteral("__SOFT__"), c.accentSoft.name())
         .replace(QStringLiteral("__ACCENT__"), c.accent.name())
         .replace(QStringLiteral("__OUTGOING__"), (isDefaultTheme() ? c.outgoing : c.accentSoft).name())
         .replace(QStringLiteral("__SURFACE__"), c.surface.name())
         .replace(QStringLiteral("__SECONDARY__"), c.secondary.name());
    return scaleStyleSheet(sheet, uiScaleFactor()) + darkReferenceStyleSheet(scope)
        + ((lightReferencePalette(controlThemeColors())) ? lightReferenceStyleSheet(scope, *controlThemeColors()) : QString())
        + ((nightReferencePalette(controlThemeColors())) ? nightReferenceStyleSheet(scope, *controlThemeColors()) : QString())
        + (isCrystalGlassTheme() ? GlassMaterial::styleSheet(scope, crystalGlassThemeColors(), uiScaleFactor()) : QString());
}

struct ThemeNameColor
{
    MainTheme type;
    QString name;
    QColor color;
};
const QList<ThemeNameColor> themeNameColors = {
    {MainTheme::Light, QObject::tr("默认"), QColor()},
    {MainTheme::Dark, QObject::tr("深色（Dark）"), QColor()},
    {MainTheme::Light, QObject::tr("薰衣草（Lavender）"), QColor("#F3E8FF")},
    {MainTheme::Light, QObject::tr("玫瑰粉（Rose Pink）"), QColor("#FFE4E6")},
    {MainTheme::Light, QString(), QColor()}, // 停用编号保留，旧设置由统一读取逻辑回退。
    {MainTheme::Light, QObject::tr("奶茶棕（Mocha Brown）"), QColor("#F5F0EB")},
    {MainTheme::Light, QString(), QColor()}, // 已停用编号保留，避免其他主题旧配置错位。
    {MainTheme::Dark, QObject::tr("星夜青（Starry Cyan）"), QColor("#070B18")},
    {MainTheme::Dark, QObject::tr("幻夜紫（Phantom Violet）"), QColor("#0B0817")},
    {MainTheme::Light, QObject::tr("碧荷青（Jade Lotus）"), QColor("#D7E9C4")},
    {MainTheme::Dark, QObject::tr("深海智蓝（Ocean Blue）"), QColor("#060E30")},
    {MainTheme::Dark, QObject::tr("曜金星环（Golden Orbit）"), QColor("#09090F")},
    {MainTheme::Dark, QObject::tr("紫月星眠（Moonlit Dream）"), QColor("#241E43")},
    {MainTheme::Dark, QObject::tr("鎏金墨曜（Gilded Onyx）"), QColor("#111212")},
    {MainTheme::Light, QString(), QColor()}, // 已停用编号保留，避免其他主题旧配置错位。
    {MainTheme::Dark, QObject::tr("赤曜脉冲（Crimson Pulse）"), QColor("#0D0A0D")},
    {MainTheme::Dark, QString(), QColor()}, // 已退役，保留编号 16。
    {MainTheme::Dark, QObject::tr("暮墨柔紫（Dusky Mauve）"), QColor("#141218")},
    {MainTheme::Light, QObject::tr("苔青晨雾（Moss Mist）"), QColor("#F5F8EE")},
    {MainTheme::Light, QObject::tr("杏陶暖霞（Apricot Clay）"), QColor("#FFF8F5")},
    {MainTheme::Light, QObject::tr("琉璃幻光（Crystal Glass）"), QColor("#E9ECFC")},
    {MainTheme::Dark, QObject::tr("幻域霓光（Neon Prism）"), QColor("#180E3A")},
    {MainTheme::Dark, QObject::tr("蓝焰赤影（Azure Flame）"), QColor("#080D20")},
    {MainTheme::Dark, QObject::tr("星穹紫脉（Stellar Violet）"), QColor("#0B0D32")},
    {MainTheme::Dark, QObject::tr("幻紫流光（Violet Glow）"), QColor("#210B2D")},
    {MainTheme::Dark, QObject::tr("曜黑橙锋（Obsidian Orange）"), QColor("#10100F")},
    {MainTheme::Dark, QObject::tr("琥珀鎏金（Amber Gold）"), QColor("#1D1110")},
};

bool Style::isThemeColorAvailable(int id)
{
    return id >= 0 && id < themeNameColors.size() && !themeNameColors[id].name.isEmpty();
}

using ColorPalette = Style::ColorPalette;
const QMap<ColorPalette, QString> aliasColors = {
    {ColorPalette::TransferGood, "transferGood"},
    {ColorPalette::TransferWait, "transferWait"},
    {ColorPalette::TransferBad, "transferBad"},
    {ColorPalette::TransferMiddle, "transferMiddle"},
    {ColorPalette::MainText, "mainText"},
    {ColorPalette::NameActive, "nameActive"},
    {ColorPalette::StatusActive, "statusActive"},
    {ColorPalette::GroundExtra, "groundExtra"},
    {ColorPalette::GroundBase, "groundBase"},
    {ColorPalette::Orange, "orange"},
    {ColorPalette::Yellow, "yellow"},
    {ColorPalette::ThemeDark, "themeDark"},
    {ColorPalette::ThemeMediumDark, "themeMediumDark"},
    {ColorPalette::ThemeMedium, "themeMedium"},
    {ColorPalette::ThemeLight, "themeLight"},
    {ColorPalette::Action, "action"},
    {ColorPalette::Link, "link"},
    {ColorPalette::SearchHighlighted, "searchHighlighted"},
    {ColorPalette::SelectText, "selectText"},
    {ColorPalette::ChatBubbleIncoming, "chatBubbleIncoming"},
    {ColorPalette::ChatBubbleOutgoing, "chatBubbleOutgoing"},
    {ColorPalette::ChatBubbleIncomingText, "chatBubbleIncomingText"},
    {ColorPalette::ChatBubbleOutgoingText, "chatBubbleOutgoingText"},
    {ColorPalette::CardBackground, "cardBackground"},
    {ColorPalette::CardBorder, "cardBorder"},
    {ColorPalette::HighlightHover, "highlightHover"},
    {ColorPalette::HighlightActive, "highlightActive"}
};

// 气泡配色默认值：根据当前主题色自动推导，未设置主题色时按明暗回退
QColor defaultBubbleColor(const ColorPalette entry, int themeColor)
{
    const bool dark = themeNameColors[themeColor].type == MainTheme::Dark;

    // Signal 官方气泡配色（不随主题强调色变化，保持与 Signal 完全一致）：
    //   outgoing 气泡 = Signal Blue #2267F5（纯色）
    //   incoming 气泡 = #EBEBEB（浅）/ #323232（深）
    //   文字：incoming = #1B1B1B / #E9E9E9，outgoing = 白色
    switch (entry) {
    case ColorPalette::ChatBubbleIncoming:
        return dark ? QColor("#323232") : QColor("#ebebeb");
    case ColorPalette::ChatBubbleOutgoing:
        return QColor("#2267f5");
    case ColorPalette::ChatBubbleIncomingText:
        return dark ? QColor("#e9e9e9") : QColor("#1b1b1b");
    case ColorPalette::ChatBubbleOutgoingText:
        return QColor("#ffffff");
    default:
        return QColor("#000");
    }
}

// 【自定义修改】小窗口统一圆角半径（固定值）
int Style::uiStyleRadius()
{
    return 8;
}

// 【自定义修改】按感知亮度判断颜色明暗（0.5 为界）
QColor Style::themedHoverOverlay(const QColor& background)
{
    return isLightColor(background) ? QColor(0, 0, 0, 70) : QColor(255, 255, 255, 90);
}

bool Style::isLightColor(const QColor& color)
{
    // 使用相对亮度公式（sRGB 加权）
    const double luminance =
        (0.299 * color.red() + 0.587 * color.green() + 0.114 * color.blue()) / 255.0;
    return luminance > 0.5;
}

// 【自定义修改】输入框背景：深色主题略提亮、浅色主题略压暗，避免"灰底灰字/灰底看不清"
QColor Style::themedInputBackground(const QColor& base)
{
    if (base == darkThemeColors().canvas || base == darkThemeColors().navigation || base == darkThemeColors().surface || base == darkThemeColors().input) return darkThemeColors().input;
    if (const auto* c = tintedSurfaceColors(base, false)) return c->input;
    if (base == defaultThemeColors().canvas) return defaultThemeColors().input;
    if (isLightColor(base)) {
        // 浅色主题：输入框比背景略深一点，形成层次
        // （不用 QColor::darker：它对接近纯白的颜色几乎无效，会返回原色）
        return QColor(qMax(0, base.red() - 18), qMax(0, base.green() - 18),
                      qMax(0, base.blue() - 18));
    }
    // 深色主题：输入框比深色背景略亮一点
    return base.lighter(140);
}

/**
 * @brief 给任意 QMenu 应用主题配色（全应用菜单配色的唯一实现）
 *
 * 颜色全部取自主题令牌 GroundBase / MainText / HighlightActive，
 * 与 Widget::applyMenuPalette() 使用的令牌完全一致，故各主题表现一致。
 *
 * 【为什么必须写不透明背景】
 * 设了聊天背景图后，GenericChatForm::applyChatBackground() 会给自己挂上
 * "QWidget { background: transparent; }"；QMenu 是 QWidget 子类，会被这条规则
 * 命中而变成全透明，透出底下窗口/桌面，看上去就是白底或黑底、与主题无关。
 * 又因为 setStyleSheet() 没有清除接口，去掉背景图后该规则仍会残留，菜单无法自愈。
 * 而样式表优先级高于调色板，只设 QPalette 盖不住它，因此这里额外用
 * objectName 的 ID 选择器（优先级最高）写入不透明底色。
 *
 * 【自定义修改】递归处理所有子菜单和弹出菜单，确保附件菜单、输入框右键菜单、钉住菜单等
 * 各处创建的 QMenu 都能跟随主题，避免默认主题下出现黑底看不见文字的情况。
 *
 * @param menu 待处理的菜单（可为空）
 */
void Style::applyThemeToMenu(QMenu* menu)
{
    if (menu == nullptr || menu->property("qtoxMenuThemeApplying").toBool()) return;
    menu->setProperty("qtoxMenuThemeApplying",true);
    const auto applying=qScopeGuard([menu]{menu->setProperty("qtoxMenuThemeApplying",false);});
    MenuMetrics::apply(menu);
    const QColor ground = getColor(ColorPalette::GroundBase);
    const QColor text = getColor(ColorPalette::MainText);
    // 悬停/选中用主题强调色，文字保持高对比
    const QColor highlight = selectionColors().background;
    const bool highlightIsLight = isLightColor(highlight);
    const QColor highlightText = highlightIsLight ? QColor(20, 20, 20) : QColor(245, 245, 245);

    // 主题尚未初始化（极早期启动）时只写尺寸规则，绝不写入无效颜色，
    // 否则菜单会退回系统默认外观（深色系统下就是黑底）。
    if (!ground.isValid() || !text.isValid()) {
        menu->setStyleSheet(MenuMetrics::styleSheet(menu));
        return;
    }

    // 禁用项：在文字色与底色之间取中间值，既明显变淡又仍然看得见
    const QColor disabledText = blendColor(text, ground, 45);

    QPalette pal = menu->palette();
    pal.setColor(QPalette::Window, ground);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Base, ground);
    pal.setColor(QPalette::AlternateBase, ground.lighter(112));
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::Highlight, highlight);
    pal.setColor(QPalette::HighlightedText, highlightText);
    pal.setColor(QPalette::ToolTipBase, ground);
    pal.setColor(QPalette::ToolTipText, text);
    // 关闭态同样要有对比度，否则禁用项在深底上完全看不见
    pal.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    menu->setPalette(pal);

    // 窗口内部仍使用不透明主题底色，只有真实轮廓外的四角透明。

    static int menuSerial = 0;
    const QString objName = QStringLiteral("qtoxThemedMenu%1").arg(++menuSerial);
    menu->setObjectName(objName);
    const QString sel = QStringLiteral("#") + objName;

    // Style 统一提供配色，菜单行的居中和保留区由 MenuMetrics 绘制。
    pal.setColor(QPalette::Mid, blendColor(text, ground, 70));
    menu->setPalette(pal);
    menu->setStyleSheet(QStringLiteral(
        "%1 { background-color: %2; color: %3; border: 1px solid %4;"
        " border-radius: %5px; padding: %6px; font-size: %7px; }"
        "%1::item { padding: %9px 0px; margin: 0px; min-height: %8px; font-size: %7px; }")
        .arg(sel, ground.name(), text.name(), pal.color(QPalette::Mid).name())
        .arg(PopupWindowShape::radius()).arg(qRound(4 * uiScaleFactor()))
        .arg(MenuMetrics::fontPixelSize(13)).arg(0)
        .arg(qRound(5 * uiScaleFactor())));
    PopupWindowShape::apply(menu, *this);

    // 记录"已套用哪一代主题"，显示时的事件过滤器据此跳过重复处理
    menu->setProperty(kMenuThemeGenerationProperty,
                      QVariant::fromValue<qulonglong>(g_menuThemeGeneration));

    // 【自定义修改】递归处理所有子菜单，确保各处右键菜单都能正确跟随主题
    const QList<QAction*> actions = menu->actions();
    for (QAction* action : actions) {
        if (action == nullptr) {
            continue;
        }
        if (action->menu() != nullptr) {
            applyThemeToMenu(action->menu());
        }
    }
    // 也处理已挂载的所有子 QMenu（防止某些地方用 addMenu 后又重新创建的情况）
    const QList<QMenu*> submenus = menu->findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly);
    for (QMenu* submenu : submenus) {
        if (submenu != nullptr && submenu != menu) {
            applyThemeToMenu(submenu);
        }
    }
}

QIcon Style::menuIcon(const QString& themeName, const QIcon& fallback) const
{
    return fallback.isNull() ? QIcon::fromTheme(themeName) : fallback;
}

void Style::applyPreviewCardTheme(RoundedFrame* card)
{
    if (!card) return;
    const QColor ground = getColor(ColorPalette::GroundBase);
    QColor background = replyCardBackground(getColor(ColorPalette::ChatBubbleIncoming));
    if (contrastRatio(background, ground) < 1.12) {
        int hue = background.hslHue();
        int saturation = background.hslSaturation();
        int lightness = background.lightness();
        const int direction = isLightColor(ground) ? -1 : 1;
        for (int i = 0; i < 100 && contrastRatio(background, ground) < 1.12; ++i) {
            lightness = qBound(0, lightness + direction * 2, 255);
            background = QColor::fromHsl(hue, saturation, lightness);
        }
    }
    const QColor text = replyCardTextColor(background);
    const QColor accent = replyCardAuthorColor(background, getColor(ColorPalette::Action));
    card->setColors(background, accent, qRound(8 * uiScaleFactor()), qMax(1, qRound(uiScaleFactor())));
    card->setStyleSheet(scaleStyleSheet(QStringLiteral(
        "QLabel { background: transparent; border: none; color: %1; font-size: 12px; }"
        "QLabel#linkPreviewTitle { font-weight: 600; }"
        "QLabel#linkPreviewUrl { color: %2; }"
        "QPushButton { background: transparent; border: none; color: %1;"
        " border-radius: 11px; padding: 0px; font-size: 12px; }"
        "QPushButton:hover { background: %3; }")
        .arg(text.name(), accent.name(), themedHoverOverlay(background).name(QColor::HexArgb)), uiScaleFactor()));
}

QString Style::spinBoxArrowStylesheet()
{
    const bool light = isLightColor(getColor(ColorPalette::GroundBase));
    const QColor accent = getButtonHighlight();
    const int hue = accent.hslHue() >= 0 ? accent.hslHue() : 210;
    const QColor arrowColor = isDarkTheme() ? darkControlInk() : isTintedTheme() && !light ? controlThemeColors()->text : controlThemeColors() ? controlThemeColors()->accent : QColor::fromHsl(hue,
        light ? qBound(160, accent.hslSaturation() + 40, 255)
              : qBound(180, accent.hslSaturation() + 60, 255),
        light ? 120 : 235);

    const auto arrowPath = [&](const QString& name) {
        const QString fallback = QStringLiteral(":/themes/%1/ui/%2")
            .arg(light ? QStringLiteral("default") : QStringLiteral("dark"), name);
        // 带形状版本与颜色的缓存名，避免旧加减号图案被 Qt 缓存继续复用。
        const QString path = QDir(QDir::tempPath()).filePath(QStringLiteral("qtox-triangle-v1-%1-%2")
            .arg(arrowColor.name().mid(1), name));
        if (!QFileInfo::exists(path)) {
            QFile source(QStringLiteral(":/themes/default/ui/") + name);
            if (!source.open(QIODevice::ReadOnly))
                return fallback;
            QByteArray svg = source.readAll();
            svg.replace("#1c1c1c", arrowColor.name().toUtf8());
            QSaveFile target(path);
            if (!target.open(QIODevice::WriteOnly) || target.write(svg) != svg.size() || !target.commit())
                return fallback;
        }
        return QDir::fromNativeSeparators(path);
    };
    return QStringLiteral(
        "QSpinBox::up-arrow, QDoubleSpinBox::up-arrow {"
        " image: url(\"%1\"); width: 12px; height: 12px; }"
        "QSpinBox::down-arrow, QDoubleSpinBox::down-arrow {"
        " image: url(\"%2\"); width: 12px; height: 12px; }")
        .arg(arrowPath(QStringLiteral("spinUpArrow.svg")), arrowPath(QStringLiteral("spinDownArrow.svg")));
}

// 【自定义修改】边框色：在主背景上保证可见（浅底用深边框、深底用浅边框）
QColor Style::themedBorder(const QColor& base)
{
    if (base == darkThemeColors().canvas || base == darkThemeColors().navigation || base == darkThemeColors().surface || base == darkThemeColors().input) return darkThemeColors().border;
    if (const auto* c = tintedSurfaceColors(base, true)) return c->border;
    if (base == defaultThemeColors().canvas) return defaultThemeColors().border;
    if (isLightColor(base)) {
        // 浅色背景：向暗方向偏移固定量，保证边框清晰可见。
        // （不用 QColor::darker：它对接近纯白的颜色几乎无效，会返回原色导致边框隐形）
        return QColor(qMax(0, base.red() - 110), qMax(0, base.green() - 110),
                      qMax(0, base.blue() - 110));
    }
    // 深色纯灰使用中灰边框，其余深底保留亮灰边框。
    const int s = base.saturation();
    if (s < 10) {
        // 深色Dark（纯灰无彩度）：压暗为中等灰
        return QColor(110, 110, 110);
    }
    return QColor(160, 160, 160); // 其余深色主题保持原亮灰
}

void Style::applyThemeToVideoWindow(QWidget* window)
{
    if (!window) return;
    const bool small = window->property("qtoxCallCompact").toBool();
    const qreal scale = uiScaleFactor();
    const QColor ground = getColor(ColorPalette::GroundBase);
    const QColor text = getColor(ColorPalette::MainText);
    const QColor neutral = themedInputBackground(ground);
    const QColor border = themedBorder(ground);
    QPalette colors = window->palette();
    colors.setColor(QPalette::Window, ground);
    colors.setColor(QPalette::WindowText, text);
    window->setPalette(colors);
    const bool callSurface = window->objectName() == QStringLiteral("callVideoView");
    window->setAutoFillBackground(!callSurface);
    if (callSurface) {
        window->setAttribute(Qt::WA_StyledBackground, true);
        const QString sheet = QStringLiteral(
            "QWidget#callVideoView { background: %1; border: 1px solid %2; border-radius: %3px; }"
            "QWidget#callStage, QFrame#callControlTray { background: transparent; border: none; }"
            "QLabel { background: transparent; border: none; color: %4; }"
            "QLabel#callVoiceName { font-size: %5px; font-weight: 600; }"
            "QLabel#callVoiceState, QLabel#callState { font-size: %6px; color: %7; }"
            "QLabel#callTitle { font-size: %8px; font-weight: 600; }")
            .arg(ground.name(), border.name(), QString::number(qRound(18 * scale)), text.name(),
                 QString::number(qRound((small ? 16 : 24) * scale)), QString::number(qRound(12 * scale)),
                 getColor(ColorPalette::StatusActive).name(), QString::number(qRound(14 * scale)));
        if (window->styleSheet() != sheet) window->setStyleSheet(sheet);
    }
    for (auto* button : window->findChildren<QPushButton*>()) {
        const QString action = button->property("qtoxCallAction").toString();
        if (action.isEmpty()) {
            if (button->property("qtoxVideoTextControl").toBool()) applyCapsuleButton(button, true, true);
            continue;
        }
        const bool navigation = action == QStringLiteral("compact") || action == QStringLiteral("detach")
                             || action == QStringLiteral("fullscreen");
        const int side = qRound((navigation ? 28 : small ? 36 : 48) * scale);
        const bool hangup = action == QStringLiteral("hangup");
        const bool muted = button->property("qtoxCallMuted").toBool();
        const bool active = button->property("qtoxCallActive").toBool();
        const QColor fill = hangup ? QColor("#D9414C")
            : active ? getColor(ColorPalette::Action)
            : muted ? blendColor(neutral, text, 16) : neutral;
        const QColor foreground = (hangup || active) ? QColor(Qt::white) : text;
        button->setFixedSize(side, side);
        const QString sheet = QStringLiteral(
            "QPushButton { background: %1; color: %2; border: none; border-radius: %3px; padding: 0; }"
            "QPushButton:hover { background: %4; } QPushButton:pressed { background: %5; }")
            .arg(fill.name(), foreground.name(), QString::number(side / 2),
                 blendColor(fill, foreground, 12).name(), blendColor(fill, foreground, 20).name());
        if (button->styleSheet() != sheet) button->setStyleSheet(sheet);
        const int iconSide = qRound((navigation ? 16 : small ? 18 : 24) * scale);
        const qreal dpr = button->devicePixelRatioF();
        QPixmap icon(qRound(iconSide * dpr), qRound(iconSide * dpr));
        icon.setDevicePixelRatio(dpr);
        icon.fill(Qt::transparent);
        QString source;
        if (action == QStringLiteral("speaker")) source = QStringLiteral("chatForm/volButton.svg");
        if (action == QStringLiteral("preview")) source = QStringLiteral("chatForm/videoButton.svg");
        if (action == QStringLiteral("settings")) {
            source = QStringLiteral("navRail/icons/nav_settings_normal.svg");
            button->setText(QString());
        }
        if (hangup) source = QStringLiteral("chatForm/callButton.svg");
        if (!source.isEmpty()) {
            QPainter painter(&icon);
            const QPixmap original = scaleSvgImage(getImagePath(source, qMax(0, lastThemeIdx)),
                                                  qRound(iconSide * dpr), qRound(iconSide * dpr));
            painter.drawPixmap(QRect(0, 0, iconSide, iconSide), original);
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(QRect(0, 0, iconSide, iconSide), foreground);
        } else {
            QPainter painter(&icon);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.scale(iconSide / 24.0, iconSide / 24.0);
            painter.setPen(QPen(foreground, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            if (action == QStringLiteral("microphone")) {
                painter.setBrush(foreground);
                painter.setPen(Qt::NoPen);
                painter.drawRoundedRect(QRectF(8, 3, 8, 12), 4, 4);
                if (!small) {
                    QPainterPath support;
                    support.moveTo(5, 10);
                    support.cubicTo(5, 18, 19, 18, 19, 10);
                    painter.setBrush(Qt::NoBrush);
                    painter.setPen(QPen(foreground, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    painter.drawPath(support);
                    painter.drawLine(QPointF(12, 17), QPointF(12, 20));
                    painter.drawLine(QPointF(8.5, 20), QPointF(15.5, 20));
                }
            } else if (action == QStringLiteral("compact")) {
                painter.drawRoundedRect(QRectF(3, 4, 18, 15), 2, 2);
                painter.fillRect(QRectF(12, 11, 7, 6), foreground);
            } else if (action == QStringLiteral("detach")) {
                painter.drawRect(QRectF(3, 8, 13, 13));
                painter.drawLine(QPointF(10, 14), QPointF(21, 3));
                painter.drawLine(QPointF(14, 3), QPointF(21, 3));
                painter.drawLine(QPointF(21, 3), QPointF(21, 10));
            } else if (action == QStringLiteral("screenshare")) {
                // 显示器底座 + 向上投屏箭头
                painter.drawRoundedRect(QRectF(2.5, 4, 19, 13), 2.2, 2.2);
                painter.drawLine(QPointF(8.5, 20), QPointF(15.5, 20));
                painter.drawLine(QPointF(12, 17), QPointF(12, 20));
                painter.drawLine(QPointF(12, 13.5), QPointF(12, 7.5));
                painter.drawLine(QPointF(9.2, 10.2), QPointF(12, 7.2));
                painter.drawLine(QPointF(14.8, 10.2), QPointF(12, 7.2));
            } else if (action == QStringLiteral("remotecontrol")) {
                // 远端屏幕框 + 右下角鼠标操控指针
                painter.drawRoundedRect(QRectF(2.5, 4, 17, 13), 2.2, 2.2);
                QPainterPath cursor;
                cursor.moveTo(12.5, 10.5);
                cursor.lineTo(12.5, 21.0);
                cursor.lineTo(15.3, 18.2);
                cursor.lineTo(17.5, 22.0);
                cursor.lineTo(19.2, 21.1);
                cursor.lineTo(17.0, 17.3);
                cursor.lineTo(20.6, 17.3);
                cursor.closeSubpath();
                painter.setPen(Qt::NoPen);
                painter.setBrush(foreground);
                painter.drawPath(cursor);
            } else {
                for (const QRectF corner : {QRectF(3, 3, 5, 5), QRectF(16, 3, 5, 5),
                                          QRectF(3, 16, 5, 5), QRectF(16, 16, 5, 5)}) {
                    const bool right = corner.left() > 12;
                    const bool bottom = corner.top() > 12;
                    const QPointF point(right ? corner.right() : corner.left(), bottom ? corner.bottom() : corner.top());
                    painter.drawLine(point, point + QPointF(right ? -5 : 5, 0));
                    painter.drawLine(point, point + QPointF(0, bottom ? -5 : 5));
                }
            }
        }
        if (muted && (action == QStringLiteral("microphone") || action == QStringLiteral("speaker")
                      || action == QStringLiteral("preview"))) {
            QPainter painter(&icon);
            painter.setRenderHint(QPainter::Antialiasing);
            // A compact call control needs an explicit mute mark; a darker fill alone is
            // too subtle to distinguish from an enabled microphone at small sizes.
            painter.setPen(QPen(fill, qMax(3.5, 3.5 * scale), Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(QPointF(2, 2), QPointF(iconSide - 2, iconSide - 2));
            painter.setPen(QPen(QColor("#D9414C"), qMax(1.8, 1.8 * scale), Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(QPointF(2, 2), QPointF(iconSide - 2, iconSide - 2));
        }
        button->setIcon(QIcon(icon));
        button->setIconSize(QSize(iconSide, iconSide));
        button->setAccessibleName(button->toolTip());
    }
}

void Style::applyThemeToToolTip(QWidget* tooltip)
{
    if (!tooltip) return;
    // 更新调色板、样式会再次触发同类事件，整个主题规则只执行一次。
    static thread_local bool applying = false;
    if (applying) return;
    const QScopedValueRollback<bool> guard(applying, true);
    const QColor background = getColor(ColorPalette::GroundBase);
    QColor text = getColor(ColorPalette::MainText);
    // 提示框不能继承到同亮度文字；保留正常主题文字，异常时回退为高对比色。
    if (isLightColor(background) == isLightColor(text))
        text = isLightColor(background) ? QColor(30, 30, 30) : QColor(240, 240, 240);
    const QColor border = themedBorder(background);
    QPalette colors = tooltip->palette();
    for (const auto role : {QPalette::Window, QPalette::Base, QPalette::ToolTipBase})
        colors.setColor(role, background);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ToolTipText})
        colors.setColor(role, text);
    tooltip->setPalette(colors);
    tooltip->setAttribute(Qt::WA_StyledBackground, true);
    const qreal scale = uiScaleFactor();
    QFont tipFont = tooltip->font();
    tipFont.setPixelSize(qMax(10, qRound(12 * scale)));
    if (tooltip->font() != tipFont) tooltip->setFont(tipFont);
    const QString qss = QStringLiteral(
        "QToolTip, QLabel { background-color: %1; color: %2; border: 1px solid %3;"
        " border-radius: %4px; padding: %5px %6px; font-size: %7px; }")
        .arg(background.name(), text.name(), (isDarkTheme() ? darkOutlineBrush() : border.name()), QString::number(PopupWindowShape::radius()),
             QString::number(4 * scale), QString::number(8 * scale),
             QString::number(qMax(10, qRound(12 * scale))));
    if (tooltip->styleSheet() != qss) tooltip->setStyleSheet(qss);
    if (auto* label = qobject_cast<QLabel*>(tooltip)) {
        // QLabel 的实际尺寸提示包含样式内边距、边框、富文本和图片尺寸。
        // 先清除上一次提示的固定尺寸，不能用纯文字估算图片或短提示。
        label->setMinimumSize(0, 0);
        label->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        label->setWordWrap(false);
        label->ensurePolished();
        const QSize natural = label->sizeHint();
        const auto* screen = tooltip->screen();
        const int available = screen ? screen->availableGeometry().width() - 32 : qRound(360 * scale);
        const int limit = qMax(40, qMin(qRound(360 * scale), available));
        const bool hasImage = label->text().contains(
            QRegularExpression(QStringLiteral("<img\\b"), QRegularExpression::CaseInsensitiveOption));
        if (!hasImage && natural.width() > limit) {
            label->setWordWrap(true);
            label->setFixedWidth(limit);
            label->setFixedHeight(qMax(natural.height(), label->heightForWidth(limit)));
        } else {
            // 图片预览已有按原始比例缩放的上限，不套用文字提示的宽度。
            label->setFixedSize(natural);
        }
        label->setProperty("qtoxToolTipLayoutText", label->text());
    }
    tooltip->ensurePolished();
    tooltip->adjustSize();
    PopupWindowShape::apply(tooltip, *this);
    if (!tooltip->property("qtoxToolTipThemeConnected").toBool()) {
        tooltip->setProperty("qtoxToolTipThemeConnected", true);
        connect(this, &Style::themeReload, tooltip, [this, tooltip] {
            applyThemeToToolTip(tooltip);
        });
    }
}

void Style::applyThemeToMessageBox(QMessageBox* box)
{
    if (box == nullptr) return;
    const QColor background = getColor(ColorPalette::GroundBase);
    const QColor text = getColor(ColorPalette::MainText);
    const QColor button = themedInputBackground(background);
    const QColor border = themedBorder(background);
    const QColor accent = getColor(ColorPalette::Action);
    // 显式使用 Qt 弹窗并设置不透明底色，阻止聊天背景的透明样式透出黑底。
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    box->setOption(QMessageBox::Option::DontUseNativeDialog, true);
#endif
    box->setAttribute(Qt::WA_StyledBackground, true);
    box->setAutoFillBackground(true);
    QPalette colors = box->palette();
    colors.setColor(QPalette::Window, background);
    colors.setColor(QPalette::Base, background);
    colors.setColor(QPalette::WindowText, text);
    colors.setColor(QPalette::Text, text);
    colors.setColor(QPalette::Button, button);
    colors.setColor(QPalette::ButtonText, text);
    box->setPalette(colors);
    box->setFont(getFont(Font::Medium));
    box->setStyleSheet(scaleStyleSheet(QStringLiteral(
        "QMessageBox { background-color: %1; color: %2; }"
        "QMessageBox QLabel { background: transparent; color: %2; }"
        "QMessageBox QDialogButtonBox { background-color: %1; }"
        "QMessageBox QPushButton { background-color: %3; color: %2; border: 1px solid %4;"
        " border-radius: 6px; padding: 6px 16px; min-width: 64px; }"
        "QMessageBox QPushButton:hover, QMessageBox QPushButton:focus { border-color: %5; }"
        "QMessageBox QPushButton:pressed { background-color: %4; }")
        .arg(background.name(), text.name(), button.name(), border.name(), accent.name()), uiScaleFactor())
        + themeControlStyleSheet(QStringLiteral("dialog")));
    // 自动主题变化时，已显示的弹窗也共用此入口刷新；每个弹窗只接线一次。
    if (!box->property("messageBoxThemeConnected").toBool()) {
        box->setProperty("messageBoxThemeConnected", true);
        connect(this, &Style::themeReload, box, [this, box] { applyThemeToMessageBox(box); });
    }
}

void Style::applyThemeToProgressBar(QProgressBar* bar)
{
    if (!bar) return;
    const QColor background = getColor(ColorPalette::GroundBase);
    const QColor text = getColor(ColorPalette::MainText);
    const QColor track = themedInputBackground(background);
    const QColor border = themedBorder(background);
    const QColor accent = getColor(ColorPalette::Action);
    const QColor fill = isLightColor(background) ? accent : accent.darker(130);
    QPalette colors = bar->palette();
    colors.setColor(QPalette::Base, track);
    colors.setColor(QPalette::Text, text);
    colors.setColor(QPalette::Highlight, fill);
    colors.setColor(QPalette::Mid, border);
    bar->setPalette(colors);
    bar->setStyleSheet(scaleStyleSheet(QStringLiteral(
        "QProgressBar { background: %1; color: %2; border: 1px solid %3;"
        " border-radius: 6px; text-align: center; min-height: 18px; max-height: 18px; }"
        "QProgressBar::chunk { background: %4; border-radius: 4px; margin: 1px; }")
        .arg(track.name(), text.name(), border.name(), fill.name()), uiScaleFactor())
        + themeControlStyleSheet(QStringLiteral("progress")));
    bar->setFixedHeight(qMax(qRound(20 * uiScaleFactor()), bar->fontMetrics().height() + qRound(4 * uiScaleFactor())));
    // 仅刷新外观，不重置下载范围、百分比或忙碌状态。
    if (!bar->property("progressBarThemeConnected").toBool()) {
        bar->setProperty("progressBarThemeConnected", true);
        connect(this, &Style::themeReload, bar, [this, bar] { applyThemeToProgressBar(bar); });
    }
}

QBrush Style::toggleTrackBrush(const QRectF& area, const QColor& background,
                               const QColor& accent, bool checked, bool enabled)
{
    if (checked && enabled && accent == neonPrismThemeColors().accent) {
        QLinearGradient gradient(0, 0, 1, 1);
        gradient.setCoordinateMode(QGradient::ObjectBoundingMode);
        gradient.setStops(neonControlStops(0));
        return QBrush(gradient);
    }
    if (checked && enabled && (accent == darkThemeColors().accent || accent == darkControlInk()))
        return darkControlPaintBrush(area);
    return QBrush(toggleColors(background, accent, checked, enabled).track);
}

Style::ToggleColors Style::toggleColors(const QColor& background, const QColor& accent,
                                       bool checked, bool enabled)
{
    Q_UNUSED(background)
    ToggleColors colors;
    const bool darkColors = accent == darkThemeColors().accent || accent == darkControlInk();
    const ThemeColors* additional = nullptr;
    for (const auto* c : {&mochaThemeColors(), &starNightThemeColors(), &phantomVioletThemeColors(), &lotusThemeColors(), &oceanThemeColors(), &goldenOrbitThemeColors(), &moonlitDreamThemeColors(), &gildedOnyxThemeColors(), &crimsonPulseThemeColors(), &duskyMauveThemeColors(), &mossMistThemeColors(), &apricotClayThemeColors(), &Style::crystalGlassThemeColors(), &Style::neonPrismThemeColors()})
        if (accent == c->accent) additional = c;
    for (int i = 0; i < 5; ++i) if (accent == referenceThemeColors(i).accent) additional = &referenceThemeColors(i);
    colors.track = checked ? (accent.isValid() ? accent : defaultThemeColors().accent) : QColor(darkColors ? "#59636F" : accent == lavenderThemeColors().accent ? "#B7ACBF" : accent == roseThemeColors().accent ? "#C4ABB5" : "#9CA3AF");
    if (darkColors && checked) colors.track = darkControlInk();
    if (additional && !checked) colors.track = additional->border;
    if (!enabled) colors.track = checked ? (accent.isValid() ? accent : defaultThemeColors().accent) : QColor("#BBC0C8");
    if (darkColors && !enabled) colors.track = QColor("#394452");
    if (additional && !enabled && !checked) colors.track = additional->border;
    if ((nightReferencePalette(additional)) && !enabled) colors.track = additional->border;
    colors.border = Qt::transparent;
    colors.knob = Qt::white;
    colors.knobBorder = Qt::transparent;
    return colors;
}

// 深色方案的普通操作强调色，独立于开关的固定绿色状态色。
QColor Style::darkSchemeAccent()
{
    if (isDarkTheme()) return darkThemeColors().accent;
    const QColor accent = getColor(ColorPalette::Action);
    if (!accent.isValid() || accent.hslSaturation() >= 150) {
        return accent;
    }
    const int h = accent.hslHue() >= 0 ? accent.hslHue() : 210;
    return QColor::fromHsl(h, qBound(160, accent.hslSaturation() + 60, 235),
                           qBound(150, accent.lightness() + 35, 215));
}

// 【自定义修改】强调色取色规则：深色主题统一用设置页开关同款蓝，浅色主题保持调用方传入的原色
QColor Style::accentOrOriginal(ColorPalette original)
{
    if (isDefaultTheme()) return defaultThemeColors().accent;
    if (isTintedTheme()) return controlThemeColors()->accent;
    if (!isLightColor(getColor(ColorPalette::GroundBase))) {
        return darkSchemeAccent();
    }
    return getColor(original);
}

int Style::defaultThemeColor(MainTheme theme)
{
    for (int i = 0; i < themeNameColors.size(); ++i) {
        if (themeNameColors[i].type == theme) {
            return i;
        }
    }
    return 0;
}

QStringList Style::getThemeColorNames()
{
    QStringList l;

    for (auto t : themeNameColors) {
        l << t.name;
    }

    return l;
}

QString Style::getThemeName()
{
    // TODO: return name of the current theme
    const QString themeName = "default";
    return QStringLiteral("default");
}

QString Style::getThemeFolder(int themeColor)
{
    const QString themeName =
        themeNameColors[themeColor].type == MainTheme::Dark ? QStringLiteral("dark")
                                                            : QStringLiteral("default");
    const QString themeFolder = ThemeSubFolder % themeName;
    const QString fullPath = QStandardPaths::locate(QStandardPaths::AppDataLocation, themeFolder,
                                                    QStandardPaths::LocateDirectory);

    // No themes available, fallback to builtin
    if (fullPath.isEmpty()) {
        return getThemePath(themeColor);
    }

    // 【自定义修改】统一用 '/' 结尾，避免 QDir::separator 在拼接时丢失导致 "darksettings" 之类错误路径
    if (fullPath.endsWith(QLatin1Char('/')) || fullPath.endsWith(QLatin1Char('\\'))) {
        return fullPath;
    }
    return fullPath % QLatin1Char('/');
}

QString Style::groupBoxGeometryStyleSheet()
{
    // 标题放入卡片内部，避免标题背景截断左上方的圆角边框。
    return scaleStyleSheet(QStringLiteral(
        "QGroupBox { margin-top: 0px; padding-top: 32px; }"
        "QGroupBox::title { subcontrol-origin: padding; subcontrol-position: top left;"
        " left: 12px; top: 6px; padding: 0px 4px; background: transparent; border: none; }"),
        uiScaleFactor());
}

QString Style::tabbedPageStyleSheet() const
{
    const QColor baseColor = getColor(ColorPalette::GroundBase);
    const QString bg = baseColor.name();
    const QString text = getColor(ColorPalette::MainText).name();
    const QString border = (isDarkTheme() ? darkOutlineBrush() : themedBorder(baseColor).name());
    const QString headerBorder = themedBorder(baseColor).name();
    const QString altBg = themedInputBackground(baseColor).name();
    const QString selBg = getColor(ColorPalette::Action).name();
    const bool light = isLightColor(baseColor);
    const QString selText = light ? QStringLiteral("#1c1c1c") : QStringLiteral("#ffffff");
    const QString unselText = light ? QStringLiteral("#888888") : QStringLiteral("#aaaaaa");
    const QString hoverBg = light ? baseColor.darker(98).name() : baseColor.lighter(110).name();

    return QStringLiteral(
        "QTabWidget { background: %1; }"
        "QTabWidget::pane {"
        "  border: none;"
        "  border-radius: 8px;"
        "  background: %4;"
        "}"
        "QTabBar::tab {"
        "  background-color: %1; color: %10;"
        "  padding: 8px 18px; margin-right: 2px;"
        "  border: 1px solid %3; border-bottom: none;"
        "  border-top-left-radius: 6px; border-top-right-radius: 6px;"
        "  min-width: 40px;"
        "}"
        "QTabBar::tab:hover { background-color: %11; color: %2; }"
        "QTabBar::tab:selected { background-color: %4; color: %2; border-bottom: 2px solid %5; font-weight: bold; }"
        "QLabel { color: %2; background: transparent; }"
        "QTableView, QTreeWidget, QListWidget { background: %4; alternate-background-color: %1; color: %2;"
        "  border: 1px solid %3; border-radius: 8px; gridline-color: transparent;"
        "  selection-background-color: %5; selection-color: %6; }"
        "QTableView::item, QTreeWidget::item, QListWidget::item { border: none; padding: 3px 6px; }"
        "QTableView::item:hover { background: %1; }"
        "QTableView::item:selected, QTreeWidget::item:selected, QListWidget::item:selected { background: %5; color: %6; }"
        "QHeaderView { background: %4; border: none; }"
        "QHeaderView::section { background: %4; color: %2; border: none;"
        "  border-bottom: 1px solid %12; padding: 6px 8px; }"
    ).arg(bg, text, border, altBg, selBg, selText)
     .replace(QStringLiteral("%10"), unselText)
     .replace(QStringLiteral("%11"), hoverBg)
     .replace(QStringLiteral("%12"), headerBorder);
}

QString Style::getStylesheet(const QString& filename, const Settings& settings, const QFont& baseFont)
{
    return getStylesheet(filename, settings.getThemeColor(), baseFont);
}

QString Style::getStylesheet(const QString& filename, int themeColor, const QFont& baseFont)
{
    const QString fullPath = getThemeFolder(themeColor) + filename;
    const std::pair<const QString, const QFont> cacheKey(fullPath, baseFont);
    auto it = stylesheetsCache.find(cacheKey);
    if (it != stylesheetsCache.end()) {
        // cache hit
        return it->second;
    }
    // cache miss, new styleSheet, read it from file and add to cache
    QString newStylesheet = resolve(filename, themeColor, baseFont);
    if (filename == QStringLiteral("window/general.qss")) newStylesheet += groupBoxGeometryStyleSheet();
    newStylesheet += themeControlStyleSheet(filename);
    // 单聊、群聊及各主题的输入工具按钮共用同一份几何规则。
    if (filename == QStringLiteral("chatForm/buttons.qss"))
        newStylesheet += resolve(QStringLiteral("chatForm/composerButtons.qss"), themeColor, baseFont);

    // 导航结构分隔线始终是一条逻辑像素，不随内容缩放变成粗边框。
    if (filename == QStringLiteral("navRail/navRail.qss"))
        newStylesheet += QStringLiteral("#navRailSeparator { min-height: 1px; max-height: 1px; }");
    newStylesheet.prepend(QStringLiteral("/* qtox-scaled-theme */\n"));
    stylesheetsCache.insert(std::make_pair(cacheKey, newStylesheet));
    return newStylesheet;
}

QString Style::getImagePath(const QString& filename, const Settings& settings)
{
    return getImagePath(filename, settings.getThemeColor());
}

QString Style::getImagePath(const QString& filename, int themeColor)
{
    const auto themedPath = [this, &filename](const QString& originalSource) {
        const QString canonical = QStringLiteral(":/themes/default/") + filename;
        const QString source = filename.startsWith(QStringLiteral("chatForm/search"))
            && QFile::exists(canonical) ? canonical : originalSource;
        const bool arrow = filename.startsWith(QStringLiteral("ui/")) && filename.endsWith(QStringLiteral("Arrow.svg"));
        const bool checkmark = (isDefaultTheme() || isDarkTheme() || isTintedTheme()) && filename == QStringLiteral("settings/checkboxChecked.svg");
        const bool roseNavigation = lightReferencePalette(controlThemeColors());
        const bool starNavigation = (nightReferencePalette(controlThemeColors()));
        const bool navigation = (isDefaultTheme() || isDarkTheme() || roseNavigation || starNavigation) && filename.startsWith(QStringLiteral("navRail/icons/"))
            && !filename.endsWith(QStringLiteral("nav_update_dot.svg"));
        if (!controlThemeColors() || (!filename.startsWith(QStringLiteral("chatForm/")) && !arrow && !checkmark && !navigation)
            || !filename.endsWith(QStringLiteral(".svg"))) return source;
        QFile input(source);
        if (!input.open(QIODevice::ReadOnly)) return source;
        const QByteArray original = input.readAll();
        QString svg = QString::fromUtf8(original);
        static const QRegularExpression green(QStringLiteral("#(?:3cc963|3cb950|2ecc71)"),
                                                QRegularExpression::CaseInsensitiveOption);
        const QColor accent = isDarkTheme() ? darkControlInk() : arrow && isTintedTheme() && !isLightColor(controlThemeColors()->canvas) ? controlThemeColors()->text : controlThemeColors()->accent;
        svg.replace(green, accent.name());
        if (arrow || checkmark) svg.replace(QRegularExpression(QStringLiteral("#[0-9a-fA-F]{6}")), accent.name());
        if (navigation) {
            const auto& c = *controlThemeColors();
            const bool hover = filename.contains(QStringLiteral("hover"));
            const QColor ink = isDefaultTheme() ? (hover ? c.accent : c.navigationText) : starNavigation ? (hover ? c.accent : c.navigationMuted) : roseNavigation ? (hover ? c.navigationText : c.navigationMuted)
                                               : (hover ? c.text : c.secondary);
            svg.replace(QRegularExpression(QStringLiteral("#[0-9a-fA-F]{6}")), ink.name());
        }
        if (svg.toUtf8() == original) return source;
        const QByteArray data = svg.toUtf8();
        const QString key = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
        const QString path = QDir::tempPath() + QStringLiteral("/qtox-default-v1-") + key + QStringLiteral(".svg");
        if (!QFileInfo::exists(path)) {
            QSaveFile output(path);
            if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size() || !output.commit()) return source;
        }
        return QDir::fromNativeSeparators(path);
    };
    QString fullPath = getThemeFolder(themeColor) + filename;

    // search for image in cache
    if (existingImagesCache.contains(fullPath)) {
        return themedPath(fullPath);
    }

    // if not in cache
    if (QFileInfo::exists(fullPath)) {
        existingImagesCache << fullPath;
        return themedPath(fullPath);
    }
    qWarning() << "Failed to open file (using defaults):" << fullPath;

    fullPath = getThemePath(themeColor) % filename;

    if (QFileInfo::exists(fullPath)) {
        return themedPath(fullPath);
    }
    qWarning() << "Failed to open default file:" << fullPath;
    return {};
}

QColor Style::getColor(ColorPalette entry) const
{
    // 【自定义】用户自定义的气泡背景色优先于主题调色板
    if (entry == ColorPalette::ChatBubbleIncoming && bubbleIncomingOverride.isValid()) {
        return bubbleIncomingOverride;
    }
    if (entry == ColorPalette::ChatBubbleOutgoing && bubbleOutgoingOverride.isValid()) {
        return bubbleOutgoingOverride;
    }
    // 【自定义】用户自定义的气泡文字颜色
    if (entry == ColorPalette::ChatBubbleIncomingText && bubbleIncomingTextOverride.isValid()) {
        return bubbleIncomingTextOverride;
    }
    if (entry == ColorPalette::ChatBubbleOutgoingText && bubbleOutgoingTextOverride.isValid()) {
        return bubbleOutgoingTextOverride;
    }
    return palette[entry];
}

QColor Style::getBaseColor(ColorPalette entry)
{
    return palette[entry];
}

QColor Style::getAccentColor() const
{
    return accentColor.isValid() ? accentColor : QColor(90, 165, 120);
}

qreal Style::contrastRatio(const QColor& first, const QColor& second)
{
    auto luminance=[](const QColor& color) {
        auto linear=[](qreal value) { return value<=0.04045 ? value/12.92 : std::pow((value+0.055)/1.055,2.4); };
        return 0.2126*linear(color.redF())+0.7152*linear(color.greenF())+0.0722*linear(color.blueF());
    };
    const qreal a=luminance(first), b=luminance(second);
    return (qMax(a,b)+0.05)/(qMin(a,b)+0.05);
}

QColor Style::readableTextColor(const QColor& background, const QColor& preferred)
{
    // 配色只在此处决定；保留清晰的自定义色，否则统一使用舒适的深色或浅色。
    const QColor base=background.isValid()?background:QColor(Qt::white);
    const QColor dark(QStringLiteral("#20242A")), light(QStringLiteral("#F5F7FA"));
    QColor target=contrastRatio(base,dark)>=contrastRatio(base,light)?dark:light;
    if(contrastRatio(base,target)<4.5)
        target=contrastRatio(base,Qt::black)>=contrastRatio(base,Qt::white)?QColor(Qt::black):QColor(Qt::white);
    if(preferred.isValid() && preferred.alpha()==255) {
        if(contrastRatio(base,preferred)>=4.5)return preferred;
    }
    return target;
}

QString Style::timerRadioStyle(int fontSize, const QColor& background,
                               const QColor& text, const QColor& accent)
{
    const QColor surface = background.isValid() ? background : QColor(Qt::white);
    const QColor ink = readableTextColor(surface, text);
    // 禁用态适度柔化，但始终保持至少 4.5:1 的可读对比度，避免与卡片背景融成一片
    QColor mutedInk = blendColor(surface, ink, 70);
    if (contrastRatio(surface, mutedInk) < 4.5) {
        mutedInk = ink;
    }
    const QString selected = accent.name();
    return QStringLiteral(
        "QRadioButton { spacing: 8px; font-size: %1px; color: %2; }"
        "QRadioButton::indicator { width: 18px; height: 18px; border-radius: 9px;"
        " border: 2px solid %2; background-color: transparent; }"
        "QRadioButton::indicator:checked { background-color: %3; border: 2px solid %3; }"
        "QRadioButton:disabled { color: %4; }"
        "QRadioButton::indicator:disabled { border: 2px solid %4; background-color: transparent; }"
        "QRadioButton::indicator:disabled:checked { background-color: %4; border: 2px solid %4; }")
        .arg(fontSize)
        .arg(ink.name(), selected, mutedInk.name());
}

Style::SelectionColors Style::selectionColors(bool focused) const
{
    const QColor ground = palette.value(ColorPalette::GroundBase, QColor(Qt::white));
    const QColor accent = getAccentColor();
    const bool light = isLightColor(ground);
    const QColor background = blendColor(ground, accent, focused ? 36 : 22);
    // 文字选区使用不透明底色，聊天背景图片不会影响可读性。
    const QColor text = isLightColor(background) ? QColor("#182125") : QColor("#F3F5F7");
    QColor overlay = accent;
    overlay.setAlpha(light ? 48 : 58);
    return {background, text, accent, overlay};
}

QColor Style::getButtonHighlight() const
{
    const QString hex = dictTheme.value(QStringLiteral("@btnHighlight"));
    if (hex.isEmpty()) {
        // 未构造 dictTheme 时使用 palette.ini 的 action 色
        return palette.value(ColorPalette::Action);
    }
    return QColor(hex);
}

bool Style::usesThemeColor() const
{
    return themeColorUsed;
}

QColor Style::getCurrentThemeColor() const
{
    // 默认/深色主题无主题主色，返回无效色，调用方保持各自现状
    return themeColorUsed ? currentThemeColor : QColor();
}

QColor Style::replyCardBackground(const QColor& bubbleBg)
{
    const bool darkTheme = !isLightColor(getColor(ColorPalette::GroundBase));
    if (!darkTheme) {
        // 用柔和浅灰混入少量气泡色，既保留主题色调，也让卡片和气泡分层。
        return QColor((bubbleBg.red() + 4 * 187) / 5,
                      (bubbleBg.green() + 4 * 193) / 5,
                      (bubbleBg.blue() + 4 * 201) / 5);
    }
    const QColor themeColor = getCurrentThemeColor();
    if (themeColor.isValid()) {
        // 彩色主题（薰衣草、玫瑰粉、奶茶棕等）：
        // 卡片 = 该主题气泡色的同色系、稍深一档 —— 保持色相与饱和度不变，
        // 亮度略降（约 8 成），形成"气泡亮、卡片深"的层次，绝不套用深色主题的暗蓝
        int th, ts, tl;
        bubbleBg.getHsl(&th, &ts, &tl);
        const int cardL = qBound(30, tl * 80 / 100, 235);
        return QColor::fromHsl(th < 0 ? 210 : th, ts, cardL, bubbleBg.alpha());
    }
    if (darkTheme) {
        // 深色主题：深蓝卡片
        return QColor("#0E1B4D");
    }
    // 默认主题：气泡底色压暗成深色同系
    int bh, bs, bl, ba;
    bubbleBg.getHsl(&bh, &bs, &bl, &ba);
    bs = qMin(255, bs + (255 - bs) * 0 / 100);
    bl = bl * 45 / 100;
    return QColor::fromHsl(bh < 0 ? 0 : bh, bs, qBound(20, bl, 200), ba);
}

// 【自定义修改】引用卡片背景是否"很浅"：感知亮度 > 0.68 才判为浅色卡片，
// 此时用深色文字；余下（包括中等深浅的彩色卡片）一律用白字
bool Style::isCardColorLight(const QColor& cardBg)
{
    const double luminance =
        (0.299 * cardBg.red() + 0.587 * cardBg.green() + 0.114 * cardBg.blue()) / 255.0;
    return luminance > 0.68;
}

QColor Style::replyCardAuthorColor(const QColor& cardBg, const QColor& senderColor)
{
    QColor authorColor = senderColor;
    // 卡片文字用深色仅在卡片确实很浅时（感知亮度 > 0.68），
    // 中等深浅的彩色卡片一律用浅色方向调整，保证白字可读
    if (isCardColorLight(cardBg)) {
        if (authorColor.lightnessF() > 0.65f) {
            authorColor = authorColor.darker(150);
        }
    } else if (authorColor.lightnessF() < 0.35f) {
        authorColor = authorColor.lighter(150);
    }
    return readableTextColor(cardBg, authorColor);
}

QColor Style::replyCardTextColor(const QColor& cardBg)
{
    // 卡片背景"很浅"才用深色文字（黑字），其余一律白字，
    // 彩色主题的深色卡片使用白色文字
    return readableTextColor(cardBg);
}

void Style::setBubbleColorOverride(const QColor& incoming, const QColor& outgoing)
{
    bubbleIncomingOverride = incoming;
    bubbleOutgoingOverride = outgoing;
}

void Style::setBubbleTextColorOverride(const QColor& incoming, const QColor& outgoing)
{
    bubbleIncomingTextOverride = incoming;
    bubbleOutgoingTextOverride = outgoing;
}

int Style::getUiScale()
{
    return uiScaleLevel;
}

qreal Style::uiScaleFactor()
{
    return effectiveUiScale;
}

qreal Style::requestedUiScaleFactor(int level)
{
    static const qreal factors[] = {0.85, 1.0, 1.15, 1.30, 1.50, 1.75, 2.0};
    return factors[qBound(0, level, MaximumUiScale)];
}

int Style::steppedUiScaleLevel(int level, int direction)
{
    if (level == AutomaticUiScale) {
        level = 0;
        for (int i = 1; i <= MaximumUiScale; ++i) {
            if (qAbs(requestedUiScaleFactor(i) - uiScaleFactor())
                < qAbs(requestedUiScaleFactor(level) - uiScaleFactor())) level = i;
        }
    }
    return qBound(0, level + (direction > 0 ? 1 : -1), MaximumUiScale);
}

qreal Style::fittedUiScaleFactor(int level, const QSize& available)
{
    if (level != AutomaticUiScale) return requestedUiScaleFactor(level);
    if (available.isEmpty()) return 1.0;
    // Qt 已完成系统 DPI 换算，这里只使用逻辑可用区，不能再乘屏幕像素比。
    const qreal room = qMin(qMax(1, available.width() - 32) / 1000.0,
                           qMax(1, available.height() - 64) / 720.0);
    const qreal requested = level == AutomaticUiScale
        ? qBound(0.85, qRound(qMin(available.width() / 1920.0,
                                  available.height() / 1080.0) * 4) / 4.0, requestedUiScaleFactor(MaximumUiScale))
        : requestedUiScaleFactor(level);
    return qMax(0.5, qMin(requested, room));
}

QSize Style::fittedWindowSize(const QSize& preferred, const QSize& available)
{
    if (available.isEmpty()) return preferred;
    // 给标题栏、桌面面板留出空间，尺寸计算保持逻辑像素。
    const QSize room(qMax(1, available.width() - 32), qMax(1, available.height() - 64));
    return preferred.boundedTo(room);
}

void Style::fitWindowToScreen(QWidget* window, const QSize& preferred, bool reposition)
{
    if (!window || window->isMaximized() || window->isFullScreen()) return;
    const auto* screen = window->screen() ? window->screen() : QGuiApplication::primaryScreen();
    window->resize(screen ? fittedWindowSize(preferred, screen->availableGeometry().size()) : preferred);
    if (reposition && screen) {
        const QRect available = screen->availableGeometry().adjusted(8, 8, -8, -8);
        const QSize frame = window->frameGeometry().size();
        const QPoint target(qBound(available.left(), window->x(),
                                   qMax(available.left(), available.right() - frame.width() + 1)),
                            qBound(available.top(), window->y(),
                                   qMax(available.top(), available.bottom() - frame.height() + 1)));
        if (window->pos() != target) window->move(target);
    }
}

namespace {
class CapsuleButtonStyler final : public QObject
{
public:
    CapsuleButtonStyler(Style& style, QPushButton* button, bool compact, bool accent)
        : QObject(button), theme(style), target(button), compact(compact), accent(accent)
    {
        button->setProperty("qtoxManagedGeometryStyle", true);
        if (button->property("qtoxCapsuleShapeInstalled").toBool()) button->clearMask();
        if (!button->property("qtoxCapsuleBaseMinWidth").isValid())
            button->setProperty("qtoxCapsuleBaseMinWidth", button->minimumWidth());
        button->setProperty("qtoxCapsuleHeight", compact ? 24 : kCapsuleButtonHeight);
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        button->setMinimumHeight(0);
        button->setMaximumHeight(QWIDGETSIZE_MAX);
        button->installEventFilter(this);
        connect(&theme, &Style::themeReload, this, [this] { apply(); });
        apply();
    }
    void configure(bool small, bool emphasized)
    {
        compact = small;
        accent = emphasized;
        target->setProperty("qtoxCapsuleHeight", compact ? 24 : kCapsuleButtonHeight);
        apply();
    }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show
            || event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
            || event->type() == QEvent::ActionAdded
            || event->type() == QEvent::ActionRemoved) {
            apply();
            // 样式刷新本身会触发字体及尺寸变化，期间重入被保护挡住后，
            // 必须在布局完成后补算一次，不能沿用隐藏期或旧高度的圆角。
            if (!pending) {
                pending = true;
                QTimer::singleShot(0, this, [this] { pending = false; apply(); });
            }
        }
        return QObject::eventFilter(watched, event);
    }
private:
    void apply()
    {
        if (!target || updating) return;
        const QScopedValueRollback<bool> guard(updating, true);
        const QColor ground = theme.getColor(Style::ColorPalette::GroundBase);
        const QColor overrideColor = target->property("qtoxCapsuleColor").value<QColor>();
        const QColor base = overrideColor.isValid() ? overrideColor
                            : accent ? theme.accentOrOriginal(Style::ColorPalette::TransferGood)
                                     : theme.controlThemeColors() ? theme.controlThemeColors()->input
                                                             : Style::themedInputBackground(ground);
        const QColor text = (accent || overrideColor.isValid()) ? (Style::isLightColor(base) ? QColor(Qt::black) : QColor(Qt::white))
                                   : theme.getColor(Style::ColorPalette::MainText);
        const bool defaultControl = theme.controlThemeColors() && !overrideColor.isValid();
        const auto& defaults = theme.controlThemeColors() ? *theme.controlThemeColors() : Style::defaultThemeColors();
        const qreal scale = Style::uiScaleFactor();
        target->setFixedHeight(qRound((compact ? 24 : kCapsuleButtonHeight) * scale));
        const int radius = qMax(0, qMin(target->width(), target->height())) / 2;
        QString qss = QStringLiteral(
            "QPushButton { background: %1; color: %2; border: none; border-radius: %3px;"
            " min-height: 0px; padding: %4px %5px; font-weight: %6; }"
            "QPushButton:hover { background: %7; }"
            "QPushButton:pressed { background: %8; }"
            "QPushButton:disabled { background: %9; color: %10; }")
            .arg(base.name(), text.name(), QString::number(radius),
                 QString::number(qRound((compact ? 2 : 4) * scale)),
                 QString::number(qRound((compact ? 8 : 12) * scale)),
                 accent ? QStringLiteral("bold") : QStringLiteral("normal"),
                 (defaultControl ? (accent ? defaults.accentHover : defaults.accentSoft) : base.darker(108)).name(),
                 (defaultControl ? (accent ? defaults.accentPressed : !theme.isDefaultTheme() ? defaults.accentSoft : defaults.outgoing) : base.darker(118)).name(),
                 Style::themedInputBackground(ground).name())
            .arg((defaultControl ? defaults.secondary : theme.getColor(Style::ColorPalette::MainText)).name());
        if (!overrideColor.isValid()) {
            target->setProperty("qtoxCapsuleAccent", accent);
            qss += theme.themeControlStyleSheet(QStringLiteral("button"));
        }
        const auto widthLabels = target->property("qtoxCapsuleWidthLabels").toStringList();
        if (!widthLabels.isEmpty()) {
            qss += QStringLiteral("QPushButton { font-size: %1px; }").arg(qRound((compact ? 12 : 13) * scale));
        }
        const int padding = qRound((compact ? 8 : 12) * scale);
        const int minimumWidth = capsuleMinimumWidth(target, padding, widthLabels);
        target->setProperty("qtoxCapsuleMinimumWidth", minimumWidth);
        qss += QStringLiteral("QPushButton { min-width: %1px; }")
                   .arg(minimumWidth - 2 * padding - capsuleMenuReserve(target));
        qss += capsuleMenuStyleSheet(target, padding, base);
        if (target->property("qtoxCapsuleOutline").toBool()) {
            const QColor outline = capsuleOutlineColor(theme, theme.getColor(Style::ColorPalette::CardBorder));
            const QColor active = capsuleOutlineColor(theme, theme.getColor(Style::ColorPalette::Action));
            qss += QStringLiteral(
                "QPushButton, QPushButton:enabled { border: %1px solid %2; }"
                "QPushButton:hover, QPushButton:focus, QPushButton:pressed { border-color: %3; }")
                .arg(qMax(1, qRound(scale))).arg(outline.name(), active.name());
        }
        if (!overrideColor.isValid()) qss = ThemeShimmer::gradientBackgrounds(qss);
        if (target->styleSheet() != qss) target->setStyleSheet(qss);
    }
    Style& theme;
    QPointer<QPushButton> target;
    bool compact;
    bool accent;
    bool updating = false;
    bool pending = false;
};

// 统一补齐普通按钮的胶囊轮廓，保留调用方配色、图标、宽度及勾选状态。
class CapsuleShape final : public QObject
{
public:
    CapsuleShape(Style& style, QAbstractButton* button) : QObject(button), target(button), theme(style)
    {
        fixedSize = button->minimumSize() == button->maximumSize();
        if (!button->property("qtoxCapsuleBaseMinWidth").isValid())
            button->setProperty("qtoxCapsuleBaseMinWidth", button->minimumWidth());
        if (!fixedSize && !button->text().isEmpty() && detectTitleControl(button) == TitleControl::None
            && qobject_cast<QPushButton*>(button))
            button->setProperty("qtoxCapsuleHeight", kCapsuleButtonHeight);
        button->installEventFilter(this);
        connect(&theme, &Style::themeReload, this, [this] { apply(); });
        apply();
    }
    void useTitleControlIcon(TitleControl control)
    {
        if (control == TitleControl::None || titleControl == control || !target) return;
        titleControl = control;
        target->setProperty("qtoxTitleControlButton", true);
        if (control == TitleControl::Close) {
            target->setProperty("qtoxPopupCloseButton", true);
        }
        target->setText(QString());
        target->setCursor(Qt::PointingHandCursor);
        target->setFocusPolicy(Qt::NoFocus);
        if (control == TitleControl::Close) {
            if (target->accessibleName().isEmpty()) target->setAccessibleName(tr("关闭"));
            if (target->toolTip().isEmpty()) target->setToolTip(tr("关闭"));
        }
        if (auto* button = qobject_cast<QPushButton*>(target)) button->setAutoDefault(false);
        apply();
    }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show
            || event->type() == QEvent::StyleChange || event->type() == QEvent::FontChange
            || event->type() == QEvent::ScreenChangeInternal || event->type() == QEvent::ActionAdded
            || event->type() == QEvent::ActionRemoved)
            apply();
        return QObject::eventFilter(watched, event);
    }
private:
    void apply()
    {
        if (!target || updating) return;
        const QScopedValueRollback<bool> guard(updating, true);
        if(target->property("qtoxManagedGeometryStyle").toBool()){
            if(target->property("qtoxRoundNativeHover").toBool()) {
                applyNativeClip();
                QString sheet = withoutCapsuleSuffix(target->styleSheet());
                const QString selector = (qobject_cast<QPushButton*>(target) ? QStringLiteral("QPushButton#")
                                                                             : QStringLiteral("QToolButton#"))
                    + target->objectName();
                const int radius = qMin(target->width(), target->height()) / 2;
                sheet += QStringLiteral("\n/* qtox-capsule */\n%1, %1:hover, %1:pressed, %1:checked, %1:focus { border-radius: %2px; }")
                             .arg(selector).arg(radius);
                if (sheet != target->styleSheet()) target->setStyleSheet(sheet);
            }
            return;
        }
        if (titleControl != TitleControl::None) {
            const QSize maximum = target->maximumSize();
            if (maximum.width() == maximum.height() && maximum.width() > 0
                && maximum.width() < QWIDGETSIZE_MAX)
                target->setFixedSize(maximum);
            if (!target->mask().isEmpty()) target->clearMask();
            applyTitleControlIcon();
            return;
        }
        if (!fixedSize && !target->text().isEmpty() && !isCloseGlyph(target) && qobject_cast<QPushButton*>(target))
            target->setFixedHeight(qRound(kCapsuleButtonHeight * Style::uiScaleFactor()));
        applyNativeClip();
        QString sheet = withoutCapsuleSuffix(target->styleSheet());
        const auto* push = qobject_cast<QPushButton*>(target);
        const bool actionSurface = (theme.isDarkTheme() || (nightReferencePalette(theme.controlThemeColors()))) && push && !push->isFlat()
            && !push->isCheckable() && push->text().size() > 1
            && push->objectName() != QStringLiteral("tabLogin")
            && push->objectName() != QStringLiteral("tabRegister");
        QString surface;
        if (actionSurface && !sheet.contains(QStringLiteral("/* qtox-action-surface */"))) {
            const QString selector = QStringLiteral("QPushButton")
                + (push->objectName().isEmpty() ? QString() : QLatin1Char('#') + push->objectName());
            surface = theme.actionSurfaceStyleSheet(selector);
        }

        if (push && !push->isFlat() && !push->isCheckable()
            && !target->property("qtoxCapsuleColor").value<QColor>().isValid())
            sheet = ThemeShimmer::gradientBackgrounds(sheet);

        const int radius = qMax(0, qMin(target->width(), target->height()) / 2);
        sheet += QStringLiteral("\n/* qtox-capsule */\n") + surface;
        sheet += QStringLiteral("%1, %1:hover, %1:pressed, %1:focus, %1:checked, %1:disabled { border-style: solid; border-radius: %2px; }")
                     .arg(qobject_cast<QPushButton*>(target) ? QStringLiteral("QPushButton")
                                                           : QStringLiteral("QToolButton"))
                     .arg(radius);
        if (!fixedSize && !target->text().isEmpty() && !isCloseGlyph(target) && qobject_cast<QPushButton*>(target)) {
            const int padding = qRound(12 * Style::uiScaleFactor());
            const int minimumWidth = capsuleMinimumWidth(target, padding);
            target->setProperty("qtoxCapsuleMinimumWidth", minimumWidth);
            sheet += QStringLiteral("QPushButton { min-height: 0px; min-width: %1px; padding: 0px %2px; }")
                         .arg(minimumWidth - 2 * padding - capsuleMenuReserve(target)).arg(padding);
            sheet += capsuleMenuStyleSheet(target, padding, theme.getColor(Style::ColorPalette::GroundBase));
        }
        if (sheet != target->styleSheet()) target->setStyleSheet(sheet);
        if (!fixedSize && !target->text().isEmpty() && !isCloseGlyph(target) && qobject_cast<QPushButton*>(target))
            target->setFixedHeight(qRound(kCapsuleButtonHeight * Style::uiScaleFactor()));
    }
    void applyNativeClip()
    {
        if (!target->property("qtoxRoundNativeHover").toBool()) {
            if (!target->mask().isEmpty()) target->clearMask();
            return;
        }
        // 放宽一像素，保留样式表抗锯齿边缘，只剪去原生背景多画出的方角。
        QPainterPath outline;
        const qreal radius=qMin(target->width(),target->height())/2.0+1;
        outline.addRoundedRect(QRectF(target->rect()).adjusted(-1,-1,1,1),radius,radius);
        const QRegion clip(outline.toFillPolygon().toPolygon());
        if(target->mask()!=clip)target->setMask(clip);
    }
    void applyTitleControlIcon()
    {
        const QSize buttonSize = target->size();
        const QColor foreground = theme.getColor(Style::ColorPalette::MainText);
        const QColor background = Style::themedInputBackground(theme.getColor(Style::ColorPalette::GroundBase));
        const QColor neutralHover = Style::isLightColor(background) ? background.darker(108) : background.lighter(120);
        const QColor hover = (titleControl == TitleControl::Close && theme.isDefaultTheme())
            ? theme.getColor(Style::ColorPalette::TransferBad)
            : neutralHover;
        const int side = qMax(8, qRound(qMin(target->width(), target->height()) * .55));
        const qreal dpr = target->devicePixelRatioF();
        QPixmap pixmap(qRound(side * dpr), qRound(side * dpr));
        pixmap.setDevicePixelRatio(dpr);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(foreground, qMax(1.6, side * .11), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const qreal inset = qMax(2.0, side * .18);
        if (titleControl == TitleControl::Close) {
            painter.drawLine(QPointF(inset, inset), QPointF(side - inset, side - inset));
            painter.drawLine(QPointF(side - inset, inset), QPointF(inset, side - inset));
        } else if (titleControl == TitleControl::Minimize) {
            const qreal midY = side * 0.5;
            painter.drawLine(QPointF(inset, midY), QPointF(side - inset, midY));
        } else if (titleControl == TitleControl::Maximize) {
            painter.drawRect(QRectF(inset, inset, side - 2.0 * inset, side - 2.0 * inset));
        }
        painter.end();
        QIcon icon;
        for (auto mode : {QIcon::Normal, QIcon::Active, QIcon::Disabled, QIcon::Selected})
            icon.addPixmap(pixmap, mode);
        if (titleControl == TitleControl::Close && theme.isDefaultTheme()) {
            QPixmap active = pixmap;
            QPainter activePainter(&active);
            activePainter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            activePainter.fillRect(active.rect(), Qt::white);
            activePainter.end();
            icon.addPixmap(active, QIcon::Active);
        }
        target->setIcon(icon);
        target->setIconSize(QSize(side, side));
        const QString sheet = QStringLiteral(
            "\n/* qtox-capsule */\nQPushButton, QToolButton {"
            " background: %3; background-image: none; border: none;"
            " color: %1; padding: 0px; margin: 0px; min-width: 0px; min-height: 0px;"
            " border-radius: %2px; }"
            "QPushButton:hover, QToolButton:hover, QPushButton:pressed, QToolButton:pressed { background: %4; }")
            .arg(foreground.name()).arg(qMin(target->width(), target->height()) / 2)
            .arg(background.name(), hover.name());
        if (target->styleSheet() != sheet) target->setStyleSheet(sheet);
        // Qt 样式表的 min-height 会重置固定尺寸约束，清理留白后恢复实际按钮尺寸。
        target->setFixedSize(buttonSize);
    }
    QPointer<QAbstractButton> target;
    Style& theme;
    TitleControl titleControl = TitleControl::None;
    bool fixedSize = false;
    bool updating = false;
};

class CircularIconButtonStyler final : public QObject
{
public:
    CircularIconButtonStyler(Style& style, QAbstractButton* button)
        : QObject(button), target(button), theme(style)
    {
        button->setProperty("qtoxManagedGeometryStyle", true);
        button->setProperty("qtoxRoundNativeHover", false);
        if (!button->mask().isEmpty()) button->clearMask();
        button->installEventFilter(this);
        connect(&theme, &Style::themeReload, this, [this] { apply(); });
        apply();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == target && (event->type() == QEvent::Resize || event->type() == QEvent::Show
                                  || event->type() == QEvent::StyleChange || event->type() == QEvent::FontChange)) {
            apply();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    void apply()
    {
        if (!target || updating) return;
        const QScopedValueRollback<bool> guard(updating, true);
        if (!target->mask().isEmpty()) target->clearMask();
        const QColor ground = theme.getColor(Style::ColorPalette::GroundBase);
        const QColor base = Style::themedInputBackground(ground);
        const QColor text = theme.getColor(Style::ColorPalette::MainText);
        const QColor hover = theme.accentOrOriginal(Style::ColorPalette::TransferGood);
        const int requestedSide = target->property("qtoxCircularIconSide").toInt();
        const int side = qMax(1, requestedSide > 0 ? requestedSide
                                                     : qMax(target->width(), target->height()));
        const int radius = side / 2;
        const QString selector = qobject_cast<QPushButton*>(target) ? QStringLiteral("QPushButton")
                                                                      : QStringLiteral("QToolButton");
        const QString qss = QStringLiteral(
            "%1, %1:hover, %1:pressed, %1:focus, %1:checked { background: %2; color: %3;"
            " border: 2px solid %4; border-radius: %5px; padding: 0px; margin: 0px;"
            " min-width: %8px; max-width: %8px; min-height: %8px; max-height: %8px; }"
            "%1:hover, %1:focus { background: %6; border-color: %6; }"
            "%1:pressed { background: %7; border-color: %7; }")
            .arg(selector, base.name(), text.name(), theme.getColor(Style::ColorPalette::CardBorder).name(),
                 QString::number(radius), hover.name(), hover.darker(112).name(), QString::number(side));
        if (target->styleSheet() != qss) target->setStyleSheet(qss);
    }

    QPointer<QAbstractButton> target;
    Style& theme;
    bool updating = false;
};

void ensureCapsuleShape(QWidget* widget, Style& style)
{
    auto* button = qobject_cast<QAbstractButton*>(widget);
    if (!button || (!qobject_cast<QPushButton*>(button) && !qobject_cast<QToolButton*>(button))
        || (button->property("qtoxManagedGeometryStyle").toBool() && !button->property("qtoxRoundNativeHover").toBool())) return;
    const TitleControl control = PopupWindowShape::accepts(button->window())
        ? detectTitleControl(button) : TitleControl::None;
    if (button->property("qtoxCapsuleShapeInstalled").toBool()) {
        auto* component = dynamic_cast<CapsuleShape*>(button->property("qtoxCapsuleShape").value<QObject*>());
        if (component && control != TitleControl::None) component->useTitleControlIcon(control);
        return;
    }
    button->setProperty("qtoxCapsuleShapeInstalled", true);
    auto* component = new CapsuleShape(style, button);
    button->setProperty("qtoxCapsuleShape", QVariant::fromValue<QObject*>(component));
    if (control != TitleControl::None) component->useTitleControlIcon(control);
}
} // namespace

void Style::ensureButtonShape(QAbstractButton* button) { ensureCapsuleShape(button,*this); }

void Style::applyCapsuleHover(QAbstractButton* button)
{
    if (!button) return;
    button->setProperty("qtoxManagedGeometryStyle", true);
    button->setProperty("qtoxRoundNativeHover", true);
    ensureButtonShape(button);
}

void Style::applyCapsuleButton(QPushButton* button, bool compact, bool accent)
{
    if (!button) return;
    auto* existing = dynamic_cast<CapsuleButtonStyler*>(
        button->property("qtoxCapsuleStyler").value<QObject*>());
    if (existing) {
        existing->configure(compact, accent);
        return;
    }
    auto* styler = new CapsuleButtonStyler(*this, button, compact, accent);
    button->setProperty("qtoxCapsuleStyler", QVariant::fromValue<QObject*>(styler));
}

void Style::applyCircularIconButton(QAbstractButton* button)
{
    if (!button) return;
    if (button->property("qtoxCircularIconStyler").isValid()) return;
    auto* styler = new CircularIconButtonStyler(*this, button);
    button->setProperty("qtoxCircularIconStyler", QVariant::fromValue<QObject*>(styler));
}

void Style::applyInvitationBannerStyle(QPushButton* button)
{
    if (!button) return;
    // 固定红色提示不参与主题渐变或通用胶囊按钮重绘。
    button->setProperty("qtoxManagedGeometryStyle", true);
    button->setProperty("qtoxSingleOutlinePaint", true);
    button->setStyleSheet(QStringLiteral("QPushButton { background: #c93442; color: white; border: none; border-radius: 8px; padding: 6px; } QPushButton:hover { background: #d63846; color: white; }"));
}

void Style::applyContactSearchStyle(QLineEdit* search, QToolButton* filter)
{
    if (!search || !filter) return;
    // 高度由此组件按当前缩放管理，不能再被通用控件尺寸规则覆盖。
    search->setProperty("qtoxManagedGeometryStyle", true);
    filter->setProperty("qtoxManagedGeometryStyle", true);
    // 此按钮由专用样式绘制圆角，移除通用按钮遗留的原生裁切区域。
    // 旧区域可能按缩放前尺寸生成，保留后会裁掉按钮的下部或右侧。
    if (!filter->mask().isEmpty()) filter->clearMask();
    const qreal scale = uiScaleFactor();
    const int height = qRound(26 * scale);
    const QColor ground = isDefaultTheme() ? defaultThemeColors().input : getColor(ColorPalette::ThemeDark);
    const QColor background = getColor(ColorPalette::ThemeMedium);
    const QString text = isDefaultTheme() ? defaultThemeColors().text.name()
        : isLightColor(ground) ? QStringLiteral("#303030") : QStringLiteral("#eeeeee");
    const QColor border = isDefaultTheme() ? defaultThemeColors().border
        : usesThemeColor() ? getColor(ColorPalette::CardBorder) : themedBorder(ground);
    search->setFixedHeight(height);
    filter->setFixedHeight(height);
    const QString common = QStringLiteral(
        "background: %1; color: %2; border: 1px solid %3; border-radius: %4px;"
        "padding: 0 %5px; font-size: %6px;")
        .arg(background.name(), text, isDarkTheme() ? darkOutlineBrush(true) : border.name(), QString::number(height / 2),
             QString::number(qRound(10 * scale)), QString::number(qRound(12 * scale)));
    search->setStyleSheet(QStringLiteral("QLineEdit { %1 } QLineEdit:focus { border-color: %2; }")
        .arg(common, getButtonHighlight().name()));
    filter->setStyleSheet(QStringLiteral(
        "QToolButton { %1 } QToolButton:hover { border-color: %2; }"
        "QToolButton::menu-indicator { image: none; width: 0; }").arg(common, getButtonHighlight().name()));
}

namespace {
// 可见页面立即刷新，隐藏页面只记一次脏标记，显示前统一补齐。
class DeferredThemeUpdate final : public QObject
{
public:
    DeferredThemeUpdate(Style& style, QWidget* widget, std::function<void()> callback)
        : QObject(widget), target(widget), refresh(std::move(callback))
    {
        widget->installEventFilter(this);
        connect(&style, &Style::themeReload, this, [this] {
            if (target && target->isVisible()) {
                pending = false;
                refresh();
            } else {
                pending = true;
            }
        });
    }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Show && pending) {
            pending = false;
            refresh();
        }
        return QObject::eventFilter(watched, event);
    }
private:
    QPointer<QWidget> target;
    std::function<void()> refresh;
    bool pending = false;
};
} // namespace

void Style::connectThemeReload(QWidget* widget, std::function<void()> refresh)
{
    if (widget) new DeferredThemeUpdate(*this, widget, std::move(refresh));
}

void Style::rebuildWidgetContents(QWidget* page, const std::function<void()>& rebuild)
{
    if (!page || !rebuild) return;
    QtoxDiagnosticScope diagnostic("重建页面内容并保留显示状态", -1, page);
    const QPointer<QWidget> alive(page);
    const bool updatesEnabled = page->updatesEnabled();
    page->setUpdatesEnabled(false);
    if (QLayout* oldLayout = page->layout()) {
        while (auto* item = oldLayout->takeAt(0)) {
            if (auto* widget = item->widget()) {
                widget->hide();
                widget->setParent(nullptr);
                widget->deleteLater();
            }
            delete item;
        }
        delete oldLayout;
    }
    // 只处理剩余的直接子控件，父控件统一管理自己的子树，避免重复释放。
    const auto children = page->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);
    for (auto* widget : children) {
        widget->hide();
        widget->setParent(nullptr);
        widget->deleteLater();
    }
    diagnostic.stage("旧内容已移除，构建新内容");
    rebuild();
    if (!alive) return;
    diagnostic.stage("新内容已构建，刷新布局");
    if (page->layout()) page->layout()->activate();
    page->updateGeometry();
    page->setUpdatesEnabled(updatesEnabled);
    if (updatesEnabled) page->update();
}

void Style::refreshUiScale()
{
    const QWidget* active = QApplication::activeWindow();
    const auto* screen = active && active->screen() ? active->screen() : QGuiApplication::primaryScreen();
    const qreal factor = fittedUiScaleFactor(uiScaleLevel,
        screen ? screen->availableGeometry().size() : QSize());
    if (qFuzzyCompare(factor, effectiveUiScale)) return;
    effectiveUiScale = factor;
    stylesheetsCache.clear();
    dictFont.clear();
    scheduleThemeReload();
}

void Style::setUiScale(int level)
{
    level = qBound(AutomaticUiScale, level, MaximumUiScale);
    const bool changed = level != uiScaleLevel;
    uiScaleLevel = level;
    refreshUiScale();
    if (changed) {
        stylesheetsCache.clear();
        dictFont.clear();
        scheduleThemeReload();
    }
}

QString Style::scaleStyleSheet(const QString& source, qreal factor)
{
    // 只匹配样式声明中的尺寸，不能改写 URL 中带 px/pt 的资源文件名。
    static const QRegularExpression declaration(QStringLiteral(R"(([-a-zA-Z]+\s*:\s*)([^;{}]+))"));
    static const QRegularExpression dimension(QStringLiteral(R"((?<![\w.%])(-?\d+(?:\.\d+)?)(px|pt)\b)"));
    QString result;
    qsizetype offset = 0;
    auto properties = declaration.globalMatch(source);
    while (properties.hasNext()) {
        const auto property = properties.next();


        result += source.mid(offset, property.capturedStart() - offset);
        result += property.captured(1);
        const QString value = property.captured(2);
        if (value.contains(QStringLiteral("url("))) {
            result += value;
        } else {
            qsizetype last = 0;
            auto sizes = dimension.globalMatch(value);
            while (sizes.hasNext()) {
                const auto size = sizes.next();
                result += value.mid(last, size.capturedStart() - last);
                const qreal scaledDimension = size.captured(1).toDouble() * factor;
                // 像素尺寸与 C++ 布局采用相同取整规则，避免小数尺寸造成约束不一致。
                if (size.captured(2) == QStringLiteral("px"))
                    result += QString::number(qRound(scaledDimension)) + size.captured(2);
                else if (qFuzzyCompare(factor, 1.0))
                    result += size.captured(0);
                else
                    result += QString::number(scaledDimension, 'f', 2) + size.captured(2);
                last = size.capturedEnd();
            }
            result += value.mid(last);
        }
        offset = property.capturedEnd();
    }
    return result + source.mid(offset);
}

void Style::setScaledFont(QWidget* widget, const QFont& font)
{
    if (!widget) return;
    widget->setProperty("qtoxManagedTypography", true);
    widget->setFont(font);
}

void Style::setPageHeadingFont(QWidget* heading)
{
    if (!heading) return;
    // 字号已按当前倍率计算，避免通用树缩放再次放大样式表。
    heading->setProperty("qtoxManagedGeometryStyle", true);
    const QFont font = getFont(Font::MediumBold);
    setScaledFont(heading, font);
    const QString selector = qobject_cast<QLabel*>(heading) ? QStringLiteral("QLabel")
        : QStringLiteral("QGroupBox::title");
    heading->setStyleSheet(QStringLiteral("%1 { font-size: %2px; font-weight: bold; }")
                               .arg(selector).arg(font.pixelSize()));
}

namespace {
void scaleWidgetFonts(QWidget* root)
{
    const qreal factor = Style::uiScaleFactor();
    auto widgets = root->findChildren<QWidget*>();
    widgets.prepend(root);
    for (auto* widget : widgets) {
        if (widget->window() != root->window()) continue;
        if (qobject_cast<QAbstractSpinBox*>(widget->parentWidget())
            || qobject_cast<QComboBox*>(widget->parentWidget())) continue;
        if (widget == root) {
            widget->setFont(Style::getFont(Style::Font::Medium));
            continue;
        }
        if (widget->property("qtoxManagedTypography").toBool()) continue;
        // 按钮/开关等控件可能使用系统的类别默认字体，而非父级已缩放字体。
        // 没有显式字号时始终继承父级，避免漏缩放，也避免下一次把继承值再乘倍率。
        if (!widget->testAttribute(Qt::WA_SetFont) || widget->property("qtoxInheritedUiFont").toBool()) {
            widget->setProperty("qtoxInheritedUiFont", true);
            if (widget->parentWidget()) widget->setFont(widget->parentWidget()->font());
            continue;
        }
        const QFont current = widget->font();
        const auto applied = widget->property("qtoxAppliedUiFont");
        if (!widget->property("qtoxBaseUiFont").isValid()
            || (applied.isValid() && current != applied.value<QFont>())) {
            widget->setProperty("qtoxBaseUiFont", current);
        }
        QFont font = widget->property("qtoxBaseUiFont").value<QFont>();
        if (font.pixelSize() > 0) font.setPixelSize(qMax(1, qRound(font.pixelSize() * factor)));
        else if (font.pointSizeF() > 0) font.setPointSizeF(font.pointSizeF() * factor);
        if (widget->font() != font) widget->setFont(font);
        widget->setProperty("qtoxAppliedUiFont", widget->font());
    }
}
}

void Style::scaleUiTree(QWidget* root)
{
    if (!root) return;
    const qreal factor = uiScaleFactor();
    auto widgets = root->findChildren<QWidget*>();
    widgets.prepend(root);
    // 必须先采集整棵树，再修改任何父级样式。否则子控件会先继承已缩放的
    // min-height，再被当作原始尺寸乘一次，出现按钮/输入框二次放大。
    for (auto* widget : widgets) {
        if (widget->window() != root->window()) continue;
        widget->ensurePolished();
        if (!widget->property("qtoxScaleBaseMin").isValid()) {
            widget->setProperty("qtoxScaleBaseMin", widget->minimumSize());
            widget->setProperty("qtoxScaleBaseMax", widget->maximumSize());
        }
        const QString current = withoutCapsuleSuffix(widget->styleSheet());
        if (!widget->property("qtoxScaleBaseQss").isValid()
            || current != widget->property("qtoxScaleAppliedQss").toString()) {
            widget->setProperty("qtoxScaleBaseQss", current);
        }
        if (auto* button = qobject_cast<QAbstractButton*>(widget);
            button && !button->property("qtoxScaleBaseIcon").isValid()) {
            button->setProperty("qtoxScaleBaseIcon", button->iconSize());
        }
    }
    root->setFont(getFont(Font::Medium));
    for (auto* widget : widgets) {
        if (widget->window() != root->window()) continue;
        // 保存未缩放值，主题刷新、成员刷新时不会反复乘倍数。
        auto scaledSize = [factor](QSize size) {
            return QSize(size.width() >= QWIDGETSIZE_MAX ? QWIDGETSIZE_MAX : qRound(size.width() * factor),
                         size.height() >= QWIDGETSIZE_MAX ? QWIDGETSIZE_MAX : qRound(size.height() * factor));
        };
        const QString current = withoutCapsuleSuffix(widget->styleSheet());
        const QString baseQss = widget->property("qtoxScaleBaseQss").toString();
        const QString scaled = baseQss.contains(QStringLiteral("/* qtox-scaled-theme */"))
            ? baseQss : scaleStyleSheet(baseQss, factor);
        if (!widget->property("qtoxManagedGeometryStyle").toBool()) {
            if (current != scaled) widget->setStyleSheet(scaled);
            widget->setProperty("qtoxScaleAppliedQss", scaled);
        }
        // 详情页本身由宿主布局决定大小，不给页面根设置固定尺寸。
        if (widget != root && widget->property("qtoxScaleManagedFixedSize").toBool()) {
            const QSize size = scaledSize(widget->property("qtoxScaleBaseMin").toSize());
            if (widget->property("qtoxCircularIconSide").isValid())
                widget->setProperty("qtoxCircularIconSide", size.width());
            widget->setFixedSize(size);
        } else if (widget != root && !widget->property("qtoxManagedGeometryStyle").toBool()
            && !qobject_cast<QLineEdit*>(widget) && !qobject_cast<QComboBox*>(widget)
            && !qobject_cast<QAbstractSpinBox*>(widget)
            && !qobject_cast<QAbstractSpinBox*>(widget->parentWidget())
            && !qobject_cast<QComboBox*>(widget->parentWidget())
            && !widget->property("qtoxCapsuleWidthLabels").isValid()) {
            const QSize baseMinimum = widget->property("qtoxScaleBaseMin").toSize();
            const QSize baseMaximum = widget->property("qtoxScaleBaseMax").toSize();
            if (widget->property("qtoxCapsuleHeight").isValid()) {
                QSize minimum = scaledSize(baseMinimum);
                QSize maximum = scaledSize(baseMaximum);
                const int height = qRound(widget->property("qtoxCapsuleHeight").toInt() * factor);
                minimum.setHeight(height);
                maximum.setHeight(height);
                minimum.setWidth(qMax(qRound(widget->property("qtoxCapsuleBaseMinWidth").toInt() * factor),
                                      widget->property("qtoxCapsuleMinimumWidth").toInt()));
                maximum.setWidth(qMax(maximum.width(), minimum.width()));
                widget->setMaximumSize(maximum);
                widget->setMinimumSize(minimum);
            } else if (baseMinimum == baseMaximum) {
                // 固定尺寸一次性更新，避免头像先改宽、后改高时使用中间画布。
                widget->setFixedSize(scaledSize(baseMinimum));
            } else {
                widget->setMaximumSize(scaledSize(baseMaximum));
                widget->setMinimumSize(scaledSize(baseMinimum));
            }
        }
        if (auto* button = qobject_cast<QAbstractButton*>(widget);
            button && !button->property("qtoxPopupCloseButton").toBool()
            && !button->property("qtoxTitleControlButton").toBool()) {
            if (!button->property("qtoxScaleBaseIcon").isValid())
                button->setProperty("qtoxScaleBaseIcon", button->iconSize());
            button->setIconSize(scaledSize(button->property("qtoxScaleBaseIcon").toSize()));
        }
    }
    for (auto* layout : root->findChildren<QLayout*>()) {
        if (!layout->property("qtoxScaleBaseMargins").isValid()) {
            const auto margins = layout->contentsMargins();
            layout->setProperty("qtoxScaleBaseMargins", QVariantList{margins.left(), margins.top(), margins.right(), margins.bottom()});
            layout->setProperty("qtoxScaleBaseSpacing", layout->spacing());
        }
        const auto margins = layout->property("qtoxScaleBaseMargins").toList();
        layout->setContentsMargins(qRound(margins[0].toInt() * factor), qRound(margins[1].toInt() * factor),
                                   qRound(margins[2].toInt() * factor), qRound(margins[3].toInt() * factor));
        const int spacing = layout->property("qtoxScaleBaseSpacing").toInt();
        if (spacing >= 0) layout->setSpacing(qRound(spacing * factor));
    }
    ensureReadableControls(root);
}

void Style::ensureReadableControls(QWidget* root)
{
    if (!root) return;
    scaleWidgetFonts(root);
    for (auto* form : root->findChildren<QFormLayout*>()) {
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    }
    for (auto* scroll : root->findChildren<QScrollArea*>()) {
        if (!scroll->property("qtoxFixedScrollPolicies").toBool())
            scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    }
    for (auto* widget : root->findChildren<QWidget*>()) {
        if (widget->property("qtoxManagedGeometryStyle").toBool()
            || widget->property("qtoxCapsuleShapeInstalled").toBool()) continue;
        // 组合框和数值框内部的编辑器由 Qt 排版，单独设置高度会顶歪文字。
        if (qobject_cast<QComboBox*>(widget->parentWidget())
            || qobject_cast<QAbstractSpinBox*>(widget->parentWidget())) continue;
        const auto* button = qobject_cast<QPushButton*>(widget);
        auto* iconButton = qobject_cast<QAbstractButton*>(widget);
        const bool iconOnly = iconButton && !iconButton->icon().isNull() && iconButton->text().isEmpty();
        const bool input = qobject_cast<QLineEdit*>(widget) || qobject_cast<QComboBox*>(widget)
                        || qobject_cast<QAbstractSpinBox*>(widget);
        if (!input && !iconOnly && (!button || button->isCheckable() || button->text().isEmpty())) continue;
        widget->ensurePolished();
        if (iconOnly) {
            if (!widget->property("qtoxReadableBaseIcon").isValid())
                widget->setProperty("qtoxReadableBaseIcon", iconButton->iconSize());
            const QSize base = widget->property("qtoxScaleBaseIcon").isValid()
                ? widget->property("qtoxScaleBaseIcon").toSize()
                : widget->property("qtoxReadableBaseIcon").toSize();
            iconButton->setIconSize(QSize(qRound(base.width() * uiScaleFactor()),
                                         qRound(base.height() * uiScaleFactor())));
            const int width = iconButton->iconSize().width() + qRound(8 * uiScaleFactor());
            if (!widget->property("qtoxReadableMinWidth").isValid()) {
                widget->setProperty("qtoxReadableMinWidth", widget->minimumWidth());
                widget->setProperty("qtoxReadableMaxWidth", widget->maximumWidth());
            }
            const bool scaled = widget->property("qtoxScaleBaseMin").isValid();
            const int minimum = scaled
                ? qRound(widget->property("qtoxScaleBaseMin").toSize().width() * uiScaleFactor())
                : widget->property("qtoxReadableMinWidth").toInt();
            const int maximum = scaled ? widget->maximumWidth()
                : widget->property("qtoxReadableMaxWidth").toInt();
            widget->setMaximumWidth(maximum < width ? QWIDGETSIZE_MAX : maximum);
            widget->setMinimumWidth(qMax(minimum, width));
        }
        const int needed = (iconOnly ? iconButton->iconSize().height() : QFontMetrics(widget->font()).height())
                         + qRound(8 * uiScaleFactor());
        if (!widget->property("qtoxReadableMinHeight").isValid()) {
            widget->setProperty("qtoxReadableMinHeight", widget->minimumHeight());
            widget->setProperty("qtoxReadableMaxHeight", widget->maximumHeight());
        }
        const bool scaledTree = widget->property("qtoxScaleBaseMin").isValid();
        const int baseMin = scaledTree
            ? qRound(widget->property("qtoxScaleBaseMin").toSize().height() * uiScaleFactor())
            : widget->property("qtoxReadableMinHeight").toInt();
        const int baseMax = scaledTree ? widget->maximumHeight()
            : widget->property("qtoxReadableMaxHeight").toInt();
        widget->setMaximumHeight(baseMax < needed ? QWIDGETSIZE_MAX : baseMax);
        widget->setMinimumHeight(qMax(baseMin, needed));
    }
}

/**
 * @brief 把同一轮事件循环内的多次换色/缩放请求合并成一次 themeReload
 *
 * 之前每次请求都立即 emit，所有窗口/页面各自重建样式（每次全量重建代价很大），
 * 拖动缩放滑杆时连续几步就是几次全量重建 → 界面明显卡顿。
 * 现在排到下一轮事件循环执行：既保持"当次操作立刻可见"，又天然合并了同批次请求。
 */
void Style::scheduleThemeReload()
{
    if (themeReloadTimer_ != nullptr) {
        return;  // 本轮已有一次待执行的重建，直接复用
    }
    themeReloadTimer_ = new QTimer(this);
    themeReloadTimer_->setSingleShot(true);
    themeReloadTimer_->setInterval(0);
    connect(themeReloadTimer_, &QTimer::timeout, this, [this]() {
        QTimer* done = themeReloadTimer_;
        themeReloadTimer_ = nullptr;
        done->deleteLater();
        // 缩放同样会改变菜单尺寸；复用的菜单下次显示时必须刷新。
        ++g_menuThemeGeneration;
        QElapsedTimer elapsed;
        elapsed.start();
        ThemeShimmer::refresh(*this);
        emit themeReload();
        GlassMaterial::refresh(*this);
        // 页面回调完成后统一开关配色，隐藏页与新建控件也不能沿用旧主题强调色。
        QList<QPointer<ToggleSwitch>> toggles;
        for (auto* widget : QApplication::allWidgets())
            if (auto* toggle = qobject_cast<ToggleSwitch*>(widget)) toggles.append(toggle);
        for (const auto& toggle : toggles) if (toggle) applyToggleColors(toggle);

        // 复用菜单也在下次弹出前完成字号和行高更新，避免 Show 才改样式导致旧几何残留。
        QList<QPointer<QMenu>> menus;
        for (auto* widget : QApplication::allWidgets())
            if (auto* menu=qobject_cast<QMenu*>(widget)) menus.append(menu);
        for (const auto& menu : menus) {
            if (!menu) continue;
            const auto applied=menu->property(kMenuThemeGenerationProperty);
            if (!applied.isValid() || applied.toULongLong()!=g_menuThemeGeneration)
                applyThemeToMenu(menu);
        }
        qtoxDiagnosticEvent(QStringLiteral("界面刷新"), QStringLiteral("主题与缩放"),
            QStringLiteral("比例=%1，刷新耗时=%2毫秒").arg(uiScaleFactor()).arg(elapsed.elapsed()),
            2000);
    });
    themeReloadTimer_->start();
}

QFont Style::getFont(Font font)
{
    // fonts as defined in
    // https://github.com/ItsDuke/Tox-UI/blob/master/UI%20GUIDELINES.md

    static const int defSize = QFontInfo(QFont()).pixelSize();
    static qreal lastScale = -1;
    static std::map<Font, QFont> fonts;

    if (!qFuzzyCompare(uiScaleFactor(), lastScale)) {
        const int scaledSize = qRound(defSize * uiScaleFactor());
        fonts = {
            {Font::ExtraBig, appFont(scaledSize + 3, QFont::Bold)},
            {Font::Big, appFont(scaledSize + 1, QFont::Normal)},
            {Font::BigBold, appFont(scaledSize + 1, QFont::Bold)},
            {Font::Medium, appFont(scaledSize, QFont::Normal)},
            {Font::MediumBold, appFont(scaledSize, QFont::Bold)},
            {Font::Small, appFont(scaledSize - 1, QFont::Normal)},
            {Font::SmallLight, appFont(scaledSize - 1, QFont::Light)},
        };
        lastScale = uiScaleFactor();
    }

    return fonts.at(font);
}

QString Style::resolve(const QString& filename, int themeColor, const QFont& baseFont)
{
    const QString themePath = getThemeFolder(themeColor);
    QString fullPath = themePath + filename;
    QString qss;

    QFile file{fullPath};
    if (file.open(QFile::ReadOnly | QFile::Text)) {
        qss = QString::fromUtf8(file.readAll());
    } else {
        qWarning() << "Failed to open file:" << fullPath;

        fullPath = getThemePath(themeColor);
        QFile defaultFile{fullPath};

        if (defaultFile.open(QFile::ReadOnly | QFile::Text)) {
            qss = QString::fromUtf8(defaultFile.readAll());
        } else {
            qWarning() << "Failed to open default file:" << fullPath;
            return {};
        }
    }

    if (palette.isEmpty()) {
        initPalette(themeColor);
    }

    if (dictTheme.isEmpty()) {
        dictTheme["@themeDark"] = getColor(ColorPalette::ThemeDark).name();
        dictTheme["@themeMediumDark"] = getColor(ColorPalette::ThemeMediumDark).name();
        dictTheme["@themeMedium"] = getColor(ColorPalette::ThemeMedium).name();
        dictTheme["@themeMediumLight"] = getColor(ColorPalette::ThemeMedium).lighter(110).name();
        dictTheme["@themeLight"] = getColor(ColorPalette::ThemeLight).name();
        dictTheme["@groundBase"] = getColor(ColorPalette::GroundBase).name();
        dictTheme["@groundExtra"] = getColor(ColorPalette::GroundExtra).name();
        dictTheme["@btnHighlight"] = getColor(ColorPalette::Action).name();
        {
            const QColor accent = getColor(ColorPalette::Action);
            dictTheme["@btnHighlightSoft"] = QStringLiteral("rgba(%1,%2,%3,56)")
                .arg(accent.red())
                .arg(accent.green())
                .arg(accent.blue());
        }
        bool lightBg = isLightColor(getColor(ColorPalette::ThemeMedium));
        dictTheme["@mainText"] = lightBg ? QStringLiteral("#1c1c1c") : QStringLiteral("#e0e0e0");
        dictTheme["@nameActive"] = lightBg ? QStringLiteral("#000000") : QStringLiteral("#d1d1d1");
        dictTheme["@statusActive"] = lightBg ? QStringLiteral("#414141") : QStringLiteral("#d1d1d1");
        dictTheme["@secondaryText"] = lightBg ? QStringLiteral("#555555") : QStringLiteral("#a0a0a0");
        {
            // 【自定义】侧栏选中条目高亮：每套主题用不同的邻近色（非固定绿）
            // 浅色主题 → Signal 蓝 rgba(#3A9BFF,0.32)；深色主题 → 琥珀 rgba(#FFB020,0.28)
            const bool lightGround = isLightColor(getColor(ColorPalette::GroundBase));
            if (lightGround) {
                dictTheme["@chatListActive"] = QStringLiteral("rgba(58,155,255,82)");
            } else {
                dictTheme["@chatListActive"] = isDarkTheme() ? darkThemeColors().accentSoft.name() : QStringLiteral("rgba(255,176,32,71)");
            }
        }
    }

    qss = scaleStyleSheet(qss, uiScaleFactor());

    if (dictColor.isEmpty()) {
        initDictColor();
    }

    if (dictFont.isEmpty()) {
        dictFont = {
            {"@baseFont",
             QString::fromUtf8("'%1' %2px").arg(baseFont.family()).arg(QFontInfo(baseFont).pixelSize())},
            {"@extraBig", qssifyFont(Style::getFont(Font::ExtraBig))},
            {"@big", qssifyFont(Style::getFont(Font::Big))},
            {"@bigBold", qssifyFont(Style::getFont(Font::BigBold))},
            {"@medium", qssifyFont(Style::getFont(Font::Medium))},
            {"@mediumBold", qssifyFont(Style::getFont(Font::MediumBold))},
            {"@small", qssifyFont(Style::getFont(Font::Small))},
            {"@smallLight", qssifyFont(Style::getFont(Font::SmallLight))},
        };
    }

    // 每份文档的基础字体可能不同，不能沿用上一次消息或页面的缓存字体。
    dictFont[QStringLiteral("@baseFont")] = QStringLiteral("'%1' %2px")
        .arg(baseFont.family()).arg(QFontInfo(baseFont).pixelSize());

    // 【性能优化】占位符替换改为单遍扫描 + 哈希查表。
    // 原来对 dictColor/dictFont/dictTheme 里每个键都新建一个 QRegularExpression
    // 并对整篇 qss 做一次全局替换（约 60 次正则编译 + 约 60 次全文扫描/文件）。
    // 而换色或改缩放会清空 stylesheetsCache，所有 qss 文件都要重新解析，
    // 这一步正是设置页"切换颜色/缩放要等一会"的主因。
    // 现在所有占位符都形如 @xxx，一次正则扫描即可完成，替换结果完全一致
    // （同名键以最后应用的 dictTheme > dictFont > dictColor 为准，这里保持该优先级）。
    static const QRegularExpression tokenRe{QStringLiteral("@[A-Za-z_][A-Za-z0-9_]*")};
    if (tokenRe.isValid() && !(dictColor.isEmpty() && dictFont.isEmpty() && dictTheme.isEmpty())) {
        const QStringView view(qss);
        QString resolved;
        resolved.reserve(qss.size() + 4096);
        int last = 0;
        QRegularExpressionMatchIterator tokenIt = tokenRe.globalMatch(qss);
        while (tokenIt.hasNext()) {
            const QRegularExpressionMatch match = tokenIt.next();
            const QString token = match.captured(0);
            QString value;
            if (dictTheme.contains(token)) {
                value = dictTheme[token];
            } else if (dictFont.contains(token)) {
                value = dictFont[token];
            } else if (dictColor.contains(token)) {
                value = dictColor[token];
            } else {
                // 未知占位符（如 @baseFont 之外的写法）原样保留
                continue;
            }
            resolved += view.mid(last, match.capturedStart() - last);
            resolved += value;
            last = match.capturedEnd();
        }
        resolved += view.mid(last);
        qss = resolved;
    }

    // "@getImagePath()" function
    const QRegularExpression re{QStringLiteral(R"(@getImagePath\([^)\s]*\))")};
    QRegularExpressionMatchIterator i = re.globalMatch(qss);

    while (i.hasNext()) {
        const QRegularExpressionMatch match = i.next();
        QString path = match.captured(0);
        const QString phrase = path;

        path.remove(QStringLiteral("@getImagePath("));
        path.chop(1);

        const QString fullImagePath = getImagePath(path, themeColor);

        qss.replace(phrase, fullImagePath);
    }

    return qss;
}

void Style::repolish(QWidget* w)
{
    w->style()->unpolish(w);
    w->style()->polish(w);

    for (QObject* o : w->children()) {
        QWidget* c = qobject_cast<QWidget*>(o);
        if (c != nullptr) {
            c->style()->unpolish(c);
            c->style()->polish(c);
        }
    }
}

void Style::setThemeColor(int themeColor, int color)
{
    // 旧设置可能存储越界索引，先 clamp 到合法范围
    if (!isThemeColorAvailable(themeColor))
        themeColor = 0;
    if (!isThemeColorAvailable(color))
        color = 0;

    // 【性能优化】主题与配色都没变（例如自动切换定时器轮询、配色下拉重复选中同一项）
    // 时直接返回，避免白白做一次全量样式重建
    if (themeColor == lastThemeIdx && color == lastColorIdx) {
        return;
    }
    lastThemeIdx = themeColor;
    lastColorIdx = color;

    // 主题换了，菜单身上套的配色也过期了；+1 让显示时的兜底逻辑重新套用
    ++g_menuThemeGeneration;

    stylesheetsCache.clear();
    palette.clear();
    dictColor.clear();
    dictTheme.clear();
    initPalette(themeColor);

    // 先设系统明暗模式
    const auto& themeName = themeNameColors[color];
    // 【自定义修改】缓存当前主题主色，供引用消息卡片等按"同色系深色"跟随彩色主题
    currentThemeColor = themeName.color;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    switch (themeName.type) {
    case MainTheme::Light:
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
        break;
    case MainTheme::Dark:
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
        break;
    }
#endif

// 先更新主题色（含背景/按钮/文字），再构建字典（确保字典拿到最新值）
    setThemeColor(themeName.color);
    initDictColor();
}

/**
 * @brief Set theme color.
 * @param color Color to set.
 *
 * Pass an invalid QColor to reset to defaults.
 */
void Style::setThemeColor(const QColor& color)
{
    // 强调色变化同样会让菜单高亮色变化
    ++g_menuThemeGeneration;
    themeColorUsed = color.isValid();
    currentThemeColor = color;
    if (!color.isValid()) {
        // 恢复 palette.ini 默认值
        palette[ColorPalette::ThemeDark] = getColor(ColorPalette::ThemeDark);
        palette[ColorPalette::ThemeMediumDark] = getColor(ColorPalette::ThemeMediumDark);
        palette[ColorPalette::ThemeMedium] = getColor(ColorPalette::ThemeMedium);
        palette[ColorPalette::ThemeLight] = getColor(ColorPalette::ThemeLight);
        palette[ColorPalette::GroundBase] = getColor(ColorPalette::GroundBase);
        palette[ColorPalette::GroundExtra] = getColor(ColorPalette::GroundExtra);
    } else {
        // 【自定义修改】有主题色：背景/卡片/侧栏由主题色按“受控明度”派生，
        // 保留色相与饱和度；浅色彩色主题不再提亮成白色，各层明暗分明
        const bool isDark = !isLightColor(color);
        if (isDark) {
            // —— 深色彩色主题——
            palette[ColorPalette::GroundBase] = color.lighter(115);
            palette[ColorPalette::GroundExtra] = color.lighter(130);
            palette[ColorPalette::ThemeDark] = color.darker(155);
            palette[ColorPalette::ThemeMediumDark] = color.darker(135);
            palette[ColorPalette::ThemeMedium] = color.darker(120);
            palette[ColorPalette::ThemeLight] = color.lighter(110);
        } else {
            // —— 浅色彩色主题（薰衣草/玫瑰粉/奶茶棕/豆沙绿等）——
            const int h = color.hue();
            // 饱和度下限：确保极浅主题也有可见的主题色，不至洗成白色
            const int s = qMin(200, qMax(22, color.saturation()));
            // 页面/聊天主背景：柔软但明显带主题色
            palette[ColorPalette::GroundBase] = QColor::fromHsl(h, s, 248);
            // 次背景/输入框底色：稍深一档，与主背景区分
            palette[ColorPalette::GroundExtra] = QColor::fromHsl(h, qMin(255, s + 8), 240);
            // 侧栏与顶/底工具条：浅色主题下用主题色中等深度的浅色版（非黑色），
            // 整条侧栏协调统一，各层明暗递进不刺眼
            palette[ColorPalette::ThemeDark] = QColor::fromHsl(h, qMin(255, s + 20), 208);
            palette[ColorPalette::ThemeMediumDark] = QColor::fromHsl(h, qMin(255, s + 16), 218);
            palette[ColorPalette::ThemeMedium] = QColor::fromHsl(h, qMin(255, s + 12), 228);
            palette[ColorPalette::ThemeLight] = QColor::fromHsl(h, qMin(255, s + 8), 240);
        }
        // 气泡颜色：基于 HSL 精确控制，确保与背景和彼此有明确区分
        const int h = color.hue();
        const int s = color.saturation();
        const int bgL = palette[ColorPalette::GroundBase].lightness();
        if (isDark) {
            // 深色主题：收到=亮+低饱和，发出=明显亮+高饱和（加大对比度）
            palette[ColorPalette::ChatBubbleIncoming] =
                QColor::fromHsl(h, qMax(15, s - 15), qMin(255, bgL + 30));
            palette[ColorPalette::ChatBubbleOutgoing] =
                QColor::fromHsl(h, qMin(255, s + 25), qMin(255, bgL + 70));
        } else {
            // 浅色主题：收到=柔和浅色，发出=较深饱和色（双方气泡层次分明、白字可读、不刺眼）
            palette[ColorPalette::ChatBubbleIncoming] =
                QColor::fromHsl(h, qMin(255, s + 12), qMax(0, bgL - 8));
            palette[ColorPalette::ChatBubbleOutgoing] =
                QColor::fromHsl(h, qMin(255, s + 60), qMax(0, bgL - 60));
        }
        palette[ColorPalette::ChatBubbleIncomingText] = isDark
            ? QColor(224, 224, 224) : QColor(30, 30, 30);
        palette[ColorPalette::ChatBubbleOutgoingText] = isDark
            ? QColor(255, 255, 255) : QColor(255, 255, 255);

        // === Action 色（按钮强调色）：同色系饱和/亮度调整 ===
        if (isDark) {
            // 深色主题：高饱和 + 中等亮度，确保按钮醒目
            palette[ColorPalette::Action] =
                QColor::fromHsl(h, qMin(220, s + 60), qBound(100, 140, 180));
        } else {
            // 浅色主题：较高饱和 + 中低亮度，与浅背景形成对比
            palette[ColorPalette::Action] =
                QColor::fromHsl(h, qMin(200, s + 80), qBound(80, 130, 160));
        }
        // Link 色：比 Action 更亮/更鲜艳
        palette[ColorPalette::Link] =
            QColor::fromHsl(h, qMin(255, s + 40), isDark ? qMin(210, 180) : qMin(230, 100));
    }

    if (isDefaultTheme()) {
        const auto& c = defaultThemeColors();
        palette[ColorPalette::GroundBase] = c.canvas;
        palette[ColorPalette::GroundExtra] = c.input;
        palette[ColorPalette::ThemeDark] = c.navigation;
        palette[ColorPalette::ThemeMediumDark] = c.navigationRaised;
        palette[ColorPalette::ThemeMedium] = c.input;
        palette[ColorPalette::ThemeLight] = c.accentSoft;
        palette[ColorPalette::Action] = c.accent;
        // 操作强调色改为深青蓝，文件成功状态保留原有绿色。
        palette[ColorPalette::TransferGood] = QColor("#247A50");
        palette[ColorPalette::Link] = c.accent;
        palette[ColorPalette::CardBackground] = c.surface;
        palette[ColorPalette::CardBorder] = c.border;
        palette[ColorPalette::ChatBubbleIncoming] = c.incoming;
        palette[ColorPalette::ChatBubbleOutgoing] = c.outgoing;
        palette[ColorPalette::ChatBubbleIncomingText] = palette[ColorPalette::ChatBubbleOutgoingText] = c.text;
        palette[ColorPalette::HighlightHover] = c.accentSoft;
        palette[ColorPalette::HighlightActive] = c.outgoing;
    }
    if (isDarkTheme()) {
        const auto& c = darkThemeColors();
        palette[ColorPalette::GroundBase] = c.canvas;
        palette[ColorPalette::GroundExtra] = c.input;
        palette[ColorPalette::ThemeDark] = c.navigation;
        palette[ColorPalette::ThemeMediumDark] = c.navigationRaised;
        palette[ColorPalette::ThemeMedium] = c.input;
        palette[ColorPalette::ThemeLight] = c.accentSoft;
        palette[ColorPalette::Action] = c.accent;
        palette[ColorPalette::Link] = c.accentHover;
        palette[ColorPalette::CardBorder] = c.border;
        palette[ColorPalette::SelectText] = c.accentPressed;
        palette[ColorPalette::HighlightHover] = c.accentSoft;
        palette[ColorPalette::HighlightActive] = c.accentSoft;
    }
    if (isTintedTheme()) {
        const auto& c = *controlThemeColors();
        palette[ColorPalette::GroundBase] = c.canvas;
        palette[ColorPalette::GroundExtra] = c.input;
        palette[ColorPalette::ThemeDark] = c.navigationRaised;
        palette[ColorPalette::ThemeMediumDark] = c.navigation;
        palette[ColorPalette::ThemeMedium] = c.canvas;
        palette[ColorPalette::ThemeLight] = c.accentSoft;
        palette[ColorPalette::Action] = c.accent;
        palette[ColorPalette::Link] = isLightColor(c.canvas) ? c.accent : c.navigationMuted;
        palette[ColorPalette::SelectText] = c.accentPressed;
        palette[ColorPalette::HighlightHover] = palette[ColorPalette::HighlightActive] = c.accentSoft;
    }
    // 深蓝和蓝紫气泡沿用深色主题的蓝色发送、灰色接收配色。
    // 保留独立的用户自定义气泡颜色，它们在 getColor() 中优先处理。
    const auto isDeepBlueBubble = [](const QColor& bubble) {
        const int hue = bubble.hslHue();
        return hue >= 190 && hue <= 270 && bubble.hslSaturation() >= 100
            && bubble.lightness() < 128;
    };
    if (color.isValid() && !isLightColor(color)
        && (isDeepBlueBubble(palette[ColorPalette::ChatBubbleIncoming])
            || isDeepBlueBubble(palette[ColorPalette::ChatBubbleOutgoing]))) {
        for (const auto role : {ColorPalette::ChatBubbleIncoming, ColorPalette::ChatBubbleOutgoing,
                                ColorPalette::ChatBubbleIncomingText, ColorPalette::ChatBubbleOutgoingText})
            palette[role] = defaultBubbleColor(role, 1);
    }
    const QColor chatBackground = palette[ColorPalette::GroundBase];
    QColor& incomingBubble = palette[ColorPalette::ChatBubbleIncoming];
    if (isLightColor(chatBackground) && incomingBubble.isValid()
        && incomingBubble.lightness() > chatBackground.lightness() - 20) {
        incomingBubble = QColor::fromHsl(qMax(0, incomingBubble.hslHue()),
                                        incomingBubble.hslSaturation(),
                                        qMax(0, chatBackground.lightness() - 20),
                                        incomingBubble.alpha());
    }
    // 计算有效背景色
    const QColor bgColor = color.isValid() ? palette[ColorPalette::GroundBase] : getColor(ColorPalette::GroundBase);
    const QColor cardBase = color.isValid() ? color : getColor(ColorPalette::CardBackground);
    const bool darkBg = !isLightColor(bgColor);

    // === 卡片浮动色：卡片用主题原色（更深），背景已是浅版 ===
    // 边框用主题色高亮版（饱和度提升+亮度适中），让卡片边缘清晰可见
    QColor cardBg, cardBorder;
    if (color.isValid()) {
        const int h = color.hue();
        const int s = color.saturation();
        if (darkBg) {
            cardBg = color;
            cardBorder = QColor::fromHsl(h, qMin(255, s + 40),
                                         qMin(220, color.lightness() + 40));
        } else {
            // 浅色彩色主题：卡片取主题色中等深度（原色偏深），
            // 与已带主题色的页面背景形成清楚层次
            cardBg = QColor::fromHsl(h, qMin(255, s + 20), qMax(40, 215));
            cardBorder = QColor::fromHsl(h, qMin(255, s + 50),
                                         qMax(40, cardBg.lightness() - 15));
        }
    } else {
        cardBg = getColor(ColorPalette::CardBackground);
        cardBorder = getColor(ColorPalette::CardBorder);
    }
    if (isDarkTheme() || isTintedTheme()) { cardBg = controlThemeColors()->surface; cardBorder = controlThemeColors()->border; }
    palette[ColorPalette::CardBackground] = cardBg;
    palette[ColorPalette::CardBorder] = cardBorder;

    // === 选中高亮色（侧栏选中聊天项、列表选中等）===
    // 在主题色系中取一个醒目但可读、随主题变化的强调底色
    QColor selectionBg;
    if (color.isValid()) {
        if (darkBg) {
            selectionBg = QColor::fromHsl(color.hue(), qMin(255, color.saturation() + 40), 118);
        } else {
            selectionBg = QColor::fromHsl(color.hue(), qMin(190, qMax(60, color.saturation() + 45)), 200);
        }
    } else {
        selectionBg = getColor(ColorPalette::Action);
    }
    if (isDarkTheme() || isTintedTheme()) selectionBg = controlThemeColors()->accentSoft;
    dictTheme["@selectionBg"] = selectionBg.name();

    // === 按钮高亮色 ===
    // 深底 → 用主题色饱和提亮（与背景明显区分）
    // 浅底 → 用主题色饱和加深（与背景明显区分）
    QColor btnHighlight;
    if (color.isValid()) {
        if (darkBg) {
            // 深底按钮：提高亮度 + 保持饱和度
            btnHighlight = color.lighter(180);
            // 若还不够亮再提
            if (!isLightColor(btnHighlight))
                btnHighlight = btnHighlight.lighter(200);
        } else {
            // 浅底按钮：用主题色的中等深度版本
            btnHighlight = color.darker(140);
            // 若还是太亮，继续压
            while (isLightColor(btnHighlight) && btnHighlight.lightness() > 80)
                btnHighlight = btnHighlight.darker(120);
        }
    } else {
        btnHighlight = getColor(ColorPalette::Action);
    }

    // === 文字颜色 ===
    // 深底 → 白色系列文字
    // 浅底 → 深色系列文字
    QColor mainText, nameActive, statusActive, secondaryText, placeholderText, tooltipBg, tooltipText;
    if (darkBg) {
        mainText     = QColor(230, 230, 230);  // 亮白
        nameActive   = QColor(255, 255, 255);  // 纯白
        statusActive = QColor(200, 200, 200);  // 中亮
        secondaryText= QColor(160, 160, 160);  // 暗亮
        placeholderText = QColor(120, 120, 120);
        tooltipBg    = bgColor.lighter(130);
        tooltipText  = QColor(230, 230, 230);
    } else {
        mainText     = QColor(30, 30, 30);     // 近黑
        nameActive   = QColor(0, 0, 0);       // 纯黑
        statusActive = QColor(65, 65, 65);     // 中黑
        secondaryText= QColor(100, 100, 100);  // 灰
        placeholderText = QColor(150, 150, 150);
        tooltipBg    = bgColor.darker(110);
        tooltipText  = QColor(30, 30, 30);
    }

    if (isDefaultTheme() || isDarkTheme() || isTintedTheme()) {
        const auto& c = *controlThemeColors();
        mainText = nameActive = c.text;
        statusActive = secondaryText = placeholderText = c.secondary;
        tooltipBg = c.surface;
        tooltipText = c.text;
    }
    dictTheme["@themeDark"] = getColor(ColorPalette::ThemeDark).name();
    dictTheme["@themeMediumDark"] = getColor(ColorPalette::ThemeMediumDark).name();
    dictTheme["@themeMedium"] = getColor(ColorPalette::ThemeMedium).name();
    dictTheme["@themeMediumLight"] = getColor(ColorPalette::ThemeMedium).lighter(110).name();
    dictTheme["@themeLight"] = getColor(ColorPalette::ThemeLight).name();
    dictTheme["@groundBase"] = getColor(ColorPalette::GroundBase).name();
    dictTheme["@groundExtra"] = getColor(ColorPalette::GroundExtra).name();
    if (isDarkTheme() || isTintedTheme()) btnHighlight = controlThemeColors()->accent;
    dictTheme["@btnHighlight"] = btnHighlight.name();
    dictTheme["@btnHighlightSoft"] = QStringLiteral("rgba(%1,%2,%3,56)")
        .arg(btnHighlight.red())
        .arg(btnHighlight.green())
        .arg(btnHighlight.blue());
    dictTheme["@mainText"] = mainText.name();
    dictTheme["@nameActive"] = nameActive.name();
    dictTheme["@statusActive"] = statusActive.name();
    dictTheme["@secondaryText"] = secondaryText.name();
    dictTheme["@placeholderText"] = placeholderText.name();
    dictTheme["@tooltipBg"] = tooltipBg.name();
    dictTheme["@tooltipText"] = tooltipText.name();
    // 【自定义】侧栏选中条目高亮：与上面 dictTheme 注入同一套色值（跟随主题明暗切换邻近色）
    {
        const bool lightGround = isLightColor(getColor(ColorPalette::GroundBase));
        if (lightGround) {
            dictTheme["@chatListActive"] = isDefaultTheme() ? defaultThemeColors().accentSoft.name()
                                                          : QStringLiteral("rgba(58,155,255,82)");
        } else {
            dictTheme["@chatListActive"] = isDarkTheme() ? darkThemeColors().accentSoft.name() : QStringLiteral("rgba(255,176,32,71)");
        }
    }

    // === 彩色强调色：用于边框、进度条、装饰线 ===
    // 无主题色 → 中性灰色；有主题色 → 从主题色HSL派生对应颜色
    QColor accentBorder, accentTitle;
    if (color.isValid()) {
        const int h = (color.saturation() > 10) ? color.hue() : 210;
        if (darkBg) {
            accentBorder =
                QColor::fromHsl(h, qMin(220, color.saturation() * 2 + 80), 130);
            accentTitle =
                QColor::fromHsl(h, qMin(220, color.saturation() * 2 + 100), 170);
        } else {
            accentBorder = QColor::fromHsl(h, qMin(180, color.saturation() + 60),
                                           qBound(0, color.lightness() - 20, 130));
            accentTitle = QColor::fromHsl(h, qMin(160, color.saturation() + 40),
                                          qBound(0, color.lightness() - 40, 100));
        }
    } else if (darkBg) {
        // 内置深色主题专属：线框/悬停/菜单高亮用沉稳蓝色（不刺眼）
        accentBorder = QColor(58, 107, 153);
        accentTitle = QColor(80, 140, 190);
    } else {
        // 默认浅色主区域 → 中性灰
        accentBorder = QColor(160, 160, 160);
        accentTitle = QColor(120, 120, 120);
    }
    if (isDefaultTheme()) accentBorder = accentTitle = defaultThemeColors().accent;
    if (isDarkTheme()) { accentBorder = darkThemeColors().border; accentTitle = darkThemeColors().accent; }
    if (isDarkTheme()) accentBorder = accentTitle = darkThemeColors().accent;
    if (isTintedTheme()) {
        accentTitle = controlThemeColors()->accent;
        accentBorder = (nightReferencePalette(controlThemeColors())) ? controlThemeColors()->border : accentTitle;
        dictTheme["@chatListActive"] = controlThemeColors()->accentSoft.name();
    }
    dictTheme["@accentBorder"] = accentBorder.name();
    dictTheme["@accentTitle"] = accentTitle.name();
    accentColor = accentBorder;
    dictTheme["@cardBackground"] = palette[ColorPalette::CardBackground].name();
    dictTheme["@cardBorder"] = palette[ColorPalette::CardBorder].name();

    // 侧栏文字色：侧栏背景固定用 @themeMedium，据此算对比文字
    // 深色侧栏 → 始终保证文字在深底上清晰可读
    const QColor sidebarBg = getColor(ColorPalette::ThemeMedium);
    const bool sidebarDark = !isLightColor(sidebarBg);
    QColor sidebarText, sidebarSecondary;
    if (sidebarDark) {
        // 深色底：主文字亮白，次文字略暗但仍清晰
        sidebarText     = QColor(230, 230, 230);
        sidebarSecondary= QColor(180, 180, 180);
    } else {
        // 浅色主题：sidebarBg（@themeMedium）可能很浅，需要足够深的文字
        sidebarText     = color.isValid() ? color.darker(300) : QColor(30, 30, 30);
        sidebarSecondary= sidebarText.lighter(150);
    }
    if (isDefaultTheme() || isDarkTheme() || isTintedTheme()) {
        sidebarText = controlThemeColors()->text;
        sidebarSecondary = controlThemeColors()->secondary;
    }
    dictTheme["@sidebarText"] = sidebarText.name();
    dictTheme["@sidebarSecondary"] = sidebarSecondary.name();

    // 同步更新 palette 中的文字色，使 getColor() 在 C++ 中也返回正确的动态颜色
    palette[ColorPalette::MainText] = mainText;
    palette[ColorPalette::NameActive] = nameActive;
    palette[ColorPalette::StatusActive] = statusActive;

    // === 设置全局 QPalette ===
    // 原生控件（tooltip、placeholder、native dialog）用 QPalette 不用 QSS
    QPalette appPal = QGuiApplication::palette();
    appPal.setColor(QPalette::Window, bgColor);
    appPal.setColor(QPalette::WindowText, mainText);
    appPal.setColor(QPalette::Base, bgColor);
    appPal.setColor(QPalette::Text, mainText);
    appPal.setColor(QPalette::Button, bgColor);
    appPal.setColor(QPalette::ButtonText, mainText);
    appPal.setColor(QPalette::PlaceholderText, placeholderText);
    appPal.setColor(QPalette::ToolTipBase, tooltipBg);
    appPal.setColor(QPalette::ToolTipText, tooltipText);
    // 【性能优化】菜单/下拉视图的配色改由 QPalette 提供（原 qApp 级 QSS 已不再写颜色），
    // 这样换色时就不必重设应用级样式表（那会让全应用控件重刷一遍，是换色卡顿的主因）
    appPal.setColor(QPalette::Mid, themedBorder(bgColor));
    appPal.setColor(QPalette::Dark, themedBorder(bgColor));
    appPal.setColor(QPalette::AlternateBase, tooltipBg);
    appPal.setColor(QPalette::Link, getColor(ColorPalette::Link));
    appPal.setColor(QPalette::BrightText, mainText);
    appPal.setColor(QPalette::Highlight, accentBorder.isValid() ? accentBorder : QColor(0, 120, 215));
    appPal.setColor(QPalette::HighlightedText, (controlThemeColors() == &roseThemeColors() || (nightReferencePalette(controlThemeColors())))
        ? controlThemeColors()->text
        : (darkBg ? QColor(30, 30, 30) : QColor(255, 255, 255)));
    appPal.setColor(QPalette::Disabled, QPalette::Text, secondaryText);
    appPal.setColor(QPalette::Disabled, QPalette::WindowText, secondaryText);
    appPal.setColor(QPalette::Disabled, QPalette::ButtonText, secondaryText);
    // 【消除启动白闪】Disabled 组上面只改了文字色, Window/Base/Button 的背景色
    // 仍是 Fusion 默认的浅灰。而启动路径 Nexus::showMainGUI() 是
    //   setEnabled(false) -> show() -> processEvents()   ← 强制画出第一帧
    //   ... startCore() ...
    //   setEnabled(true)                                  ← 此时才重绘成深色底
    // 那一帧禁用态的浅灰底(深色主题下就是白闪) 肉眼可见, 随后整窗换色。
    // 这里把背景类角色按正常组原样复制到 Disabled 组: 禁用时只有文字变灰(正常
    // 预期), 底色不变 → 首帧与最终帧底色一致, 闪屏消失。
    for (const QPalette::ColorRole role : {QPalette::Window, QPalette::Base, QPalette::Button,
                                            QPalette::AlternateBase, QPalette::Light, QPalette::Midlight,
                                            QPalette::Mid, QPalette::Dark, QPalette::Shadow}) {
        appPal.setColor(QPalette::Disabled, role, appPal.color(role));
    }
    QGuiApplication::setPalette(appPal);
}

/**
 * @brief Reloads the application theme and redraw the window.
 *
 * For reload theme need connect signal themeReload() to function for reload
 * For example: connect(&style, &Style::themeReload, this, &SomeClass::reloadTheme);
 */
void Style::applyTheme()
{
    scheduleThemeReload();
}

QPixmap Style::scaleSvgImage(const QString& path, uint32_t width, uint32_t height)
{
    QSvgRenderer render(path);
    QPixmap pixmap(width, height);
    pixmap.fill(QColor(0, 0, 0, 0));
    QPainter painter(&pixmap);
    render.render(&painter, pixmap.rect());
    return pixmap;
}

void Style::initPalette(int themeColor)
{
    QSettings colourSettings(getThemePath(themeColor) % "palette.ini", QSettings::IniFormat);

    auto keys = aliasColors.keys();

    colourSettings.beginGroup("colors");
    QMap<ColorPalette, QString> c;
    for (auto k : keys) {
        // 未在 palette.ini 中定义的颜色使用回退默认值，避免得到纯黑
        const QColor fallback = defaultBubbleColor(k, themeColor);
        const QString value = colourSettings.value(aliasColors[k], fallback.name()).toString();
        c[k] = value;
        palette[k] = QColor(value);
    }
    // 读取滚动条颜色注入 dictTheme，供 initDictColor() 使用
    dictTheme["@scrollBarHandle"] = colourSettings.value("scrollBarHandle", QStringLiteral("#26000000")).toString();
    dictTheme["@scrollBarHandleHover"] = colourSettings.value("scrollBarHandleHover", QStringLiteral("#66000000")).toString();
    dictTheme["@scrollBarHandlePressed"] = colourSettings.value("scrollBarHandlePressed", QStringLiteral("#99000000")).toString();
    auto p = palette;
    colourSettings.endGroup();
}

void Style::initDictColor()
{
    // 文字/背景色优先从 dictTheme 取（setThemeColor 已根据主题色自动推导）
    dictColor = {{"@transferGood", Style::getColor(ColorPalette::TransferGood).name()},
                 {"@transferWait", Style::getColor(ColorPalette::TransferWait).name()},
                 {"@transferBad", Style::getColor(ColorPalette::TransferBad).name()},
                 {"@transferMiddle", Style::getColor(ColorPalette::TransferMiddle).name()},
                 {"@mainText", dictTheme.value("@mainText", QStringLiteral("#c3c3c3"))},
                 {"@nameActive", dictTheme.value("@nameActive", QStringLiteral("#d1d1d1"))},
                 {"@statusActive", dictTheme.value("@statusActive", QStringLiteral("#d1d1d1"))},
                 {"@groundExtra", dictTheme.value("@groundExtra", QStringLiteral("#d1d1d1"))},
                 {"@groundBase", dictTheme.value("@groundBase", QStringLiteral("#1c1c1c"))},
                 {"@accentBorder", dictTheme.value("@accentBorder", QStringLiteral("#969696"))},
                 {"@accentTitle", dictTheme.value("@accentTitle", QStringLiteral("#646464"))},
                 {"@cardBackground", dictTheme.value("@cardBackground", QStringLiteral("#f5f5f5"))},
                 {"@cardBorder", dictTheme.value("@cardBorder", QStringLiteral("#e0e0e0"))},
                 {"@sidebarText", dictTheme.value("@sidebarText", QStringLiteral("#e6e6e6"))},
                 {"@sidebarSecondary", dictTheme.value("@sidebarSecondary", QStringLiteral("#a0a0a0"))},
                 {"@orange", Style::getColor(ColorPalette::Orange).name()},
                 {"@yellow", Style::getColor(ColorPalette::Yellow).name()},
                 {"@action", Style::getColor(ColorPalette::Action).name()},
                 {"@link", Style::getColor(ColorPalette::Link).name()},
                 {"@searchHighlighted", Style::getColor(ColorPalette::SearchHighlighted).name()},
                 {"@selectText", Style::getColor(ColorPalette::SelectText).name()},
                 {"@scrollBarHandle", dictTheme.value("@scrollBarHandle", QStringLiteral("#26000000"))},
                 {"@scrollBarHandleHover", dictTheme.value("@scrollBarHandleHover", QStringLiteral("#66000000"))},
                 {"@scrollBarHandlePressed", dictTheme.value("@scrollBarHandlePressed", QStringLiteral("#99000000"))}};
}

QString Style::getThemePath(int themeColor)
{
    if (themeNameColors[themeColor].type == MainTheme::Dark) {
        return BuiltinThemeDarkPath;
    }

    return BuiltinThemeDefaultPath;
}
