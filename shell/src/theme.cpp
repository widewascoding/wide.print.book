#include "theme.h"

#include <QApplication>
#include <QFont>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>

namespace {

bool g_dark = true;

// "Reading lamp" (dark, default) and "daylight" (light) palettes. Every colour the shell paints
// lives here; the stylesheet, the palette and the custom-painted previews read the same tokens.
// Text and status colours clear WCAG AA (4.5:1) on panelBg; control borders clear 3:1.
const Theme::Colors kDark = {
    QColor(0x0e, 0x10, 0x14), // windowBg      toolbar, status bar, left panel
    QColor(0x17, 0x1b, 0x22), // panelBg       tab pages, tables, lists, combo popups
    QColor(0x1b, 0x1f, 0x27), // panelAlt      alternate table rows, tooltips
    QColor(0x2c, 0x33, 0x40), // line          borders and rules
    QColor(0xf2, 0xf4, 0xf8), // text          15.7:1 on panelBg
    QColor(0xa0, 0xaa, 0xba), // textDim       secondary text, captions (7.4:1)
    QColor(0x84, 0x8e, 0xa0), // textFaint     placeholders, hints, disabled (5.2:1)
    QColor(0x5e, 0xa8, 0xff), // accent        primary action, selection, focus (7.0:1)
    QColor(0x2a, 0x49, 0x74), // accentSoft    selected rows, checked toggles
    QColor(0xf5, 0x9e, 0x0b), // amber         warnings (8.0:1)
    QColor(0xef, 0x44, 0x44), // red           errors (4.6:1)
    QColor(0x34, 0xd3, 0x99), // green         success (9.0:1)
    QColor(0x10, 0x13, 0x18), // inputBg       text fields, check boxes
    QColor(0x24, 0x2c, 0x39), // hoverBg       hovered buttons, rows and toggles
    QColor(0x1a, 0x1e, 0x26), // cardBg        secondary buttons
    QColor(0x0b, 0x0e, 0x13), // onAccent      text and tick marks on accent fills (7.8:1)
    QColor(0x7a, 0xb8, 0xff), // accentHover   hovered primary button (9.2:1 with onAccent)
    QColor(0x0a, 0x0c, 0x11), // surround      canvas around the previewed page
    QColor(0x3d, 0x47, 0x57), // scroll        scrollbar thumb, resting
    QColor(0x5f, 0x6d, 0x86), // scrollHover   scrollbar thumb hover, unchecked control borders (3.3:1)
};

const Theme::Colors kLight = {
    QColor(0xee, 0xf0, 0xf3), // windowBg
    QColor(0xdf, 0xe3, 0xea), // panelBg
    QColor(0xed, 0xf0, 0xf3), // panelAlt
    QColor(0xc6, 0xcd, 0xd7), // line
    QColor(0x17, 0x1b, 0x22), // text          13.4:1 on panelBg
    QColor(0x47, 0x51, 0x60), // textDim       secondary text, captions (6.2:1)
    QColor(0x5a, 0x64, 0x72), // textFaint     placeholders, hints, disabled (4.7:1)
    QColor(0x1f, 0x6f, 0xe0), // accent        3.7:1 on panelBg, 4.8:1 with onAccent
    QColor(0xcf, 0xdf, 0xf7), // accentSoft    selected rows, checked toggles
    QColor(0x8f, 0x56, 0x00), // amber         warnings (4.7:1)
    QColor(0xc2, 0x21, 0x21), // red           errors (4.6:1)
    QColor(0x04, 0x6a, 0x4d), // green         success (5.1:1)
    QColor(0xff, 0xff, 0xff), // inputBg       text fields, check boxes
    QColor(0xdf, 0xe8, 0xf6), // hoverBg       hovered buttons, rows and toggles
    QColor(0xff, 0xff, 0xff), // cardBg        secondary buttons
    QColor(0xff, 0xff, 0xff), // onAccent      text and tick marks on accent fills (4.8:1)
    QColor(0x18, 0x5f, 0xc4), // accentHover   hovered primary button (6.1:1 with onAccent)
    QColor(0xc9, 0xcf, 0xd8), // surround      canvas around the previewed page
    QColor(0xa7, 0xb1, 0xbe), // scroll        scrollbar thumb, resting
    QColor(0x74, 0x80, 0x8f), // scrollHover   scrollbar thumb hover, unchecked control borders (3.1:1)
};

QString buildStyleSheet(const Theme::Colors &c, bool dark) {
    return QStringLiteral(R"(* { outline: none; }
QMainWindow, QDialog { background: %WIN%; color: %TEXT%; }
QWidget { color: %TEXT%; font-size: 12px; }
QToolTip { background: %ALT%; color: %TEXT%; border: 1px solid %LINE%; padding: 4px 6px; }
QToolBar { background: %WIN%; border: none; spacing: 2px; padding: 5px 8px; }
QToolBar::separator { width: 1px; background: %LINE%; margin: 4px 6px; }
QToolBar QToolButton { color: %TEXT%; font-weight: 500; padding: 5px 10px; }
QStatusBar { background: %WIN%; color: %DIM%; border-top: 1px solid %LINE%; }
QStatusBar QLabel { color: %DIM%; padding: 0 8px; font-size: 11px; }
QSplitter::handle { background: %LINE%; }
QSplitter::handle:horizontal { width: 1px; }
QSplitter::handle:vertical { height: 1px; }
QLineEdit, QSpinBox, QDoubleSpinBox, QPlainTextEdit, QTextEdit, QComboBox {
    background: %INPUT%; color: %TEXT%; border: 1px solid %LINE%; border-radius: 6px;
    padding: 4px 8px; selection-background-color: %ACCENT%; selection-color: %ONACCENT%;
}
QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover, QPlainTextEdit:hover, QTextEdit:hover, QComboBox:hover { border-color: %SCROLLHOVER%; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus, QTextEdit:focus, QComboBox:focus { border: 1px solid %ACCENT%; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color: %FAINT%; }
QComboBox { padding-right: 26px; }
QComboBox::drop-down { subcontrol-origin: padding; subcontrol-position: center right; width: 24px; border: none; background: transparent; }
QComboBox::down-arrow { image: url(:/icons/chevron-down.png); width: 10px; height: 6px; }
QComboBox::down-arrow:on { image: url(:/icons/chevron-up.png); }
QComboBox QAbstractItemView {
    background: %PANEL%; color: %TEXT%; border: 1px solid %LINE%; border-radius: 6px;
    padding: 4px; outline: 0; selection-background-color: %ACCENTSOFT%; selection-color: %TEXT%;
}
QSpinBox, QDoubleSpinBox { padding-right: 24px; }
QSpinBox::up-button, QDoubleSpinBox::up-button {
    subcontrol-origin: border; subcontrol-position: top right; width: 20px; height: 13px;
    border: none; border-left: 1px solid %LINE%; border-top-right-radius: 6px; background: transparent;
}
QSpinBox::down-button, QDoubleSpinBox::down-button {
    subcontrol-origin: border; subcontrol-position: bottom right; width: 20px; height: 13px;
    border: none; border-left: 1px solid %LINE%; border-bottom-right-radius: 6px; background: transparent;
}
QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover { background: %HOVER%; }
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: url(:/icons/chevron-up.png); width: 8px; height: 5px; }
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: url(:/icons/chevron-down.png); width: 8px; height: 5px; }
QPushButton {
    background: %CARD%; color: %TEXT%; border: 1px solid %LINE%; border-radius: 7px;
    padding: 5px 12px; font-weight: 500;
}
QPushButton:hover { background: %HOVER%; border-color: %ACCENT%; }
QPushButton:focus { border: 1px solid %ACCENT%; }
QPushButton:pressed { background: %ACCENT%; color: %ONACCENT%; border-color: %ACCENT%; }
QPushButton:disabled { color: %FAINT%; border-color: %LINE%; background: transparent; }
QPushButton#primaryButton { background: %ACCENT%; color: %ONACCENT%; border: 1px solid %ACCENT%; font-weight: 600; }
QPushButton#primaryButton:hover { background: %ACCENTHOVER%; border-color: %ACCENTHOVER%; }
QPushButton#primaryButton:focus { border: 1px solid %TEXT%; }
QPushButton#primaryButton:pressed { background: %ACCENTHOVER%; border-color: %TEXT%; }
QPushButton#primaryButton:disabled { background: %CARD%; color: %FAINT%; border-color: %LINE%; }
QToolButton { background: transparent; color: %DIM%; border: 1px solid transparent; border-radius: 6px; padding: 4px 8px; }
QToolButton:hover { background: %HOVER%; color: %TEXT%; }
QToolButton:focus { border: 1px solid %ACCENT%; color: %TEXT%; }
QToolButton:pressed { background: %ACCENTSOFT%; color: %TEXT%; }
QToolButton:checked { background: %ACCENTSOFT%; color: %TEXT%; border-color: %ACCENT%; }
QToolButton:disabled { color: %FAINT%; }
QToolButton#disclosure { color: %DIM%; font-size: 11px; font-weight: 600; padding: 3px 4px; border: 1px solid transparent; }
QToolButton#disclosure:hover, QToolButton#disclosure:checked { color: %TEXT%; background: transparent; border-color: transparent; }
QToolButton#disclosure:focus { color: %TEXT%; border-color: %ACCENT%; }
QCheckBox, QRadioButton { spacing: 7px; color: %TEXT%; padding: 2px 0; }
QCheckBox:disabled, QRadioButton:disabled { color: %FAINT%; }
QCheckBox::indicator, QRadioButton::indicator { width: 14px; height: 14px; border: 1px solid %SCROLLHOVER%; background: %INPUT%; }
QCheckBox::indicator { border-radius: 4px; }
QRadioButton::indicator { border-radius: 8px; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover, QCheckBox::indicator:focus, QRadioButton::indicator:focus,
QCheckBox:focus::indicator, QRadioButton:focus::indicator { border-color: %ACCENT%; }
QCheckBox::indicator:checked { background: %ACCENT%; border-color: %ACCENT%; image: url(:/icons/check-%CHECK%.png); }
QRadioButton::indicator:checked { background: %ACCENT%; border-color: %ACCENT%; image: url(:/icons/radio-%CHECK%.png); }
QCheckBox::indicator:disabled, QRadioButton::indicator:disabled { border-color: %LINE%; background: %PANEL%; }
QTableWidget, QListWidget {
    background: %PANEL%; color: %TEXT%; border: 1px solid %LINE%; border-radius: 8px;
    padding: 2px; alternate-background-color: %ALT%; gridline-color: %LINE%;
}
QTableWidget:focus, QListWidget:focus { border: 1px solid %ACCENT%; }
QListWidget::item { padding: 5px 6px; border-radius: 5px; }
QListWidget::item:hover { background: %HOVER%; }
QListWidget::item:selected { background: %ACCENTSOFT%; color: %TEXT%; }
QTableWidget::item { padding: 4px 6px; }
QTableWidget::item:selected { background: %ACCENTSOFT%; color: %TEXT%; }
QHeaderView::section {
    background: %WIN%; color: %DIM%; border: none; border-bottom: 1px solid %LINE%;
    padding: 5px 8px; font-size: 10px; font-weight: 700; letter-spacing: 1px;
}
QTabWidget::pane { border: none; background: %PANEL%; }
QTabBar::tab {
    background: transparent; color: %DIM%; padding: 7px 12px; margin-right: 2px;
    border: none; border-bottom: 2px solid transparent; font-size: 11px; font-weight: 600;
}
QTabBar::tab:hover { color: %TEXT%; background: %HOVER%; border-top-left-radius: 6px; border-top-right-radius: 6px; }
QTabBar::tab:focus { color: %TEXT%; }
QTabBar::tab:selected { color: %TEXT%; border-bottom: 2px solid %ACCENT%; border-top-left-radius: 0; border-top-right-radius: 0; }
QGroupBox {
    border: 1px solid %LINE%; border-radius: 8px; margin-top: 14px; padding: 12px 10px 10px 10px;
    font-size: 10px; font-weight: 700; color: %DIM%;
}
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; letter-spacing: 1px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: %SCROLL%; border-radius: 3px; min-height: 28px; margin: 0 1px; }
QScrollBar::handle:vertical:hover { background: %SCROLLHOVER%; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: %SCROLL%; border-radius: 3px; min-width: 28px; margin: 1px 0; }
QScrollBar::handle:horizontal:hover { background: %SCROLLHOVER%; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QFrame#rule { background: %LINE%; border: none; max-height: 1px; min-height: 1px; }
QLabel#sectionLabel { color: %DIM%; font-size: 10px; font-weight: 700; letter-spacing: 1px; }
QLabel#bookTitle { font-size: 17px; font-weight: 700; color: %TEXT%; }
QLabel#bookAuthor { font-size: 12px; color: %DIM%; }
QLabel#bookPath { font-size: 10px; color: %FAINT%; }
QLabel#metaKey { color: %DIM%; font-size: 11px; }
QLabel#metaValue { color: %TEXT%; font-size: 11px; font-weight: 600; }
QLabel#hint { color: %DIM%; font-size: 11px; }
QLabel#okText { color: %GREEN%; font-weight: 600; }
QLabel#warnText { color: %AMBER%; font-weight: 600; }
QLabel#errorText { color: %RED%; font-weight: 600; }
QPlainTextEdit#log { font-family: "Cascadia Mono", "Consolas", monospace; font-size: 11px; }
QPlainTextEdit#overview { font-family: "Cascadia Mono", "Consolas", monospace; font-size: 11px; }
QWidget#leftPanel { background: %WIN%; }
QWidget#tabPage { background: %PANEL%; }
QScrollArea#previewScroll { background: %SURROUND%; border: 1px solid %LINE%; border-radius: 8px; }
QScrollArea#previewScroll > QWidget > QWidget { background: %SURROUND%; border-radius: 7px; }
QLabel#pageView { color: %DIM%; font-size: 12px; background: transparent; }
)")
        .replace(QStringLiteral("%ACCENTSOFT%"), c.accentSoft.name())
        .replace(QStringLiteral("%ACCENTHOVER%"), c.accentHover.name())
        .replace(QStringLiteral("%SCROLLHOVER%"), c.scrollHover.name())
        .replace(QStringLiteral("%SURROUND%"), c.surround.name())
        .replace(QStringLiteral("%ONACCENT%"), c.onAccent.name())
        .replace(QStringLiteral("%SCROLL%"), c.scroll.name())
        .replace(QStringLiteral("%ACCENT%"), c.accent.name())
        .replace(QStringLiteral("%CHECK%"), dark ? QStringLiteral("dark") : QStringLiteral("light"))
        .replace(QStringLiteral("%WIN%"), c.windowBg.name())
        .replace(QStringLiteral("%PANEL%"), c.panelBg.name())
        .replace(QStringLiteral("%ALT%"), c.panelAlt.name())
        .replace(QStringLiteral("%LINE%"), c.line.name())
        .replace(QStringLiteral("%TEXT%"), c.text.name())
        .replace(QStringLiteral("%DIM%"), c.textDim.name())
        .replace(QStringLiteral("%FAINT%"), c.textFaint.name())
        .replace(QStringLiteral("%INPUT%"), c.inputBg.name())
        .replace(QStringLiteral("%HOVER%"), c.hoverBg.name())
        .replace(QStringLiteral("%CARD%"), c.cardBg.name())
        .replace(QStringLiteral("%GREEN%"), c.green.name())
        .replace(QStringLiteral("%AMBER%"), c.amber.name())
        .replace(QStringLiteral("%RED%"), c.red.name());
}

} // namespace

namespace Theme {

bool isDark() { return g_dark; }

const Colors &colors() { return g_dark ? kDark : kLight; }

void apply(QApplication &app, bool dark) {
    g_dark = dark;
    const Colors &c = colors();
    if (QStyle *fusion = QStyleFactory::create(QStringLiteral("Fusion"))) {
        app.setStyle(fusion);
    }
    QPalette palette;
    palette.setColor(QPalette::Window, c.windowBg);
    palette.setColor(QPalette::WindowText, c.text);
    palette.setColor(QPalette::Base, c.inputBg);
    palette.setColor(QPalette::AlternateBase, c.panelAlt);
    palette.setColor(QPalette::Text, c.text);
    palette.setColor(QPalette::Button, c.cardBg);
    palette.setColor(QPalette::ButtonText, c.text);
    palette.setColor(QPalette::Highlight, c.accent);
    palette.setColor(QPalette::HighlightedText, c.onAccent);
    palette.setColor(QPalette::ToolTipBase, c.panelAlt);
    palette.setColor(QPalette::ToolTipText, c.text);
    palette.setColor(QPalette::PlaceholderText, c.textFaint);
    palette.setColor(QPalette::Disabled, QPalette::Text, c.textFaint);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, c.textFaint);
    app.setPalette(palette);

    QFont font(QStringLiteral("Segoe UI"));
    font.setPixelSize(12);
    app.setFont(font);
    app.setStyleSheet(buildStyleSheet(c, dark));
}

} // namespace Theme
