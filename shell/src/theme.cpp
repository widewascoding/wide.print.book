#include "theme.h"

#include <QApplication>
#include <QFont>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>

namespace {

bool g_dark = true;

const Theme::Colors kDark = {
    QColor(0x0e, 0x10, 0x14), // windowBg
    QColor(0x16, 0x19, 0x1f), // panelBg
    QColor(0x1b, 0x1f, 0x27), // panelAlt
    QColor(0x2c, 0x33, 0x40), // line
    QColor(0xf2, 0xf4, 0xf8), // text
    QColor(0x97, 0xa1, 0xb2), // textDim
    QColor(0x5c, 0x66, 0x76), // textFaint
    QColor(0x5e, 0xa8, 0xff), // accent
    QColor(0x2a, 0x49, 0x74), // accentSoft
    QColor(0xf5, 0x9e, 0x0b), // amber
    QColor(0xef, 0x44, 0x44), // red
    QColor(0x34, 0xd3, 0x99), // green
    QColor(0x10, 0x13, 0x18), // inputBg
    QColor(0x24, 0x2c, 0x39), // hoverBg
    QColor(0x1a, 0x1e, 0x26), // cardBg
};

const Theme::Colors kLight = {
    QColor(0xee, 0xf0, 0xf3),
    QColor(0xf7, 0xf8, 0xfa),
    QColor(0xed, 0xef, 0xf3),
    QColor(0xd2, 0xd7, 0xde),
    QColor(0x17, 0x1b, 0x22),
    QColor(0x5c, 0x65, 0x73),
    QColor(0x98, 0xa1, 0xad),
    QColor(0x1f, 0x6f, 0xe0),
    QColor(0xcf, 0xdf, 0xf7),
    QColor(0xc9, 0x7c, 0x00),
    QColor(0xdc, 0x26, 0x26),
    QColor(0x0e, 0x9f, 0x6e),
    QColor(0xff, 0xff, 0xff),
    QColor(0xdf, 0xe8, 0xf6),
    QColor(0xff, 0xff, 0xff),
};

QString buildStyleSheet(const Theme::Colors &c, bool dark) {
    const QString win = c.windowBg.name();
    const QString panel = dark ? QStringLiteral("#171b22") : QStringLiteral("#dfe3ea");
    const QString alt = c.panelAlt.name();
    const QString line = c.line.name();
    const QString text = c.text.name();
    const QString dim = c.textDim.name();
    const QString accent = c.accent.name();
    const QString input = c.inputBg.name();
    const QString hover = c.hoverBg.name();
    const QString card = c.cardBg.name();
    return QStringLiteral(R"(
* { outline: none; }
QMainWindow, QDialog { background: %WIN%; color: %TEXT%; }
QWidget { color: %TEXT%; font-size: 12px; }
QToolBar { background: %WIN%; border: none; spacing: 4px; padding: 5px 8px; }
QToolBar::separator { width: 1px; background: %LINE%; margin: 4px 6px; }
QStatusBar { background: %WIN%; color: %DIM%; border-top: 1px solid %LINE%; }
QStatusBar QLabel { color: %DIM%; padding: 0 8px; font-size: 11px; }
QSplitter::handle { background: %LINE%; }
QSplitter::handle:horizontal { width: 1px; }
QSplitter::handle:vertical { height: 1px; }
QLineEdit, QSpinBox, QDoubleSpinBox, QPlainTextEdit, QTextEdit, QComboBox {
    background: %INPUT%; color: %TEXT%; border: 1px solid %LINE%; border-radius: 6px;
    padding: 4px 8px; selection-background-color: %ACCENT%; selection-color: #0b0e13;
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus, QComboBox:focus { border: 1px solid %ACCENT%; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color: %FAINT%; }
QComboBox::drop-down { border: none; width: 18px; }
QComboBox QAbstractItemView { background: %PANEL%; border: 1px solid %LINE%; selection-background-color: %HOVER%; }
QPushButton {
    background: %CARD%; color: %TEXT%; border: 1px solid %LINE%; border-radius: 7px;
    padding: 5px 12px; font-weight: 500;
}
QPushButton:hover { background: %HOVER%; border-color: %ACCENT%; }
QPushButton:pressed { background: %ACCENT%; color: #0b0e13; }
QPushButton:disabled { color: %FAINT%; border-color: %LINE%; background: transparent; }
QPushButton#primaryButton { background: %ACCENT%; color: #081018; border: 1px solid %ACCENT%; font-weight: 600; }
QPushButton#primaryButton:hover { background: #7ab8ff; }
QToolButton { background: transparent; color: %DIM%; border: 1px solid transparent; border-radius: 6px; padding: 4px 8px; }
QToolButton:hover { background: %HOVER%; color: %TEXT%; }
QToolButton:checked { background: %ACCENTSOFT%; color: %TEXT%; border-color: %ACCENT%; }
QToolButton#disclosure { color: %DIM%; font-size: 11px; font-weight: 600; padding: 3px 4px; }
QToolButton#disclosure:hover, QToolButton#disclosure:checked { color: %TEXT%; background: transparent; border-color: transparent; }
QTableWidget, QListWidget {
    background: %PANEL%; color: %TEXT%; border: 1px solid %LINE%; border-radius: 8px;
    padding: 2px; alternate-background-color: %ALT%; gridline-color: %LINE%;
}
QListWidget::item { padding: 4px 6px; border-radius: 5px; }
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
QTabBar::tab:hover { color: %TEXT%; }
QTabBar::tab:selected { color: %TEXT%; border-bottom: 2px solid %ACCENT%; }
QGroupBox {
    border: 1px solid %LINE%; border-radius: 8px; margin-top: 14px; padding: 12px 10px 10px 10px;
    font-size: 10px; font-weight: 700; color: %DIM%;
}
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; letter-spacing: 1px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: %PANEL%; border-radius: 4px; min-height: 24px; }
QScrollBar::handle:vertical:hover { background: %LINE%; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: %PANEL%; border-radius: 4px; min-width: 24px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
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
QLabel#pageView { color: %FAINT%; font-size: 12px; background: transparent; }
)")
        .replace(QStringLiteral("%WIN%"), win)
        .replace(QStringLiteral("%PANEL%"), panel)
        .replace(QStringLiteral("%ALT%"), alt)
        .replace(QStringLiteral("%LINE%"), line)
        .replace(QStringLiteral("%TEXT%"), text)
        .replace(QStringLiteral("%DIM%"), dim)
        .replace(QStringLiteral("%FAINT%"), c.textFaint.name())
        .replace(QStringLiteral("%ACCENTSOFT%"), c.accentSoft.name())
        .replace(QStringLiteral("%ACCENT%"), accent)
        .replace(QStringLiteral("%INPUT%"), input)
        .replace(QStringLiteral("%HOVER%"), hover)
        .replace(QStringLiteral("%CARD%"), card)
        .replace(QStringLiteral("%SURROUND%"), dark ? QStringLiteral("#0a0c11") : QStringLiteral("#c9cfd8"))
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
    palette.setColor(QPalette::HighlightedText, QColor(0x08, 0x10, 0x18));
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
