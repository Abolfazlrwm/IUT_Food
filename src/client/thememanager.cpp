#include "thememanager.h"

#include <QApplication>
#include <QHash>
#include <QSettings>

QString ThemeManager::s_current = QStringLiteral("light");

namespace {

using Palette = QHash<QString, QString>;

// Design tokens.  The palette is food-first (warm saffron/orange primary
// on a calm off-white canvas with a deep green hero), the same family of
// colours the campus food apps and SnappFood-style marketplaces use to
// make dishes, not chrome, the loudest thing on screen.
const Palette &lightPalette()
{
    static const Palette p{
        {"bg", "#f6f6f3"},           {"surface", "#ffffff"},
        {"surface2", "#f1f2ee"},     {"border", "#e6e7e1"},
        {"borderStrong", "#d3d6cd"}, {"text", "#1f2420"},
        {"textMuted", "#737a70"},    {"primary", "#ef6c2e"},
        {"primaryHover", "#dd5c20"}, {"primaryPressed", "#c24d17"},
        {"primarySoft", "#fff1e8"},  {"primarySoftBorder", "#f7d7c4"},
        {"primaryText", "#b3461a"},  {"onPrimary", "#ffffff"},
        {"hero", "#233a2c"},         {"heroText", "#ffffff"},
        {"heroMuted", "#d3e0d3"},    {"heroAccent", "#ffb98f"},
        {"success", "#22975a"},      {"successSoft", "#e4f5eb"},
        {"danger", "#d6453d"},       {"dangerSoft", "#fdecea"},
        {"warning", "#b7790a"},      {"warningSoft", "#fff4d6"},
        {"star", "#f2a516"},         {"scroll", "#d3d5cc"},
        {"scrollHover", "#b9bcb0"},  {"tooltipBg", "#1f2420"},
        {"tooltipText", "#ffffff"},  {"input", "#ffffff"},
        {"disabledBg", "#ecece7"},   {"disabledText", "#a2a59c"},
        {"selection", "#ffe6d6"},    {"shadow", "#0000001a"},
    };
    return p;
}

const Palette &darkPalette()
{
    static const Palette p{
        {"bg", "#121714"},           {"surface", "#1b221d"},
        {"surface2", "#232c26"},     {"border", "#2f3a32"},
        {"borderStrong", "#3e4b41"}, {"text", "#edf1ea"},
        {"textMuted", "#9ba79a"},    {"primary", "#f07d43"},
        {"primaryHover", "#f59160"}, {"primaryPressed", "#d0642d"},
        {"primarySoft", "#3a2a20"},  {"primarySoftBorder", "#5a3d2b"},
        {"primaryText", "#ffc9a8"},  {"onPrimary", "#ffffff"},
        {"hero", "#1f3528"},         {"heroText", "#ffffff"},
        {"heroMuted", "#c9d7c9"},    {"heroAccent", "#ffb98f"},
        {"success", "#3cb878"},      {"successSoft", "#1d3528"},
        {"danger", "#f06a60"},       {"dangerSoft", "#3b2220"},
        {"warning", "#e8b53a"},      {"warningSoft", "#3a3120"},
        {"star", "#f5b731"},         {"scroll", "#3d4a40"},
        {"scrollHover", "#526155"},  {"tooltipBg", "#edf1ea"},
        {"tooltipText", "#121714"},  {"input", "#1f2722"},
        {"disabledBg", "#252d27"},   {"disabledText", "#6f7a6f"},
        {"selection", "#4a3024"},    {"shadow", "#00000055"},
    };
    return p;
}

// One template for both themes; {{token}} is replaced from the palette.
// Style classes are reachable both as #objectName (code-built windows)
// and as [uiClass="..."] (Designer forms).
// MSVC caps a single string literal at ~16 KB (C2026), so the template
// is kept as several literals and joined at runtime.
const char *const kTemplateParts[] = {
    R"(
* { font-family: "Vazirmatn", "Segoe UI", "Segoe UI Symbol", "Noto Sans Symbols"; }
QWidget {
    background-color: {{bg}};
    color: {{text}};
    font-size: 13px;
    selection-background-color: {{primary}};
    selection-color: {{onPrimary}};
}
QMainWindow, QDialog { background-color: {{bg}}; }
QLabel, QCheckBox, QRadioButton { background: transparent; }
QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
)",
    R"(
/* ---------- buttons ---------- */
QPushButton {
    background-color: {{primary}};
    color: {{onPrimary}};
    border: 1px solid {{primary}};
    border-radius: 10px;
    padding: 8px 18px;
    min-height: 22px;
    font-weight: 700;
}
QPushButton:hover { background-color: {{primaryHover}}; border-color: {{primaryHover}}; }
QPushButton:pressed { background-color: {{primaryPressed}}; border-color: {{primaryPressed}}; }
QPushButton:disabled { background-color: {{disabledBg}}; border-color: {{disabledBg}}; color: {{disabledText}}; }
QPushButton:focus { outline: none; }
QPushButton#secondaryRoleButton, QPushButton#secondaryActionButton,
QPushButton[uiClass="secondaryRoleButton"], QPushButton[uiClass="secondaryActionButton"],
QPushButton[uiClass="secondary"] {
    background: {{primarySoft}}; color: {{primaryText}}; border: 1px solid {{primarySoftBorder}};
}
QPushButton#secondaryRoleButton:hover, QPushButton#secondaryActionButton:hover,
QPushButton[uiClass="secondaryRoleButton"]:hover, QPushButton[uiClass="secondaryActionButton"]:hover,
QPushButton[uiClass="secondary"]:hover { background: {{selection}}; }
QPushButton[uiClass="ghost"], QDialogButtonBox QPushButton[uiClass="ghost"] {
    background: transparent; color: {{text}}; border: 1px solid {{borderStrong}};
}
QPushButton[uiClass="ghost"]:hover { background: {{surface2}}; }
QPushButton[uiClass="danger"] { background: {{dangerSoft}}; color: {{danger}}; border: 1px solid {{dangerSoft}}; }
QPushButton[uiClass="danger"]:hover { background: {{danger}}; color: #ffffff; }
QPushButton#heroActionButton, QPushButton[uiClass="heroActionButton"] {
    background: #ffffff; color: #b3461a; border: none; border-radius: 10px; padding: 10px 20px;
}
QPushButton#heroActionButton:hover, QPushButton[uiClass="heroActionButton"]:hover { background: #fff1e8; }
QPushButton#primaryActionButton, QPushButton[uiClass="primaryActionButton"] { min-width: 130px; }
QPushButton#categoryChip, QPushButton[uiClass="categoryChip"] {
    background: {{surface}}; color: {{text}}; border: 1px solid {{border}};
    border-radius: 19px; padding: 8px 18px; min-height: 20px; font-weight: 600;
}
QPushButton#categoryChip:hover, QPushButton[uiClass="categoryChip"]:hover {
    background: {{primarySoft}}; color: {{primaryText}}; border-color: {{primarySoftBorder}};
}
QPushButton#categoryChip:checked, QPushButton[uiClass="categoryChip"]:checked {
    background: {{primary}}; color: {{onPrimary}}; border-color: {{primary}};
}
QPushButton[uiClass="stepper"] {
    background: {{surface2}}; color: {{text}}; border: 1px solid {{border}};
    border-radius: 15px; padding: 0; min-width: 30px; max-width: 30px; min-height: 30px; max-height: 30px;
    font-size: 16px; font-weight: 800;
}
QPushButton[uiClass="stepper"]:hover { background: {{primarySoft}}; color: {{primaryText}}; border-color: {{primarySoftBorder}}; }
QPushButton[uiClass="link"] { background: transparent; border: none; color: {{primaryText}}; padding: 4px 6px; font-weight: 700; }
QPushButton[uiClass="link"]:hover { text-decoration: underline; }

/* top bar of the customer workspace */
QFrame#appBar { background: {{surface}}; border: none; border-bottom: 1px solid {{border}}; }
QToolButton[uiClass="appBarButton"] {
    background: {{surface2}}; color: {{text}}; border: 1px solid {{border}};
    border-radius: 12px; padding: 8px 14px; font-weight: 700;
}
QToolButton[uiClass="appBarButton"]:hover { background: {{primarySoft}}; color: {{primaryText}}; border-color: {{primarySoftBorder}}; }
QToolButton[uiClass="appBarButton"]::menu-indicator { image: none; width: 0; }
QToolButton#cartButton { background: {{primary}}; color: {{onPrimary}}; border-color: {{primary}}; }
QToolButton#cartButton:hover { background: {{primaryHover}}; color: {{onPrimary}}; }
QToolButton#cartButton::menu-indicator { image: none; width: 0; }
QLineEdit#appSearch {
    background: {{surface2}}; border: 1px solid {{border}}; border-radius: 14px; padding: 10px 16px; font-size: 14px;
}
QLineEdit#appSearch:focus { background: {{input}}; border: 1px solid {{primary}}; }
)",
    R"(
/* ---------- inputs ---------- */
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QTextEdit, QPlainTextEdit, QDateTimeEdit {
    background-color: {{input}};
    color: {{text}};
    border: 1px solid {{border}};
    border-radius: 10px;
    padding: 7px 11px;
    min-height: 20px;
    selection-background-color: {{primary}};
}
QLineEdit:focus, QSpinBox:focus, QComboBox:focus, QTextEdit:focus, QPlainTextEdit:focus, QDateTimeEdit:focus {
    border: 1px solid {{primary}};
}
QLineEdit:disabled, QComboBox:disabled, QDateTimeEdit:disabled { background: {{surface2}}; color: {{disabledText}}; }
QComboBox::drop-down, QDateTimeEdit::drop-down { border: none; width: 26px; subcontrol-origin: padding; subcontrol-position: center left; }
QComboBox QAbstractItemView {
    background: {{surface}}; color: {{text}}; border: 1px solid {{border}}; border-radius: 8px;
    selection-background-color: {{primarySoft}}; selection-color: {{primaryText}}; outline: none; padding: 4px;
}
QCheckBox, QRadioButton { spacing: 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 18px; height: 18px; }
QCheckBox::indicator { border: 1px solid {{borderStrong}}; border-radius: 5px; background: {{input}}; }
QCheckBox::indicator:checked { background: {{primary}}; border-color: {{primary}}; image: none; }
QCheckBox::indicator:disabled { background: {{surface2}}; border-color: {{border}}; }
QRadioButton::indicator { border: 1px solid {{borderStrong}}; border-radius: 9px; background: {{input}}; }
QRadioButton::indicator:checked { background: {{input}}; border: 5px solid {{primary}}; width: 8px; height: 8px; }
)",
    R"(
/* ---------- lists / tables ---------- */
QListWidget, QTableWidget, QTreeWidget, QTableView, QListView {
    background-color: {{surface}};
    alternate-background-color: {{surface2}};
    border: 1px solid {{border}};
    border-radius: 12px;
    gridline-color: {{border}};
    outline: none;
}
QListWidget::item { padding: 8px; border-radius: 8px; }
QListWidget::item:hover { background: {{surface2}}; }
QListWidget::item:selected, QTableView::item:selected, QTableWidget::item:selected, QListView::item:selected {
    background-color: {{primarySoft}};
    color: {{primaryText}};
}
QListWidget[uiClass="cardList"] { background: transparent; border: none; padding: 0; }
QListWidget[uiClass="cardList"]::item { padding: 0; margin: 0 0 10px 0; border: none; background: transparent; }
QListWidget[uiClass="cardList"]::item:selected, QListWidget[uiClass="cardList"]::item:hover { background: transparent; }
QHeaderView::section {
    background-color: {{surface2}};
    color: {{textMuted}};
    border: none;
    border-bottom: 1px solid {{border}};
    padding: 9px 8px;
    font-weight: 700;
}
QTableCornerButton::section { background: {{surface2}}; border: none; }
)",
    R"(
/* ---------- menus / bars ---------- */
QMenu { background-color: {{surface}}; color: {{text}}; border: 1px solid {{border}}; border-radius: 12px; padding: 6px; }
QMenu::item { padding: 8px 26px; border-radius: 6px; }
QMenu::item:selected { background-color: {{primarySoft}}; color: {{primaryText}}; }
QMenu::separator { height: 1px; background: {{border}}; margin: 4px 8px; }
QMenuBar { background-color: {{surface}}; color: {{text}}; border-bottom: 1px solid {{border}}; }
QMenuBar::item { padding: 6px 12px; background: transparent; }
QMenuBar::item:selected { background-color: {{primarySoft}}; color: {{primaryText}}; border-radius: 6px; }
QToolBar { background-color: {{surface}}; border: none; border-bottom: 1px solid {{border}}; spacing: 8px; padding: 6px 12px; }
QToolButton { background: transparent; border: none; border-radius: 8px; padding: 7px 12px; color: {{text}}; }
QToolButton:hover { background: {{primarySoft}}; color: {{primaryText}}; }
QStatusBar { background-color: {{surface}}; color: {{textMuted}}; border-top: 1px solid {{border}}; }
QStatusBar::item { border: none; }
QTabWidget::pane { border: 1px solid {{border}}; border-radius: 12px; background: {{surface}}; top: -1px; }
QTabBar::tab {
    background: transparent; color: {{textMuted}}; padding: 10px 18px; margin-left: 4px;
    border: none; border-bottom: 3px solid transparent; font-weight: 600;
}
QTabBar::tab:hover { color: {{text}}; }
QTabBar::tab:selected { color: {{primaryText}}; border-bottom: 3px solid {{primary}}; font-weight: 800; }
QGroupBox {
    border: 1px solid {{border}}; border-radius: 12px; margin-top: 18px; padding: 14px 12px 12px 12px;
    background: {{surface}}; font-weight: 700;
}
QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top right; right: 14px; padding: 0 6px; color: {{primaryText}}; }
QDialogButtonBox { border-top: 1px solid {{border}}; padding-top: 12px; }
QProgressBar { background: {{surface2}}; border: none; border-radius: 6px; text-align: center; color: {{text}}; min-height: 12px; }
QProgressBar::chunk { background: {{primary}}; border-radius: 6px; }
)",
    R"(
/* ---------- scrollbars / tooltip ---------- */
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: {{scroll}}; border-radius: 4px; min-height: 28px; }
QScrollBar::handle:vertical:hover { background: {{scrollHover}}; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: {{scroll}}; border-radius: 4px; min-width: 28px; }
QToolTip { background: {{tooltipBg}}; color: {{tooltipText}}; border: none; padding: 6px 9px; border-radius: 6px; }
)",
    R"(
/* ---------- hero / headers ---------- */
QFrame#heroPanel, QFrame[uiClass="heroPanel"], QFrame#dashboardHeader, QFrame[uiClass="dashboardHeader"] {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 {{hero}}, stop:1 #2f5a40);
    border: none; border-radius: 22px;
}
QFrame#heroPanel QLabel, QFrame#dashboardHeader QLabel,
QFrame[uiClass="heroPanel"] QLabel, QFrame[uiClass="dashboardHeader"] QLabel { color: {{heroText}}; }
QLabel#heroEyebrow, QLabel[uiClass="heroEyebrow"] { color: {{heroAccent}}; font-size: 12px; font-weight: 800; }
QFrame#heroPanel QLabel#heroEyebrow, QFrame[uiClass="heroPanel"] QLabel[uiClass="heroEyebrow"],
QFrame#dashboardHeader QLabel#heroEyebrow, QFrame[uiClass="dashboardHeader"] QLabel[uiClass="heroEyebrow"] { color: {{heroAccent}}; }
QLabel#heroTitle, QLabel[uiClass="heroTitle"] { color: {{heroText}}; font-size: 26px; font-weight: 800; }
QLabel#heroDescription, QLabel[uiClass="heroDescription"] { color: {{heroMuted}}; font-size: 13px; }
QFrame#heroPanel QLabel[uiClass="heroDescription"], QFrame[uiClass="heroPanel"] QLabel[uiClass="heroDescription"],
QFrame#dashboardHeader QLabel#heroDescription, QFrame[uiClass="dashboardHeader"] QLabel[uiClass="heroDescription"] { color: {{heroMuted}}; }
QFrame#heroBadge, QFrame[uiClass="heroBadge"] { background: rgba(255,255,255,0.10); border: 1px solid rgba(255,255,255,0.22); border-radius: 18px; }
QLabel#heroBadgeIcon, QLabel[uiClass="heroBadgeIcon"] { color: {{heroAccent}}; font-size: 30px; font-weight: 800; }
QLabel#heroBadgeText, QLabel[uiClass="heroBadgeText"] { color: {{heroText}}; font-size: 14px; font-weight: 800; }
QLabel[uiClass="couponCode"] {
    color: #ffffff; background: rgba(255,255,255,0.14); border: 1px dashed rgba(255,255,255,0.55);
    border-radius: 10px; padding: 6px 14px; font-size: 15px; font-weight: 800;
}
)",
    R"(
/* ---------- typography ---------- */
QLabel#brandLabel, QLabel[uiClass="brandLabel"] { color: {{primary}}; font-size: 20px; font-weight: 800; }
QLabel#pageTitle, QLabel[uiClass="pageTitle"], QLabel#pageHeaderTitle, QLabel[uiClass="pageHeaderTitle"] { color: {{text}}; font-size: 23px; font-weight: 800; }
QLabel#pageSubtitle, QLabel[uiClass="pageSubtitle"], QLabel#pageHeaderSubtitle, QLabel[uiClass="pageHeaderSubtitle"] { color: {{textMuted}}; font-size: 12px; }
QLabel#sectionTitle, QLabel[uiClass="sectionTitle"] { color: {{text}}; font-size: 18px; font-weight: 800; }
QLabel#cardTitle, QLabel[uiClass="cardTitle"] { color: {{text}}; font-size: 15px; font-weight: 800; }
QLabel#mutedLabel, QLabel[uiClass="mutedLabel"] { color: {{textMuted}}; }
QLabel#roleIcon, QLabel[uiClass="roleIcon"] {
    color: {{primaryText}}; background: {{primarySoft}}; border-radius: 22px;
    min-width: 44px; max-width: 44px; min-height: 44px; max-height: 44px; font-size: 17px; font-weight: 800;
}
QLabel[uiClass="pill"] { color: {{primaryText}}; background: {{primarySoft}}; border-radius: 10px; padding: 3px 10px; font-weight: 700; }
QLabel#ratingPill { color: {{text}}; background: {{surface2}}; border-radius: 9px; padding: 3px 9px; font-weight: 700; font-size: 12px; }
QLabel#pricePill { color: {{textMuted}}; font-size: 12px; }
QLabel[uiClass="badge"] {
    color: {{onPrimary}}; background: {{danger}}; border-radius: 9px; padding: 0 6px;
    min-width: 6px; min-height: 18px; max-height: 18px; font-size: 11px; font-weight: 800;
}
QLabel[uiClass="emptyState"] { color: {{textMuted}}; font-size: 14px; padding: 30px; }
QLabel[uiClass="totalLabel"] { color: {{text}}; font-size: 18px; font-weight: 800; }
QLabel[uiClass="totalValue"] { color: {{primary}}; font-size: 20px; font-weight: 800; }
QLabel[uiClass="successText"] { color: {{success}}; font-weight: 700; }
QLabel[uiClass="dangerText"] { color: {{danger}}; font-weight: 700; }
QLabel[uiClass="discountValue"] { color: {{success}}; font-weight: 800; }
)",
    R"(
/* ---------- cards ---------- */
QFrame#roleCard, QFrame[uiClass="roleCard"], QFrame#dashboardCard, QFrame[uiClass="dashboardCard"],
QFrame#sectionPanel, QFrame[uiClass="sectionPanel"], QFrame[uiClass="card"] {
    background-color: {{surface}}; border: 1px solid {{border}}; border-radius: 16px;
}
QFrame#roleCard:hover, QFrame[uiClass="roleCard"]:hover, QFrame#dashboardCard:hover, QFrame[uiClass="dashboardCard"]:hover {
    border: 1px solid {{primarySoftBorder}};
}
QFrame#restaurantCard { background: {{surface}}; border: 1px solid {{border}}; border-radius: 16px; }
QFrame#restaurantCard:hover { border: 1px solid {{primary}}; }
QToolButton#favoriteHeart {
    background: rgba(255,255,255,0.92); color: #d6453d; border: none; border-radius: 17px;
    font-size: 17px; padding: 0;
}
QToolButton#favoriteHeart:hover { background: #ffffff; }
QWidget#MenuItemWidget, QWidget#RestaurantItemWidget, QFrame[uiClass="dishCard"] {
    background: {{surface}}; border: 1px solid {{border}}; border-radius: 14px;
}
QWidget#MenuItemWidget:hover, QFrame[uiClass="dishCard"]:hover { border: 1px solid {{primarySoftBorder}}; }
QLabel#nameLabel, QLabel[uiClass="dishName"] { color: {{text}}; font-size: 14px; font-weight: 800; }
QLabel#descLabel, QLabel#typeLabel, QLabel#locationLabel, QLabel[uiClass="dishDesc"] { color: {{textMuted}}; font-size: 12px; }
QLabel#restaurantLabel, QLabel[uiClass="dishRestaurant"] { color: {{primaryText}}; font-size: 12px; font-weight: 700; }
QLabel#priceLabel, QLabel[uiClass="price"] { color: {{text}}; font-size: 14px; font-weight: 800; }
QLabel[uiClass="qtyLabel"] { color: {{text}}; font-size: 14px; font-weight: 800; min-width: 22px; }
QWidget#receiptRow { background: transparent; }
QFrame[uiClass="divider"] { background: {{border}}; border: none; min-height: 1px; max-height: 1px; }
QFrame[uiClass="receipt"] { background: {{surface}}; border: 1px solid {{border}}; border-radius: 16px; }
QFrame[uiClass="optionCard"] { background: {{surface}}; border: 1px solid {{border}}; border-radius: 12px; }
QFrame[uiClass="optionCard"][selected="true"] { background: {{primarySoft}}; border: 1px solid {{primary}}; }
)",
    R"(
/* ---------- misc named widgets ---------- */
QLabel#connectionStatus, QLabel[uiClass="connectionStatus"] {
    color: {{success}}; background: {{successSoft}}; border-radius: 10px; padding: 6px 12px; font-weight: 700;
}
QLabel#connectionStatusLabel[online="true"] { color: {{success}}; font-weight: 700; padding: 0 8px; }
QLabel#connectionStatusLabel[online="false"] { color: {{danger}}; font-weight: 700; padding: 0 8px; }
QListWidget#profileNavigation { background: {{surface}}; border: 1px solid {{border}}; border-radius: 14px; padding: 8px; }
QListWidget#profileNavigation::item { padding: 12px 12px; border-radius: 9px; margin: 3px 0; }
QListWidget#profileNavigation::item:selected { background: {{primarySoft}}; color: {{primaryText}}; font-weight: 800; }
QLabel#messageLabel { color: {{primaryText}}; background: {{primarySoft}}; border-radius: 10px; padding: 9px 12px; }
QLabel#messageLabel[kind="error"] { color: {{danger}}; background: {{dangerSoft}}; }
QLabel#messageLabel[kind="success"] { color: {{success}}; background: {{successSoft}}; }
QLabel#walletBalanceLabel { color: {{primary}}; font-size: 26px; font-weight: 800; }
)",
    R"(
/* ---------- toast ---------- */
QLabel#toast {
    background: {{tooltipBg}}; color: {{tooltipText}}; border-radius: 12px; padding: 11px 20px;
    font-weight: 700; font-size: 13px;
}
QLabel#toast[kind="success"] { background: {{success}}; color: #ffffff; }
QLabel#toast[kind="warning"] { background: {{warning}}; color: #ffffff; }
QLabel#toast[kind="error"] { background: {{danger}}; color: #ffffff; }
)",
};

QString render(const Palette &palette)
{
    QString css;
    for (const char *part : kTemplateParts)
        css += QString::fromUtf8(part);
    for (auto it = palette.constBegin(); it != palette.constEnd(); ++it)
        css.replace(QStringLiteral("{{%1}}").arg(it.key()), it.value());
    return css;
}

} // namespace

void ThemeManager::init()
{
    QSettings settings;
    apply(settings.value(QStringLiteral("theme"), QStringLiteral("light")).toString());
}

void ThemeManager::apply(const QString &name)
{
    s_current = (name == QLatin1String("dark")) ? QStringLiteral("dark") : QStringLiteral("light");
    if (qApp)
        qApp->setStyleSheet(styleSheetFor(s_current));
    QSettings settings;
    settings.setValue(QStringLiteral("theme"), s_current);
}

void ThemeManager::toggle()
{
    apply(isDark() ? QStringLiteral("light") : QStringLiteral("dark"));
}

QString ThemeManager::current()
{
    return s_current;
}

bool ThemeManager::isDark()
{
    return s_current == QLatin1String("dark");
}

QColor ThemeManager::color(const char *token)
{
    const Palette &palette = isDark() ? darkPalette() : lightPalette();
    const QString value = palette.value(QString::fromLatin1(token));
    if (value.size() == 9)                                                      // #rrggbbaa
        return QColor(QStringLiteral("#") + value.mid(7, 2) + value.mid(1, 6)); // -> #aarrggbb
    return QColor(value);
}

QString ThemeManager::styleSheetFor(const QString &name)
{
    return render(name == QLatin1String("dark") ? darkPalette() : lightPalette());
}
