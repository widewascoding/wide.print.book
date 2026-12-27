#include "mainwindow.h"
#include "theme.h"

#include "printassistant.h"

#include <QAction>
#include <QApplication>
#include <QBrush>
#include <QBuffer>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QJsonArray>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPrintDialog>
#include <QPrinter>
#include <QPrinterInfo>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextStream>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <tuple>

namespace {

QString formatBytes(qint64 n) {
    if (n >= 1048576) return QString::number(n / 1048576.0, 'f', 1) + QStringLiteral(" MB");
    if (n >= 1024) return QString::number((n + 512) / 1024) + QStringLiteral(" KB");
    return QString::number(n) + QStringLiteral(" B");
}

QString compactNumber(qint64 n) {
    const QString s = QString::number(n);
    QString out;
    for (int i = 0; i < s.size(); ++i) {
        if (i > 0 && (s.size() - i) % 3 == 0) out += QLatin1Char(',');
        out += s.at(i);
    }
    return out;
}

QLabel *keyLabel(const QString &text) {
    auto *l = new QLabel(text);
    l->setObjectName(QStringLiteral("metaKey"));
    return l;
}

QLabel *valueLabel(const QString &text = QStringLiteral("—")) {
    auto *l = new QLabel(text);
    l->setObjectName(QStringLiteral("metaValue"));
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setWordWrap(true);
    return l;
}

QDoubleSpinBox *mmSpin(double value, double max = 60.0) {
    auto *s = new QDoubleSpinBox;
    s->setRange(0.0, max);
    s->setDecimals(1);
    s->setSingleStep(0.5);
    s->setSuffix(QStringLiteral(" mm"));
    s->setValue(value);
    s->setMinimumWidth(86);
    return s;
}

QTableWidget *makeTable(const QStringList &headers) {
    auto *t = new QTableWidget(0, headers.size());
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->setVisible(false);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setAlternatingRowColors(true);
    t->setShowGrid(false);
    t->setWordWrap(true);
    return t;
}

QTableWidgetItem *cell(const QString &text, Qt::Alignment align = Qt::AlignLeft | Qt::AlignVCenter) {
    auto *it = new QTableWidgetItem(text);
    it->setTextAlignment(align);
    return it;
}

QLineEdit *lineEdit(const QString &placeholder, const QString &initial = QString()) {
    auto *e = new QLineEdit(initial);
    e->setPlaceholderText(placeholder);
    e->setClearButtonEnabled(true);
    return e;
}

/// One named layout recipe. Choosing it fills the layout controls; editing any control after that
/// switches the preset combo to "Custom" without losing the values.
struct LayoutPreset {
    const char *key;
    const char *label;
    const char *size; // trim-size id from the "Preset" combo, or "__custom__" with w/h
    double w, h;
    double inside, outside, top, bottom, bleed;
    double fontPt, lineHeight;
    const char *align;
    int fontIndex;
    const char *chapters;
    bool indent;
};

const QVector<LayoutPreset> &layoutPresets() {
    static const QVector<LayoutPreset> list{
        {"a5-paperback", "A5 paperback (default)", "A5", 148.0, 210.0, 18.0, 15.0, 18.0, 20.0, 0.0, 11.0, 1.50, "justify", 0, "h1", true},
        {"a5-large-print", "Large print A5", "A5", 148.0, 210.0, 18.0, 15.0, 18.0, 20.0, 0.0, 15.0, 1.60, "justify", 0, "h1", true},
        {"a6-pocket", "Pocket A6", "A6", 105.0, 148.0, 14.0, 11.0, 14.0, 16.0, 0.0, 9.5, 1.45, "justify", 0, "h1", true},
        {"trade-6x9", "Trade paperback 6 × 9 in", "US-Trade", 152.4, 228.6, 19.0, 16.0, 18.0, 20.0, 0.0, 11.0, 1.50, "justify", 0, "h1", true},
        {"manuscript-letter", "Manuscript (Letter, double-spaced)", "Letter", 215.9, 279.4, 25.4, 25.4, 25.4, 25.4, 0.0, 12.0, 2.00, "left", 5, "h1", true},
    };
    return list;
}

const LayoutPreset *findPreset(const QString &key) {
    for (const LayoutPreset &p : layoutPresets()) {
        if (key == QLatin1String(p.key)) return &p;
    }
    return nullptr;
}

} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("wide.print.book"));
    setMinimumSize(1000, 640);
    resize(1220, 820);
    setAcceptDrops(true);

    // A short toolbar: open / convert / print PDF on the left; Activity log and theme on the right.
    // The details (book facts, warnings, activity log) stay folded away until asked for.
    auto *toolbar = addToolBar(QStringLiteral("Main"));
    toolbar->setMovable(false);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_openAct = toolbar->addAction(QStringLiteral("Open EPUB…"));
    m_openAct->setShortcut(QKeySequence::Open);
    m_importPdfAct = toolbar->addAction(QStringLiteral("Convert PDF to EPUB…"));
    m_importPdfAct->setToolTip(QStringLiteral("Turn a PDF into a reflowable EPUB copy and open it in the reader (the PDF itself is not changed)"));
    m_printPdfAct = toolbar->addAction(QStringLiteral("Print PDF…"));
    m_printPdfAct->setToolTip(QStringLiteral("Print a PDF as it is — no EPUB is made and the PDF is only read"));
    // Spell check lives in its own tab; F5 runs it from anywhere (shortcut added below).
    m_spellAct = new QAction(QStringLiteral("Spell check"), this);
    m_spellAct->setShortcut(QKeySequence(Qt::Key_F5));
    connect(m_openAct, &QAction::triggered, this, &MainWindow::chooseBook);
    connect(m_importPdfAct, &QAction::triggered, this, &MainWindow::chooseImportPdf);
    connect(m_printPdfAct, &QAction::triggered, this, &MainWindow::choosePrintPdf);
    connect(m_spellAct, &QAction::triggered, this, &MainWindow::runSpellcheck);

    auto *spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);
    m_activityAct = toolbar->addAction(QStringLiteral("Activity"));
    m_activityAct->setCheckable(true);
    m_activityAct->setToolTip(QStringLiteral("Show or hide the activity log (opened books, checks and exports)"));
    connect(m_activityAct, &QAction::toggled, this, [this](bool on) {
        if (m_logPane) m_logPane->setVisible(on);
    });
    m_themeAct = toolbar->addAction(QStringLiteral("Light theme"));
    m_themeAct->setCheckable(true);
    connect(m_themeAct, &QAction::triggered, this, &MainWindow::toggleTheme);

    auto *central = new QWidget;
    auto *outer = new QVBoxLayout(central);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *vsplit = new QSplitter(Qt::Vertical);
    auto *mainRow = new QWidget;
    auto *rowLayout = new QHBoxLayout(mainRow);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(1);

    auto *left = buildLeftPanel();
    rowLayout->addWidget(left);

    auto *right = new QWidget;
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(8, 6, 8, 6);
    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(true);
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setSingleShot(true);
    m_refreshTimer->setInterval(140);
    connect(m_refreshTimer, &QTimer::timeout, this, &MainWindow::refreshPreviewNow);
    m_tabs->addTab(buildOverviewTab(), QStringLiteral("Overview"));
    m_tabs->addTab(buildPreviewTab(), QStringLiteral("Preview"));
    m_tabs->addTab(buildSpellTab(), QStringLiteral("Spell check"));
    m_tabs->addTab(buildValidateTab(), QStringLiteral("Validate"));
    m_tabs->addTab(buildLayoutTab(), QStringLiteral("A5 layout && print")); // && = literal & (a single & would make "p" a mnemonic)
    rightLayout->addWidget(m_tabs);
    rowLayout->addWidget(right, 1);
    vsplit->addWidget(mainRow);

    // Activity log: hidden until the "Activity" button in the toolbar switches it on.
    m_logPane = new QWidget;
    auto *logLayout = new QVBoxLayout(m_logPane);
    logLayout->setContentsMargins(10, 4, 10, 6);
    auto *logTitle = new QLabel(QStringLiteral("ACTIVITY"));
    logTitle->setObjectName(QStringLiteral("sectionLabel"));
    logLayout->addWidget(logTitle);
    m_log = new QPlainTextEdit;
    m_log->setObjectName(QStringLiteral("log"));
    m_log->setReadOnly(true);
    m_log->setMaximumHeight(118);
    m_log->setPlaceholderText(QStringLiteral("Opened books, spell checks and exports are logged here."));
    logLayout->addWidget(m_log);
    m_logPane->setVisible(false);
    vsplit->addWidget(m_logPane);
    vsplit->setStretchFactor(0, 1);
    outer->addWidget(vsplit);
    setCentralWidget(central);

    // Keyboard shortcuts (window-wide actions; the preview's own page keys live in eventFilter)
    m_printAct = new QAction(QStringLiteral("Print…"), this);
    m_printAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_P));
    connect(m_printAct, &QAction::triggered, this, &MainWindow::choosePrint);
    m_savePdfAct = new QAction(QStringLiteral("Save PDF…"), this);
    m_savePdfAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    connect(m_savePdfAct, &QAction::triggered, this, &MainWindow::chooseSavePdf);
    m_findAct = new QAction(QStringLiteral("Find in book"), this);
    m_findAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F));
    connect(m_findAct, &QAction::triggered, this, [this] {
        m_tabs->setCurrentIndex(1);
        m_findEdit->setFocus(Qt::ShortcutFocusReason);
        m_findEdit->selectAll();
    });
    for (QAction *a : {m_printAct, m_savePdfAct, m_findAct, m_spellAct}) {
        a->setShortcutContext(Qt::WindowShortcut);
        addAction(a);
    }
    for (int i = 0; i < m_tabs->count() && i < 5; ++i) {
        auto *a = new QAction(QStringLiteral("Go to tab %1").arg(i + 1), this);
        a->setShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)));
        a->setShortcutContext(Qt::WindowShortcut);
        connect(a, &QAction::triggered, this, [this, i] { m_tabs->setCurrentIndex(i); });
        addAction(a);
        m_tabActs.append(a);
    }

    loadSettings();
    statusBar()->showMessage(QStringLiteral("Open an EPUB or import a PDF you own to begin."));
    setBookLoaded(false);
}

void MainWindow::setThemeDark(bool dark) {
    Theme::apply(*qApp, dark);
    if (m_themeAct) {
        m_themeAct->setChecked(!dark);
        m_themeAct->setText(dark ? QStringLiteral("Light theme") : QStringLiteral("Dark theme"));
    }
    if (!m_lastValidation.isEmpty()) fillValidation(m_lastValidation);
    if (!m_report.isEmpty()) fillWarnings(m_report.value(QStringLiteral("warnings")).toArray());
    fillRecentList(); // placeholder and missing-book colours follow the theme
    if (m_pages.hasPages()) renderPreviewPage(); // paper colour follows the theme
}

// ---- panels ---------------------------------------------------------------

QWidget *MainWindow::buildLeftPanel() {
    auto *panel = new QWidget;
    panel->setObjectName(QStringLiteral("leftPanel"));
    panel->setFixedWidth(288);
    auto *v = new QVBoxLayout(panel);
    v->setContentsMargins(16, 14, 16, 12);
    v->setSpacing(6);

    // Only the title and author are shown at first; the path, book facts and warnings are folded
    // away behind "Book details" so the window is not crowded.
    m_titleLabel = new QLabel(QStringLiteral("No book open"));
    m_titleLabel->setObjectName(QStringLiteral("bookTitle"));
    m_titleLabel->setWordWrap(true);
    m_authorLabel = new QLabel(QStringLiteral("Open an EPUB or import a PDF you own, or drop one here."));
    m_authorLabel->setObjectName(QStringLiteral("bookAuthor"));
    m_authorLabel->setWordWrap(true);
    v->addWidget(m_titleLabel);
    v->addWidget(m_authorLabel);
    v->addSpacing(4);

    m_detailsToggle = new QToolButton;
    m_detailsToggle->setObjectName(QStringLiteral("disclosure"));
    m_detailsToggle->setCheckable(true);
    m_detailsToggle->setAutoRaise(true);
    m_detailsToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_detailsToggle->setArrowType(Qt::RightArrow);
    m_detailsToggle->setText(QStringLiteral("Book details"));
    m_detailsToggle->setToolTip(QStringLiteral("Show the file path, book facts and warnings"));
    connect(m_detailsToggle, &QToolButton::toggled, this, [this](bool on) {
        m_detailsToggle->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        m_detailsBox->setVisible(on);
    });
    v->addWidget(m_detailsToggle, 0, Qt::AlignLeft);

    m_detailsBox = new QWidget;
    auto *dv = new QVBoxLayout(m_detailsBox);
    dv->setContentsMargins(0, 0, 0, 0);
    dv->setSpacing(6);
    m_pathLabel = new QLabel;
    m_pathLabel->setObjectName(QStringLiteral("bookPath"));
    m_pathLabel->setWordWrap(true);
    dv->addWidget(m_pathLabel);

    auto *line = new QFrame;
    line->setObjectName(QStringLiteral("rule"));
    line->setFrameShape(QFrame::NoFrame);
    line->setFixedHeight(1);
    dv->addSpacing(2);
    dv->addWidget(line);

    auto *section = new QLabel(QStringLiteral("BOOK"));
    section->setObjectName(QStringLiteral("sectionLabel"));
    dv->addWidget(section);
    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(5);
    const QList<QPair<QString, QLabel **>> rows{
        {QStringLiteral("Language"), &m_vLang},
        {QStringLiteral("EPUB version"), &m_vVersion},
        {QStringLiteral("File size"), &m_vSize},
        {QStringLiteral("Spine"), &m_vSpine},
        {QStringLiteral("Words"), &m_vWords},
        {QStringLiteral("Images"), &m_vImages},
        {QStringLiteral("Contents"), &m_vToc},
        {QStringLiteral("mimetype"), &m_vMime},
    };
    int r = 0;
    for (const auto &entry : rows) {
        grid->addWidget(keyLabel(entry.first), r, 0);
        *entry.second = valueLabel();
        grid->addWidget(*entry.second, r, 1);
        ++r;
    }
    grid->setColumnStretch(1, 1);
    dv->addLayout(grid);

    auto *warnTitle = new QLabel(QStringLiteral("WARNINGS"));
    warnTitle->setObjectName(QStringLiteral("sectionLabel"));
    dv->addSpacing(6);
    dv->addWidget(warnTitle);
    m_warnList = new QListWidget;
    m_warnList->setSelectionMode(QAbstractItemView::NoSelection);
    m_warnList->setFocusPolicy(Qt::NoFocus);
    m_warnList->setStyleSheet(QStringLiteral("QListWidget { background: transparent; border: none; padding: 0; } QListWidget::item { padding: 3px 0; }"));
    m_warnList->setWordWrap(true);
    m_warnList->setMinimumHeight(56);
    m_warnList->setMaximumHeight(132);
    dv->addWidget(m_warnList);

    m_detailsBox->setVisible(false);
    v->addWidget(m_detailsBox);

    auto *recentTitle = new QLabel(QStringLiteral("RECENT BOOKS"));
    recentTitle->setObjectName(QStringLiteral("sectionLabel"));
    v->addSpacing(8);
    v->addWidget(recentTitle);
    m_recentList = new QListWidget;
    m_recentList->setObjectName(QStringLiteral("recentList"));
    m_recentList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_recentList->setFocusPolicy(Qt::NoFocus);
    m_recentList->setWordWrap(true);
    m_recentList->setToolTip(QStringLiteral("Books opened recently — click one to open it again"));
    // The list hugs its entries (see fillRecentList) instead of stretching into a tall empty box.
    v->addWidget(m_recentList, 0);
    v->addStretch(1);
    connect(m_recentList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const QString path = item ? item->data(Qt::UserRole).toString() : QString();
        if (!path.isEmpty()) openBookAsync(path);
    });
    fillRecentList();
    return panel;
}

QWidget *MainWindow::buildOverviewTab() {
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("tabPage"));
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(8, 10, 6, 8);
    v->setSpacing(8);
    auto *hint = new QLabel(QStringLiteral("Structure report written by the Rust host: metadata, archive inventory, spine word counts and warnings."));
    hint->setObjectName(QStringLiteral("hint"));
    hint->setWordWrap(true);
    v->addWidget(hint);

    // --- metadata editor + table-of-contents rebuild ---------------------------
    auto *editBox = new QGroupBox(QStringLiteral("METADATA  ·  TABLE OF CONTENTS"));
    auto *eg = new QGridLayout(editBox);
    eg->setHorizontalSpacing(8);
    eg->setVerticalSpacing(6);
    m_metaTitle = lineEdit(QStringLiteral("dc:title"));
    m_metaCreator = lineEdit(QStringLiteral("dc:creator (author)"));
    m_metaLanguage = lineEdit(QStringLiteral("dc:language, e.g. en"));
    m_metaPublisher = lineEdit(QStringLiteral("dc:publisher"));
    m_metaDescription = lineEdit(QStringLiteral("dc:description"));
    m_metaRights = lineEdit(QStringLiteral("dc:rights, e.g. © 2026 …"));
    m_metaSaveBtn = new QPushButton(QStringLiteral("Save metadata to copy…"));
    m_metaSaveBtn->setToolTip(QStringLiteral("Write the edited metadata into a new EPUB — the open book stays untouched"));
    eg->addWidget(keyLabel(QStringLiteral("Title")), 0, 0);
    eg->addWidget(m_metaTitle, 0, 1);
    eg->addWidget(keyLabel(QStringLiteral("Author")), 0, 2);
    eg->addWidget(m_metaCreator, 0, 3);
    eg->addWidget(keyLabel(QStringLiteral("Language")), 1, 0);
    eg->addWidget(m_metaLanguage, 1, 1);
    eg->addWidget(keyLabel(QStringLiteral("Publisher")), 1, 2);
    eg->addWidget(m_metaPublisher, 1, 3);
    eg->addWidget(keyLabel(QStringLiteral("Description")), 2, 0);
    eg->addWidget(m_metaDescription, 2, 1, 1, 3);
    eg->addWidget(keyLabel(QStringLiteral("Rights")), 3, 0);
    eg->addWidget(m_metaRights, 3, 1, 1, 3);
    m_tocLevel = new QSpinBox;
    m_tocLevel->setRange(1, 6);
    m_tocLevel->setValue(3);
    m_tocLevel->setToolTip(QStringLiteral("Deepest heading level listed in the table of contents (h1–h6)"));
    m_tocRebuildBtn = new QPushButton(QStringLiteral("Rebuild table of contents…"));
    m_tocRebuildBtn->setToolTip(QStringLiteral("Regenerate the EPUB 3 navigation from the headings (h1–h6) of the spine and save it as a new copy"));
    auto *editActions = new QHBoxLayout;
    editActions->setSpacing(6);
    editActions->addWidget(m_metaSaveBtn);
    editActions->addStretch(1);
    editActions->addWidget(keyLabel(QStringLiteral("Headings to h")));
    editActions->addWidget(m_tocLevel);
    editActions->addWidget(m_tocRebuildBtn);
    eg->addLayout(editActions, 4, 0, 1, 4);
    eg->setColumnStretch(1, 1);
    eg->setColumnStretch(3, 1);
    v->addWidget(editBox);
    connect(m_metaSaveBtn, &QPushButton::clicked, this, &MainWindow::chooseSaveMetadataCopy);
    connect(m_tocRebuildBtn, &QPushButton::clicked, this, &MainWindow::chooseRebuildToc);

    m_overview = new QPlainTextEdit;
    m_overview->setObjectName(QStringLiteral("overview"));
    m_overview->setReadOnly(true);
    m_overview->setPlaceholderText(QStringLiteral("No book open."));
    m_overview->setLineWrapMode(QPlainTextEdit::NoWrap);
    v->addWidget(m_overview, 1);
    return page;
}

QWidget *MainWindow::buildPreviewTab() {
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("tabPage"));
    m_previewPage = page;
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(8, 10, 6, 8);
    v->setSpacing(8);

    // --- page navigation + print actions -------------------------------------
    auto *bar = new QHBoxLayout;
    bar->setSpacing(6);
    m_prevBtn = new QPushButton(QStringLiteral("‹ Prev"));
    m_prevBtn->setToolTip(QStringLiteral("Previous page"));
    m_nextBtn = new QPushButton(QStringLiteral("Next ›"));
    m_nextBtn->setToolTip(QStringLiteral("Next page"));
    m_pageSpin = new QSpinBox;
    m_pageSpin->setRange(1, 1);
    m_pageSpin->setMinimumWidth(62);
    m_pageSpin->setToolTip(QStringLiteral("Jump to page"));
    m_pageSpin->setKeyboardTracking(false);
    m_pageOfLabel = new QLabel(QStringLiteral("of 0"));
    m_pageOfLabel->setObjectName(QStringLiteral("hint"));
    m_pageInfo = new QLabel(QStringLiteral("Open an EPUB to preview it page by page."));
    m_pageInfo->setObjectName(QStringLiteral("hint"));
    m_pageInfo->setWordWrap(false);
    m_pageInfo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_zoomCombo = new QComboBox;
    m_zoomCombo->addItem(QStringLiteral("Fit page"), QStringLiteral("fit"));
    m_zoomCombo->addItem(QStringLiteral("Fit width"), QStringLiteral("width"));
    m_zoomCombo->addItem(QStringLiteral("75%"), QStringLiteral("75"));
    m_zoomCombo->addItem(QStringLiteral("100%"), QStringLiteral("100"));
    m_zoomCombo->addItem(QStringLiteral("125%"), QStringLiteral("125"));
    m_zoomCombo->addItem(QStringLiteral("150%"), QStringLiteral("150"));
    m_zoomCombo->setToolTip(QStringLiteral("Preview zoom (100% = A5 page shown at 96 dpi; use the scroll bars when the page is larger than the pane)"));
    m_savePdfBtn = new QPushButton(QStringLiteral("Save PDF…"));
    m_savePdfBtn->setToolTip(QStringLiteral("Write a PDF with the layout and print settings below (built in, no browser needed)"));
    m_printBtn = new QPushButton(QStringLiteral("Print…"));
    m_printBtn->setObjectName(QStringLiteral("primaryButton"));
    m_printBtn->setToolTip(QStringLiteral("Print assistant: single or double-sided printing, all / odd / even / specific pages, pages to leave out and a test print"));
    bar->addWidget(m_prevBtn);
    bar->addWidget(m_pageSpin);
    bar->addWidget(m_pageOfLabel);
    bar->addWidget(m_nextBtn);
    bar->addSpacing(6);
    bar->addWidget(m_pageInfo, 1);
    bar->addWidget(m_zoomCombo);
    bar->addWidget(m_savePdfBtn);
    bar->addWidget(m_printBtn);
    v->addLayout(bar);

    // --- chapter jump + view mode ----------------------------------------------
    auto *navRow = new QHBoxLayout;
    navRow->setSpacing(6);
    m_chapterCombo = new QComboBox;
    m_chapterCombo->setObjectName(QStringLiteral("chapterCombo"));
    m_chapterCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_chapterCombo->setMinimumContentsLength(18);
    m_chapterCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_chapterCombo->setToolTip(QStringLiteral("Jump to a chapter"));
    m_viewCombo = new QComboBox;
    m_viewCombo->addItem(QStringLiteral("Single page"), QStringLiteral("single"));
    m_viewCombo->addItem(QStringLiteral("Two-page spread"), QStringLiteral("spread"));
    m_viewCombo->addItem(QStringLiteral("Scroll all pages"), QStringLiteral("scroll"));
    m_viewCombo->setToolTip(QStringLiteral("How pages are shown: one sheet, facing pages (first page alone on the right), or every page stacked in one scroll"));
    navRow->addWidget(keyLabel(QStringLiteral("Chapter")), 0);
    navRow->addWidget(m_chapterCombo, 1);
    navRow->addWidget(keyLabel(QStringLiteral("View")), 0);
    navRow->addWidget(m_viewCombo, 0);
    v->addLayout(navRow);

    // --- find in book ------------------------------------------------------------
    auto *findRow = new QHBoxLayout;
    findRow->setSpacing(6);
    m_findEdit = new QLineEdit;
    m_findEdit->setPlaceholderText(QStringLiteral("Find in book…  (Ctrl+F)"));
    m_findEdit->setClearButtonEnabled(true);
    m_findEdit->setMinimumWidth(180);
    m_findEdit->setMaximumWidth(320);
    m_findEdit->setToolTip(QStringLiteral("Search the text of every chapter; press Enter for the next match"));
    m_findLabel = new QLabel(QStringLiteral("Type a word or phrase to search the whole book."));
    m_findLabel->setObjectName(QStringLiteral("hint"));
    m_findLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_findPrevBtn = new QPushButton(QStringLiteral("‹ Prev match"));
    m_findNextBtn = new QPushButton(QStringLiteral("Next match ›"));
    m_findPrevBtn->setToolTip(QStringLiteral("Jump to the previous match"));
    m_findNextBtn->setToolTip(QStringLiteral("Jump to the next match"));
    m_findPrevBtn->setEnabled(false);
    m_findNextBtn->setEnabled(false);
    findRow->addWidget(m_findEdit, 0);
    findRow->addWidget(m_findLabel, 1);
    findRow->addWidget(m_findPrevBtn, 0);
    findRow->addWidget(m_findNextBtn, 0);
    v->addLayout(findRow);

    // --- print settings: running header, folios, first-line indent ------------
    auto *psBox = new QGroupBox(QStringLiteral("PRINT SETTINGS  ·  RUNNING HEADER, PAGE NUMBERS, PARAGRAPHS"));
    auto *g = new QGridLayout(psBox);
    g->setHorizontalSpacing(8);
    g->setVerticalSpacing(6);
    m_headerMode = new QComboBox;
    m_headerMode->addItem(QStringLiteral("No running header"), QStringLiteral("none"));
    m_headerMode->addItem(QStringLiteral("Book title"), QStringLiteral("title"));
    m_headerMode->addItem(QStringLiteral("Author"), QStringLiteral("author"));
    m_headerMode->addItem(QStringLiteral("Title · Author"), QStringLiteral("both"));
    m_headerMode->addItem(QStringLiteral("Custom text…"), QStringLiteral("custom"));
    m_headerCustom = new QLineEdit;
    m_headerCustom->setPlaceholderText(QStringLiteral("Text printed at the top of every page"));
    m_headerCustom->setEnabled(false);
    m_headerCustom->setClearButtonEnabled(true);
    m_pageNumbers = new QComboBox;
    m_pageNumbers->addItem(QStringLiteral("No page numbers"), QStringLiteral("none"));
    m_pageNumbers->addItem(QStringLiteral("Centered at the bottom"), QStringLiteral("number"));
    m_pageNumbers->addItem(QStringLiteral("Outside corners (mirrored)"), QStringLiteral("outside"));
    m_pageNumbers->addItem(QStringLiteral("Page x of y (centered)"), QStringLiteral("of"));
    m_firstPageNo = new QSpinBox;
    m_firstPageNo->setRange(0, 9999);
    m_firstPageNo->setValue(1);
    m_firstPageNo->setToolTip(QStringLiteral("Number printed on the first page (0 skips numbering from the first page)"));
    m_indentCheck = new QCheckBox(QStringLiteral("Indent paragraph first lines"));
    m_indentCheck->setChecked(true);
    m_indentCheck->setToolTip(QStringLiteral("Indent consecutive paragraphs in justified text (also used by the EPUB reformat, print HTML and export)"));
    g->addWidget(keyLabel(QStringLiteral("Running header")), 0, 0);
    g->addWidget(m_headerMode, 0, 1);
    g->addWidget(m_headerCustom, 0, 2, 1, 5);
    g->addWidget(keyLabel(QStringLiteral("Page numbers")), 1, 0);
    g->addWidget(m_pageNumbers, 1, 1);
    g->addWidget(keyLabel(QStringLiteral("First number")), 1, 2);
    g->addWidget(m_firstPageNo, 1, 3);
    g->addWidget(m_indentCheck, 1, 4, 1, 3);
    g->setColumnStretch(1, 2);
    g->setColumnStretch(2, 1);
    g->setColumnStretch(4, 1);
    m_headerMode->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_headerMode->setMinimumContentsLength(12);
    m_pageNumbers->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_pageNumbers->setMinimumContentsLength(12);
    v->addWidget(psBox);

    // --- the page itself -------------------------------------------------------
    m_previewScroll = new QScrollArea;
    m_previewScroll->setObjectName(QStringLiteral("previewScroll"));
    m_previewScroll->setWidgetResizable(false); // the page label is sized to the zoomed sheet by hand
    m_previewScroll->setAlignment(Qt::AlignCenter);
    m_previewScroll->setFrameShape(QFrame::NoFrame);
    m_pageLabel = new QLabel(QStringLiteral("Open an EPUB to see its pages here."));
    m_pageLabel->setObjectName(QStringLiteral("pageView"));
    m_pageLabel->setAlignment(Qt::AlignCenter);
    m_pageLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_previewScroll->setWidget(m_pageLabel);
    m_previewScroll->viewport()->installEventFilter(this);
    v->addWidget(m_previewScroll, 1);

    // wiring
    connect(m_prevBtn, &QPushButton::clicked, this, [this] { m_pageSpin->setValue(m_pageSpin->value() - 1); });
    connect(m_nextBtn, &QPushButton::clicked, this, [this] { m_pageSpin->setValue(m_pageSpin->value() + 1); });
    connect(m_pageSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::previewPageChanged);
    connect(m_zoomCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_previewScroll) m_previewScroll->verticalScrollBar()->setValue(0);
        renderPreviewPage();
    });
    connect(m_printBtn, &QPushButton::clicked, this, &MainWindow::choosePrint);
    connect(m_savePdfBtn, &QPushButton::clicked, this, &MainWindow::chooseSavePdf);
    connect(m_headerMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const bool custom = m_headerMode->currentData().toString() == QStringLiteral("custom");
        m_headerCustom->setEnabled(custom);
        refreshPreviewNow();
    });
    connect(m_headerCustom, &QLineEdit::textChanged, this, [this](const QString &) { schedulePreviewRefresh(); });
    connect(m_pageNumbers, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { refreshPreviewNow(); });
    connect(m_firstPageNo, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        if (m_pages.hasPages()) refreshPreviewNow();
    });
    connect(m_indentCheck, &QCheckBox::toggled, this, [this](bool) { updateLayoutPreview(); });
    connect(m_chapterCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (index >= 0) chapterChosen(index);
    });
    connect(m_viewCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_viewCombo->currentData().toString() != m_viewModeKey) setViewMode(m_viewCombo->currentData().toString());
    });
    connect(m_findEdit, &QLineEdit::textChanged, this, &MainWindow::findTextChanged);
    connect(m_findEdit, &QLineEdit::returnPressed, this, [this] {
        if (!m_hits.isEmpty()) findNext();
    });
    connect(m_findPrevBtn, &QPushButton::clicked, this, [this] { findPrev(); });
    connect(m_findNextBtn, &QPushButton::clicked, this, [this] { findNext(); });

    // Preview-local page keys (PgUp / PgDn / Home / End) are handled in eventFilter so that
    // typing those keys in the find box or another text field keeps working normally.
    page->installEventFilter(this);
    for (QWidget *w : page->findChildren<QWidget *>()) w->installEventFilter(this);
    return page;
}

QWidget *MainWindow::buildSpellTab() {
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("tabPage"));
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(8, 10, 6, 8);
    v->setSpacing(8);

    auto *bar = new QHBoxLayout;
    m_spellRunBtn = new QPushButton(QStringLiteral("Run spell check"));
    m_spellRunBtn->setObjectName(QStringLiteral("primaryButton"));
    m_spellIgnoreBtn = new QPushButton(QStringLiteral("Ignore selected word"));
    m_spellClearBtn = new QPushButton(QStringLiteral("Clear ignore list"));
    m_spellExportBtn = new QPushButton(QStringLiteral("Export TSV…"));
    m_spellSaveCopyBtn = new QPushButton(QStringLiteral("Save corrected copy…"));
    m_spellSaveCopyBtn->setObjectName(QStringLiteral("primaryButton"));
    m_spellSaveCopyBtn->setToolTip(QStringLiteral("Apply the queued fixes to the text and save the result as a new EPUB — the open book stays untouched"));
    bar->addWidget(m_spellRunBtn);
    bar->addWidget(m_spellIgnoreBtn);
    bar->addWidget(m_spellClearBtn);
    bar->addWidget(m_spellExportBtn);
    bar->addStretch(1);
    bar->addWidget(m_spellSaveCopyBtn);
    v->addLayout(bar);

    // Quick fix: pick a word from the table, type its correction, queue it, then save a copy.
    auto *fixBox = new QGroupBox(QStringLiteral("QUICK FIX  ·  CORRECT WORDS IN A SAVED COPY"));
    auto *fixRow = new QHBoxLayout(fixBox);
    fixRow->setSpacing(6);
    m_fixWord = new QLineEdit;
    m_fixWord->setPlaceholderText(QStringLiteral("word in the book"));
    m_fixWord->setMaximumWidth(170);
    m_fixWord->setToolTip(QStringLiteral("The misspelled word as it appears in the book (filled in when you select a row)"));
    m_fixWith = new QLineEdit;
    m_fixWith->setPlaceholderText(QStringLiteral("correct spelling"));
    m_fixWith->setMaximumWidth(170);
    m_fixWith->setToolTip(QStringLiteral("What the word should say — capitalisation is adapted to each occurrence"));
    m_fixAddBtn = new QPushButton(QStringLiteral("Add fix"));
    m_fixClearBtn = new QPushButton(QStringLiteral("Clear fixes"));
    m_fixLabel = new QLabel;
    m_fixLabel->setObjectName(QStringLiteral("hint"));
    m_fixLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    fixRow->addWidget(keyLabel(QStringLiteral("Word")), 0);
    fixRow->addWidget(m_fixWord, 0);
    fixRow->addWidget(keyLabel(QStringLiteral("Replace with")), 0);
    fixRow->addWidget(m_fixWith, 0);
    fixRow->addWidget(m_fixAddBtn, 0);
    fixRow->addWidget(m_fixClearBtn, 0);
    fixRow->addWidget(m_fixLabel, 1);
    v->addWidget(fixBox);

    m_spellSummary = new QLabel(QStringLiteral("Run a spell check to list words that are not in the dictionary."));
    m_spellSummary->setObjectName(QStringLiteral("hint"));
    m_spellSummary->setWordWrap(true);
    v->addWidget(m_spellSummary);

    m_spellTable = makeTable({QStringLiteral("WORD"), QStringLiteral("COUNT"), QStringLiteral("NOTE"), QStringLiteral("CONTEXT")});
    m_spellTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_spellTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_spellTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_spellTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    v->addWidget(m_spellTable, 1);

    auto *foot = new QLabel(QStringLiteral("Names, invented words and foreign terms are expected here — check each word before fixing. Ignoring a word re-runs the check without it."));
    foot->setObjectName(QStringLiteral("hint"));
    foot->setWordWrap(true);
    v->addWidget(foot);

    connect(m_spellRunBtn, &QPushButton::clicked, this, &MainWindow::runSpellcheck);
    connect(m_spellIgnoreBtn, &QPushButton::clicked, this, &MainWindow::ignoreSelected);
    connect(m_spellClearBtn, &QPushButton::clicked, this, &MainWindow::clearIgnored);
    connect(m_spellExportBtn, &QPushButton::clicked, this, &MainWindow::exportSpellReport);
    connect(m_spellTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (m_spellTable->item(row, 0)) m_spellTable->selectRow(row);
    });
    connect(m_spellTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0 && m_spellTable->item(row, 0)) m_fixWord->setText(m_spellTable->item(row, 0)->text());
    });
    connect(m_fixAddBtn, &QPushButton::clicked, this, [this] {
        if (addSpellFix(m_fixWord->text(), m_fixWith->text())) {
            m_fixWith->clear();
        } else if (!m_smoke) {
            statusBar()->showMessage(QStringLiteral("Enter the word as it appears in the book and a different correct spelling."), 5000);
        }
    });
    connect(m_fixWith, &QLineEdit::returnPressed, this, [this] { m_fixAddBtn->click(); });
    connect(m_fixClearBtn, &QPushButton::clicked, this, [this] { clearSpellFixes(); });
    connect(m_spellSaveCopyBtn, &QPushButton::clicked, this, &MainWindow::chooseSaveCorrectedCopy);
    updateFixLabel();
    return page;
}

QWidget *MainWindow::buildValidateTab() {
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("tabPage"));
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(8, 10, 6, 8);
    m_valSummary = new QLabel(QStringLiteral("No book open."));
    m_valSummary->setObjectName(QStringLiteral("hint"));
    v->addWidget(m_valSummary);
    m_valTable = makeTable({QStringLiteral("STATUS"), QStringLiteral("CHECK"), QStringLiteral("DETAIL")});
    m_valTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_valTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_valTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    v->addWidget(m_valTable, 1);
    return page;
}

QWidget *MainWindow::buildLayoutTab() {
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("tabPage"));
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(8, 10, 6, 8);
    v->setSpacing(10);

    // --- layout presets ---------------------------------------------------------
    auto *presetRow = new QHBoxLayout;
    presetRow->setSpacing(8);
    m_presetCombo = new QComboBox;
    m_presetCombo->setObjectName(QStringLiteral("presetCombo"));
    for (const LayoutPreset &p : layoutPresets()) m_presetCombo->addItem(QString::fromUtf8(p.label), QString::fromLatin1(p.key));
    m_presetCombo->addItem(QStringLiteral("Custom (your own values)"), QStringLiteral("__custom__"));
    m_presetCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_presetCombo->setMinimumContentsLength(28);
    m_presetCombo->setToolTip(QStringLiteral("Ready-made page recipes. Picking one fills in the fields below; editing any field switches the combo to Custom."));
    presetRow->addWidget(keyLabel(QStringLiteral("Layout preset")), 0);
    presetRow->addWidget(m_presetCombo, 0);
    presetRow->addWidget(new QLabel(QStringLiteral("Saved per book — reopen the book and your page recipe comes back.")), 1);
    v->addLayout(presetRow);
    connect(m_presetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_presetGuard) return;
        const QString key = m_presetCombo->currentData().toString();
        if (key == QStringLiteral("__custom__")) {
            m_presetKey = key;
        } else {
            applyLayoutPreset(key);
        }
    });

    // --- trim size -----------------------------------------------------------
    auto *trimBox = new QGroupBox(QStringLiteral("TRIM SIZE"));
    auto *trimForm = new QFormLayout(trimBox);
    trimForm->setLabelAlignment(Qt::AlignLeft);
    trimForm->setHorizontalSpacing(14);
    trimForm->setVerticalSpacing(7);
    m_sizeCombo = new QComboBox;
    m_sizeCombo->addItem(QStringLiteral("A5 · 148 × 210 mm"), QStringLiteral("A5"));
    m_sizeCombo->addItem(QStringLiteral("A4 · 210 × 297 mm"), QStringLiteral("A4"));
    m_sizeCombo->addItem(QStringLiteral("A6 · 105 × 148 mm"), QStringLiteral("A6"));
    m_sizeCombo->addItem(QStringLiteral("B5 · 176 × 250 mm"), QStringLiteral("B5"));
    m_sizeCombo->addItem(QStringLiteral("B6 · 125 × 176 mm"), QStringLiteral("B6"));
    m_sizeCombo->addItem(QStringLiteral("US Trade · 152.4 × 228.6 mm (6 × 9 in)"), QStringLiteral("US-Trade"));
    m_sizeCombo->addItem(QStringLiteral("Digest · 139.7 × 215.9 mm"), QStringLiteral("Digest"));
    m_sizeCombo->addItem(QStringLiteral("Royal · 156 × 234 mm"), QStringLiteral("Royal"));
    m_sizeCombo->addItem(QStringLiteral("Letter · 215.9 × 279.4 mm"), QStringLiteral("Letter"));
    m_sizeCombo->addItem(QStringLiteral("Custom…"), QStringLiteral("__custom__"));
    trimForm->addRow(keyLabel(QStringLiteral("Preset")), m_sizeCombo);
    m_customW = new QDoubleSpinBox;
    m_customW->setRange(50.0, 600.0);
    m_customW->setDecimals(1);
    m_customW->setSuffix(QStringLiteral(" mm"));
    m_customW->setValue(135.0);
    m_customH = new QDoubleSpinBox;
    m_customH->setRange(50.0, 800.0);
    m_customH->setDecimals(1);
    m_customH->setSuffix(QStringLiteral(" mm"));
    m_customH->setValue(216.0);
    trimForm->addRow(keyLabel(QStringLiteral("Custom width")), m_customW);
    trimForm->addRow(keyLabel(QStringLiteral("Custom height")), m_customH);
    m_customW->setEnabled(false);
    m_customH->setEnabled(false);

    // --- type ----------------------------------------------------------------
    auto *typeBox = new QGroupBox(QStringLiteral("TYPE"));
    auto *typeForm = new QFormLayout(typeBox);
    typeForm->setLabelAlignment(Qt::AlignLeft);
    typeForm->setHorizontalSpacing(14);
    typeForm->setVerticalSpacing(7);
    m_fontSize = new QDoubleSpinBox;
    m_fontSize->setRange(6.0, 24.0);
    m_fontSize->setDecimals(1);
    m_fontSize->setSingleStep(0.5);
    m_fontSize->setSuffix(QStringLiteral(" pt"));
    m_fontSize->setValue(11.0);
    m_lineHeight = new QDoubleSpinBox;
    m_lineHeight->setRange(1.0, 2.5);
    m_lineHeight->setDecimals(2);
    m_lineHeight->setSingleStep(0.05);
    m_lineHeight->setValue(1.5);
    m_alignCombo = new QComboBox;
    m_alignCombo->addItem(QStringLiteral("Justify (indented paragraphs)"), QStringLiteral("justify"));
    m_alignCombo->addItem(QStringLiteral("Left aligned (ragged right)"), QStringLiteral("left"));
    m_fontCombo = new QComboBox;
    m_fontCombo->setEditable(true);
    m_fontCombo->setInsertPolicy(QComboBox::NoInsert);
    m_fontCombo->addItems({
        QStringLiteral("Georgia, \"Times New Roman\", Times, serif"),
        QStringLiteral("\"Palatino Linotype\", Palatino, serif"),
        QStringLiteral("Cambria, Georgia, serif"),
        QStringLiteral("Garamond, Georgia, serif"),
        QStringLiteral("\"Book Antiqua\", Palatino, serif"),
        QStringLiteral("\"Times New Roman\", Times, serif"),
    });
    m_chapters = new QLineEdit(QStringLiteral("h1"));
    m_chapters->setPlaceholderText(QStringLiteral("h1  (empty = no forced page breaks)"));
    typeForm->addRow(keyLabel(QStringLiteral("Font size")), m_fontSize);
    typeForm->addRow(keyLabel(QStringLiteral("Line height")), m_lineHeight);
    typeForm->addRow(keyLabel(QStringLiteral("Alignment")), m_alignCombo);
    typeForm->addRow(keyLabel(QStringLiteral("Font family")), m_fontCombo);
    typeForm->addRow(keyLabel(QStringLiteral("Page break before")), m_chapters);

    auto *topRow = new QHBoxLayout;
    topRow->addWidget(trimBox, 1);
    topRow->addWidget(typeBox, 1);
    v->addLayout(topRow);

    // --- margins -------------------------------------------------------------
    auto *marginBox = new QGroupBox(QStringLiteral("MARGINS  ·  MIRRORED LEFT / RIGHT PAGES"));
    auto *mg = new QHBoxLayout(marginBox);
    mg->setSpacing(14);
    m_inside = mmSpin(18.0);
    m_outside = mmSpin(15.0);
    m_top = mmSpin(18.0);
    m_bottom = mmSpin(20.0);
    m_bleed = mmSpin(0.0, 20.0);
    const QList<QPair<QString, QDoubleSpinBox *>> margins{
        {QStringLiteral("Inside (gutter)"), m_inside},
        {QStringLiteral("Outside"), m_outside},
        {QStringLiteral("Top"), m_top},
        {QStringLiteral("Bottom"), m_bottom},
        {QStringLiteral("Bleed"), m_bleed},
    };
    for (const auto &m : margins) {
        auto *col = new QVBoxLayout;
        col->setSpacing(3);
        col->addWidget(keyLabel(m.first));
        col->addWidget(m.second);
        mg->addLayout(col);
    }
    mg->addStretch(1);
    v->addWidget(marginBox);

    m_layoutPreview = new QLabel;
    m_layoutPreview->setObjectName(QStringLiteral("hint"));
    m_layoutPreview->setWordWrap(true);
    m_layoutPreview->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_layoutPreview);

    auto *actions = new QHBoxLayout;
    m_reformatBtn = new QPushButton(QStringLiteral("Reformat && Save EPUB…"));
    m_reformatBtn->setObjectName(QStringLiteral("primaryButton"));
    m_htmlBtn = new QPushButton(QStringLiteral("Build print HTML…"));
    m_pdfBtn = new QPushButton(QStringLiteral("Export PDF via browser…"));
    m_pdfBtn->setToolTip(QStringLiteral("Unrolls the book with its stylesheet and images into print HTML and asks an installed Chrome/Edge to save it as PDF (renders artwork; needs a browser)"));
    actions->addWidget(m_reformatBtn);
    actions->addWidget(m_htmlBtn);
    actions->addWidget(m_pdfBtn);
    actions->addStretch(1);
    v->addLayout(actions);

    m_layoutResult = new QLabel;
    m_layoutResult->setObjectName(QStringLiteral("hint"));
    m_layoutResult->setWordWrap(true);
    m_layoutResult->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_layoutResult->setText(QStringLiteral("The EPUB keeps your text and images; a stylesheet with the page rules above is added to every chapter. The Preview tab shows these page rules and prints them directly (Print… / Save PDF…); print HTML and browser PDF use the same rules too."));
    v->addWidget(m_layoutResult);
    v->addStretch(1);

    // wiring
    connect(m_sizeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const bool custom = m_sizeCombo->currentData().toString() == QStringLiteral("__custom__");
        m_customW->setEnabled(custom);
        m_customH->setEnabled(custom);
        updateLayoutPreview();
    });
    for (QDoubleSpinBox *s : {m_customW, m_customH, m_inside, m_outside, m_top, m_bottom, m_bleed, m_fontSize, m_lineHeight}) {
        connect(s, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { updateLayoutPreview(); });
    }
    connect(m_alignCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { updateLayoutPreview(); });
    connect(m_fontCombo, &QComboBox::currentTextChanged, this, [this](const QString &) { updateLayoutPreview(); });
    connect(m_chapters, &QLineEdit::textChanged, this, [this](const QString &) { updateLayoutPreview(); });
    connect(m_reformatBtn, &QPushButton::clicked, this, &MainWindow::chooseReformat);
    connect(m_htmlBtn, &QPushButton::clicked, this, &MainWindow::choosePrintHtml);
    connect(m_pdfBtn, &QPushButton::clicked, this, &MainWindow::choosePdf);
    m_presetGuard = true;
    updateLayoutPreview();
    m_presetGuard = false;
    return page;
}

// ---- helpers --------------------------------------------------------------

QString MainWindow::currentSizeTag() const {
    const QString data = m_sizeCombo->currentData().toString();
    if (data == QStringLiteral("__custom__")) {
        return QStringLiteral("%1x%2").arg(m_customW->value()).arg(m_customH->value());
    }
    return data;
}

void MainWindow::setLabelState(QLabel *label, const QString &state) {
    label->setObjectName(state);
    if (label->style()) {
        label->style()->unpolish(label);
        label->style()->polish(label);
    }
}

QJsonObject MainWindow::layoutParams() const {
    QJsonObject p;
    p.insert(QStringLiteral("size"), currentSizeTag());
    p.insert(QStringLiteral("inside"), QStringLiteral("%1mm").arg(m_inside->value()));
    p.insert(QStringLiteral("outside"), QStringLiteral("%1mm").arg(m_outside->value()));
    p.insert(QStringLiteral("top"), QStringLiteral("%1mm").arg(m_top->value()));
    p.insert(QStringLiteral("bottom"), QStringLiteral("%1mm").arg(m_bottom->value()));
    p.insert(QStringLiteral("bleed"), QStringLiteral("%1mm").arg(m_bleed->value()));
    p.insert(QStringLiteral("font-size"), m_fontSize->value());
    p.insert(QStringLiteral("line-height"), m_lineHeight->value());
    p.insert(QStringLiteral("align"), m_alignCombo->currentData().toString());
    p.insert(QStringLiteral("font"), m_fontCombo->currentText());
    p.insert(QStringLiteral("chapters"), m_chapters->text());
    p.insert(QStringLiteral("indent"), m_indentCheck ? m_indentCheck->isChecked() : true);
    return p;
}

void MainWindow::markPresetCustom() {
    if (m_presetGuard) return;
    m_presetKey = QStringLiteral("__custom__");
    if (m_presetCombo) {
        const QSignalBlocker block(m_presetCombo);
        m_presetCombo->setCurrentIndex(m_presetCombo->findData(m_presetKey));
    }
}

void MainWindow::updateLayoutPreview() {
    if (!m_layoutPreview) return;
    markPresetCustom();
    QString sizeText;
    double w = 0, h = 0;
    const QString data = m_sizeCombo->currentData().toString();
    if (data == QStringLiteral("__custom__")) {
        w = m_customW->value();
        h = m_customH->value();
        sizeText = QStringLiteral("%1 × %2 mm").arg(w).arg(h);
    } else {
        sizeText = m_sizeCombo->currentText().section(QStringLiteral(" · "), 0, 0);
        const QString mmPart = m_sizeCombo->currentText().section(QStringLiteral(" · "), 1, 1).section(QStringLiteral("mm"), 0, 0).trimmed();
        const QStringList wh = mmPart.split(QStringLiteral("×"));
        if (wh.size() == 2) {
            w = wh[0].trimmed().toDouble();
            h = wh[1].trimmed().toDouble();
        }
    }
    const double bleed = m_bleed->value();
    QString out = QStringLiteral("<b>%1</b> · page %2 × %3 mm").arg(sizeText).arg(w + 2 * bleed).arg(h + 2 * bleed);
    if (bleed > 0) out += QStringLiteral(" (trim + %1 mm bleed)").arg(bleed);
    out += QStringLiteral(" · inside %1 mm / outside %2 mm / top %3 mm / bottom %4 mm")
               .arg(m_inside->value()).arg(m_outside->value()).arg(m_top->value()).arg(m_bottom->value());
    out += QStringLiteral(" · %1 pt / %2 · %3").arg(m_fontSize->value()).arg(m_lineHeight->value()).arg(m_alignCombo->currentData().toString());
    const bool justify = m_alignCombo->currentData().toString() == QStringLiteral("justify");
    if (justify) out += (m_indentCheck && m_indentCheck->isChecked()) ? QStringLiteral(" · indented paragraphs") : QStringLiteral(" · no paragraph indent");
    const QString ch = m_chapters->text().trimmed();
    out += ch.isEmpty() ? QStringLiteral(" · no forced page breaks") : QStringLiteral(" · page break before &lt;%1&gt;").arg(ch);
    m_layoutPreview->setText(out);
    schedulePreviewRefresh();
}

// ---- presets, remembered settings -----------------------------------------

QStringList MainWindow::layoutPresetKeys() {
    QStringList keys;
    for (const LayoutPreset &p : layoutPresets()) keys << QString::fromLatin1(p.key);
    return keys;
}

QString MainWindow::bookSettingsKey(const QString &path) {
    // MD5 of the normalised absolute path: a renamed or moved file starts from the global defaults again.
    const QString normal = QDir::cleanPath(QFileInfo(path).absoluteFilePath()).toLower();
    return QStringLiteral("books/%1").arg(QString::fromLatin1(QCryptographicHash::hash(normal.toUtf8(), QCryptographicHash::Md5).toHex()));
}

QJsonObject MainWindow::settingsValues() const {
    QJsonObject v;
    if (!m_sizeCombo) return v;
    v.insert(QStringLiteral("size"), m_sizeCombo->currentData().toString());
    v.insert(QStringLiteral("customW"), m_customW->value());
    v.insert(QStringLiteral("customH"), m_customH->value());
    v.insert(QStringLiteral("inside"), m_inside->value());
    v.insert(QStringLiteral("outside"), m_outside->value());
    v.insert(QStringLiteral("top"), m_top->value());
    v.insert(QStringLiteral("bottom"), m_bottom->value());
    v.insert(QStringLiteral("bleed"), m_bleed->value());
    v.insert(QStringLiteral("fontSize"), m_fontSize->value());
    v.insert(QStringLiteral("lineHeight"), m_lineHeight->value());
    v.insert(QStringLiteral("align"), m_alignCombo->currentData().toString());
    v.insert(QStringLiteral("font"), m_fontCombo->currentText());
    v.insert(QStringLiteral("chapters"), m_chapters->text());
    v.insert(QStringLiteral("indent"), m_indentCheck->isChecked());
    v.insert(QStringLiteral("headerMode"), m_headerMode->currentData().toString());
    v.insert(QStringLiteral("headerCustom"), m_headerCustom->text());
    v.insert(QStringLiteral("pageNumbers"), m_pageNumbers->currentData().toString());
    v.insert(QStringLiteral("firstPage"), m_firstPageNo->value());
    v.insert(QStringLiteral("zoom"), m_zoomCombo->currentData().toString());
    v.insert(QStringLiteral("view"), m_viewModeKey);
    return v;
}

void MainWindow::applySettingsValues(const QJsonObject &v) {
    if (!m_sizeCombo || v.isEmpty()) return;
    const bool guardBefore = m_presetGuard;
    m_presetGuard = true; // do not switch the preset combo to Custom while loading values
    auto setSpin = [&](QDoubleSpinBox *box, const QString &key) {
        if (v.contains(key)) { const QSignalBlocker b(box); box->setValue(v.value(key).toDouble(box->value())); }
    };
    auto setCombo = [&](QComboBox *combo, const QString &key, const QString &fallback = QString()) {
        if (!v.contains(key)) return;
        const QString data = v.value(key).toString();
        int idx = combo->findData(data);
        if (idx < 0 && !fallback.isEmpty()) idx = combo->findData(fallback);
        if (idx < 0) return;
        const QSignalBlocker b(combo);
        combo->setCurrentIndex(idx);
    };
    if (v.contains(QStringLiteral("size"))) {
        if (v.contains(QStringLiteral("customW"))) m_customW->setValue(v.value(QStringLiteral("customW")).toDouble());
        if (v.contains(QStringLiteral("customH"))) m_customH->setValue(v.value(QStringLiteral("customH")).toDouble());
        QString size = v.value(QStringLiteral("size")).toString();
        if (size != QLatin1String("__custom__") && m_sizeCombo->findData(size) < 0) size = QStringLiteral("__custom__");
        const int idx = m_sizeCombo->findData(size);
        if (idx >= 0) {
            const QSignalBlocker b(m_sizeCombo);
            m_sizeCombo->setCurrentIndex(idx);
        }
        const bool custom = m_sizeCombo->currentData().toString() == QLatin1String("__custom__");
        m_customW->setEnabled(custom);
        m_customH->setEnabled(custom);
    }
    setSpin(m_inside, QStringLiteral("inside"));
    setSpin(m_outside, QStringLiteral("outside"));
    setSpin(m_top, QStringLiteral("top"));
    setSpin(m_bottom, QStringLiteral("bottom"));
    setSpin(m_bleed, QStringLiteral("bleed"));
    setSpin(m_fontSize, QStringLiteral("fontSize"));
    setSpin(m_lineHeight, QStringLiteral("lineHeight"));
    setCombo(m_alignCombo, QStringLiteral("align"), QStringLiteral("justify"));
    if (v.contains(QStringLiteral("font"))) {
        const QString font = v.value(QStringLiteral("font")).toString();
        if (!font.isEmpty()) {
            const QSignalBlocker b(m_fontCombo);
            m_fontCombo->setCurrentText(font);
        }
    }
    if (v.contains(QStringLiteral("chapters"))) {
        const QSignalBlocker b(m_chapters);
        m_chapters->setText(v.value(QStringLiteral("chapters")).toString());
    }
    if (v.contains(QStringLiteral("indent"))) {
        const QSignalBlocker b(m_indentCheck);
        m_indentCheck->setChecked(v.value(QStringLiteral("indent")).toBool(true));
    }
    setCombo(m_headerMode, QStringLiteral("headerMode"), QStringLiteral("none"));
    if (v.contains(QStringLiteral("headerCustom"))) {
        const QSignalBlocker b(m_headerCustom);
        m_headerCustom->setText(v.value(QStringLiteral("headerCustom")).toString());
    }
    m_headerCustom->setEnabled(m_headerMode->currentData().toString() == QLatin1String("custom"));
    setCombo(m_pageNumbers, QStringLiteral("pageNumbers"), QStringLiteral("none"));
    if (v.contains(QStringLiteral("firstPage"))) {
        const QSignalBlocker b(m_firstPageNo);
        m_firstPageNo->setValue(v.value(QStringLiteral("firstPage")).toInt(m_firstPageNo->value()));
    }
    setCombo(m_zoomCombo, QStringLiteral("zoom"), QStringLiteral("fit"));
    if (v.contains(QStringLiteral("view"))) {
        QString view = v.value(QStringLiteral("view")).toString();
        if (view != QLatin1String("spread") && view != QLatin1String("scroll")) view = QStringLiteral("single");
        m_viewModeKey = view;
        const QSignalBlocker b(m_viewCombo);
        m_viewCombo->setCurrentIndex(qMax(0, m_viewCombo->findData(view)));
    }
    updateLayoutPreview();
    m_presetGuard = guardBefore;
}

bool MainWindow::applyLayoutPreset(const QString &key) {
    const LayoutPreset *p = findPreset(key);
    if (!p || !m_sizeCombo || !m_presetCombo) return false;
    QJsonObject v;
    v.insert(QStringLiteral("size"), QString::fromLatin1(p->size));
    v.insert(QStringLiteral("customW"), p->w);
    v.insert(QStringLiteral("customH"), p->h);
    v.insert(QStringLiteral("inside"), p->inside);
    v.insert(QStringLiteral("outside"), p->outside);
    v.insert(QStringLiteral("top"), p->top);
    v.insert(QStringLiteral("bottom"), p->bottom);
    v.insert(QStringLiteral("bleed"), p->bleed);
    v.insert(QStringLiteral("fontSize"), p->fontPt);
    v.insert(QStringLiteral("lineHeight"), p->lineHeight);
    v.insert(QStringLiteral("align"), QString::fromLatin1(p->align));
    v.insert(QStringLiteral("font"), m_fontCombo->itemText(qBound(0, p->fontIndex, m_fontCombo->count() - 1)));
    v.insert(QStringLiteral("chapters"), QString::fromLatin1(p->chapters));
    v.insert(QStringLiteral("indent"), p->indent);
    applySettingsValues(v);
    m_presetKey = key;
    const QSignalBlocker b(m_presetCombo);
    m_presetCombo->setCurrentIndex(qMax(0, m_presetCombo->findData(key)));
    return true;
}

void MainWindow::saveSettings() {
    if (!m_sizeCombo) return;
    QSettings s;
    const QJsonObject v = settingsValues();
    for (auto it = v.constBegin(); it != v.constEnd(); ++it) s.setValue(QStringLiteral("layout/") + it.key(), it.value().toVariant());
    s.setValue(QStringLiteral("layout/preset"), m_presetKey);
    s.setValue(QStringLiteral("spell/ignore"), m_ignore);
    s.setValue(QStringLiteral("recent/books"), m_recent);
    // Print assistant: side mode and page selection (the printer itself is not remembered).
    s.setValue(QStringLiteral("print/sideMode"), sideModeKey(m_printSide));
    s.setValue(QStringLiteral("print/allPages"), m_printAll);
    s.setValue(QStringLiteral("print/pages"), m_printPages);
    s.setValue(QStringLiteral("print/parity"), parityKey(m_printParity));
    s.setValue(QStringLiteral("print/exclude"), m_printExclude);
    s.setValue(QStringLiteral("print/pdfFill"), m_printPdfFill);
    s.setValue(QStringLiteral("print/a5Area"), m_printA5Area);
    s.setValue(QStringLiteral("print/pictureZoom"), m_printPictureZoom);
    if (!m_bookPath.isEmpty()) {
        const QString prefix = bookSettingsKey(m_bookPath) + QLatin1Char('/');
        for (auto it = v.constBegin(); it != v.constEnd(); ++it) s.setValue(prefix + it.key(), it.value().toVariant());
        s.setValue(prefix + QStringLiteral("preset"), m_presetKey);
    }
    s.sync();
}

void MainWindow::loadSettings() {
    if (!m_sizeCombo) return;
    QSettings s;
    // One-time carry-over from the app's old name (AnyoneCanRead), so the layout, ignore list,
    // recent books, per-book settings and print options survive the rename to wide.print.book.
    // Real sessions use the registry (NativeFormat); smoke runs use a throw-away INI file and
    // must never pick up the user's real settings.
    if (s.format() == QSettings::NativeFormat && s.allKeys().isEmpty()) {
        QSettings old(QSettings::NativeFormat, QSettings::UserScope, QStringLiteral("AnyoneCanRead"), QStringLiteral("AnyoneCanRead"));
        const QStringList keys = old.allKeys();
        for (const QString &key : keys) s.setValue(key, old.value(key));
        if (!keys.isEmpty()) s.sync();
    }
    s.beginGroup(QStringLiteral("layout"));
    QJsonObject v;
    for (const QString &key : s.childKeys()) {
        if (key == QLatin1String("preset")) continue;
        v.insert(key, QJsonValue::fromVariant(s.value(key)));
    }
    s.endGroup();
    if (v.contains(QStringLiteral("size"))) {
        applySettingsValues(v);
    } else {
        // Nothing remembered yet: start from the built-in defaults.
        applySettingsValues(QJsonObject{{QStringLiteral("headerMode"), QStringLiteral("none")}, {QStringLiteral("headerCustom"), QString()},
                                        {QStringLiteral("pageNumbers"), QStringLiteral("none")}, {QStringLiteral("firstPage"), 1},
                                        {QStringLiteral("zoom"), QStringLiteral("fit")}, {QStringLiteral("view"), QStringLiteral("single")}});
        applyLayoutPreset(QStringLiteral("a5-paperback"));
    }
    QString preset = s.value(QStringLiteral("layout/preset"), QStringLiteral("a5-paperback")).toString();
    if (preset != QLatin1String("__custom__") && !findPreset(preset)) preset = QStringLiteral("a5-paperback");
    m_presetKey = preset;
    {
        const QSignalBlocker b(m_presetCombo);
        m_presetCombo->setCurrentIndex(qMax(0, m_presetCombo->findData(preset)));
    }
    m_ignore = s.value(QStringLiteral("spell/ignore")).toStringList();
    m_recent = s.value(QStringLiteral("recent/books")).toStringList();
    while (m_recent.size() > 8) m_recent.removeLast();
    fillRecentList();
    m_printSide = sideModeFromKey(s.value(QStringLiteral("print/sideMode"), QStringLiteral("single")).toString());
    m_printAll = s.value(QStringLiteral("print/allPages"), true).toBool();
    m_printPages = s.value(QStringLiteral("print/pages"), QString()).toString();
    m_printParity = parityFromKey(s.value(QStringLiteral("print/parity"), QStringLiteral("all")).toString());
    m_printExclude = s.value(QStringLiteral("print/exclude"), QString()).toString();
    m_printPdfFill = s.value(QStringLiteral("print/pdfFill"), false).toBool();
    m_printA5Area = s.value(QStringLiteral("print/a5Area"), false).toBool();
    // The zoom used to live on the Layout tab as layout/pictureZoom; carry that choice over once,
    // then it is a print-only setting (print/pictureZoom).
    m_printPictureZoom = s.value(QStringLiteral("print/pictureZoom"), s.value(QStringLiteral("layout/pictureZoom"), false)).toBool();
}

bool MainWindow::loadBookSettings(const QString &path) {
    if (!m_sizeCombo || path.isEmpty()) return false;
    QSettings s;
    const QString prefix = bookSettingsKey(path) + QLatin1Char('/');
    if (!s.contains(prefix + QStringLiteral("preset"))) return false;
    QJsonObject v;
    s.beginGroup(bookSettingsKey(path));
    for (const QString &key : s.childKeys()) {
        if (key == QLatin1String("preset")) continue;
        v.insert(key, QJsonValue::fromVariant(s.value(key)));
    }
    s.endGroup();
    applySettingsValues(v);
    QString preset = s.value(prefix + QStringLiteral("preset"), QStringLiteral("a5-paperback")).toString();
    if (preset != QLatin1String("__custom__") && !findPreset(preset)) preset = QStringLiteral("__custom__");
    m_presetKey = preset;
    {
        const QSignalBlocker b(m_presetCombo);
        m_presetCombo->setCurrentIndex(qMax(0, m_presetCombo->findData(preset)));
    }
    return true;
}

void MainWindow::fillRecentList() {
    if (!m_recentList) return;
    m_recentList->clear();
    if (m_recent.isEmpty()) {
        auto *ph = new QListWidgetItem(QStringLiteral("No books yet — opened books show up here."));
        ph->setFlags(Qt::NoItemFlags);
        ph->setForeground(QBrush(Theme::colors().textFaint));
        m_recentList->addItem(ph);
    } else {
        for (const QString &path : m_recent) {
            const QFileInfo fi(path);
            auto *item = new QListWidgetItem(fi.completeBaseName());
            item->setData(Qt::UserRole, path);
            item->setToolTip(QDir::toNativeSeparators(path));
            if (!fi.exists()) item->setForeground(QBrush(Theme::colors().textFaint));
            m_recentList->addItem(item);
        }
    }
    // Size the list to its rows (bounded) so one or two recent books do not leave a huge empty box.
    int height = 12;
    const int fallbackRow = qMax(28, m_recentList->fontMetrics().height() + 14);
    for (int i = 0; i < m_recentList->count(); ++i) {
        const int rowHeight = m_recentList->sizeHintForRow(i);
        height += rowHeight > 0 ? rowHeight : fallbackRow;
    }
    m_recentList->setFixedHeight(qBound(40, height, 236));
}

void MainWindow::addRecentBook(const QString &path) {
    const QString abs = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    for (int i = m_recent.size() - 1; i >= 0; --i) {
        if (QString::compare(QDir::toNativeSeparators(m_recent.at(i)), abs, Qt::CaseInsensitive) == 0) m_recent.removeAt(i);
    }
    m_recent.prepend(abs);
    while (m_recent.size() > 8) m_recent.removeLast();
    fillRecentList();
    QSettings s;
    s.setValue(QStringLiteral("recent/books"), m_recent);
}

// ---- preview / built-in printing ------------------------------------------

void MainWindow::schedulePreviewRefresh() {
    if (!m_refreshTimer || m_opening || m_bookPath.isEmpty() || !m_pages.hasContent()) return;
    m_refreshTimer->start();
}

void MainWindow::refreshPreviewNow() {
    if (m_refreshTimer) m_refreshTimer->stop();
    if (m_bookPath.isEmpty() || !m_pages.hasContent()) return;
    if (m_paging) { // the layout changed while paginating: run again once that pass is done
        if (m_refreshTimer) m_refreshTimer->start();
        return;
    }
    syncPages();
}

PrintSettings MainWindow::printSettings() const {
    PrintSettings ps;
    if (!m_headerMode) return ps;
    ps.headerMode = m_headerMode->currentData().toString();
    ps.headerCustom = m_headerCustom->text();
    ps.pageNumbers = m_pageNumbers->currentData().toString();
    ps.firstPageNumber = m_firstPageNo->value();
    return ps;
}

bool MainWindow::syncPages() {
    if (m_paging || m_bookPath.isEmpty() || !m_pages.hasContent() || !m_pageInfo) return false;
    QString err;
    if (!ensureHost(&err)) {
        m_pageInfo->setText(err);
        setLabelState(m_pageInfo, QStringLiteral("errorText"));
        return false;
    }
    const RpcReply reply = m_host.rpc().call(QStringLiteral("layout.resolve"), layoutParams());
    if (!reply.ok) {
        m_pageInfo->setText(QStringLiteral("Layout error: %1").arg(reply.error));
        setLabelState(m_pageInfo, QStringLiteral("errorText"));
        return false;
    }
    m_resolvedSpec = PageSpec::fromSpecJson(reply.result.toObject());
    // Paginating a long book takes a moment: pump the event loop between work chunks so the
    // window keeps painting and Windows does not mark it "Not responding". User input is skipped
    // (the controls stay usable through the disabled states the guards above take care of).
    m_paging = true;
    m_pages.setSpec(m_resolvedSpec, printSettings(), [this] {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    });
    m_paging = false;
    const int count = m_pages.pageCount();
    const int page = qBound(1, m_pageSpin->value(), qMax(1, count));
    {
        const QSignalBlocker block(m_pageSpin);
        m_pageSpin->setRange(1, qMax(1, count));
        m_pageSpin->setValue(page);
    }
    m_pageOfLabel->setText(QStringLiteral("of %1").arg(count));
    QString info = m_pages.sizeLabel();
    info += QStringLiteral(" · %1 pt / %2 · %3")
                .arg(m_resolvedSpec.fontPt)
                .arg(m_resolvedSpec.lineHeight)
                .arg(m_resolvedSpec.justify ? QStringLiteral("justified") : QStringLiteral("left aligned"));
    if (m_resolvedSpec.justify) info += m_resolvedSpec.indent ? QStringLiteral(", indented") : QStringLiteral(", no indent");
    info += count == 1 ? QStringLiteral(" · 1 page") : QStringLiteral(" · %1 pages").arg(count);
    m_pageInfo->setText(info);
    setLabelState(m_pageInfo, QStringLiteral("hint"));
    updatePageButtons();
    renderPreviewPage();
    fillChapterCombo();
    if (m_findEdit) {
        if (m_findEdit->text().trimmed().isEmpty()) {
            m_hits.clear();
            m_hitIndex = -1;
            m_findQuery.clear();
            updateFindLabel();
        } else {
            findInBook(m_findEdit->text());
        }
    }
    return count > 0;
}

void MainWindow::updatePageButtons() {
    if (!m_prevBtn || !m_nextBtn || !m_pageSpin) return;
    const int count = m_pages.pageCount();
    const int page = m_pageSpin->value();
    const bool have = !m_bookPath.isEmpty() && count > 0;
    m_prevBtn->setEnabled(have && page > 1);
    m_nextBtn->setEnabled(have && page < count);
}

void MainWindow::previewPageChanged(int) {
    updatePageButtons();
    syncChapterComboToPage();
    renderPreviewPage();
    if (m_previewScroll) {
        // Scroll view: bring the selected page to the top; the other views start at the top again.
        const qreal y = (m_viewModeKey == QLatin1String("scroll") && m_scrollPagePitch > 0.0)
                            ? qMax<qreal>(0.0, m_scrollTopPad + (m_pageSpin->value() - 1) * m_scrollPagePitch - 8.0)
                            : 0.0;
        m_previewScroll->verticalScrollBar()->setValue(qRound(y));
    }
}

bool MainWindow::setPreviewPage(int page) {
    if (!m_pages.hasPages() || page < 1 || page > m_pages.pageCount() || !m_pageSpin) return false;
    if (m_pageSpin->value() == page) {
        updatePageButtons();
        renderPreviewPage();
    } else {
        m_pageSpin->setValue(page);
    }
    return true;
}

int MainWindow::previewPage() const {
    return m_pageSpin ? m_pageSpin->value() : 0;
}

QPixmap MainWindow::previewPixmap() const {
    return m_pageLabel ? m_pageLabel->pixmap() : QPixmap();
}

QSize MainWindow::previewPaperPixels() const {
    const QPixmap pm = previewPixmap();
    if (pm.isNull()) return QSize();
    return (QSizeF(pm.size()) / pm.devicePixelRatio()).toSize();
}

void MainWindow::renderPreviewPage() {
    if (!m_pageLabel || !m_previewScroll) return;
    m_scrollPagePitch = 0.0;
    m_scrollTopPad = 0.0;
    if (!m_pages.hasPages()) {
        // No pages yet: let the placeholder text fill the pane so it stays centred.
        m_pageLabel->setFixedSize(m_previewScroll->viewport()->size());
        return;
    }
    const QSizeF units = m_pages.pageSizeUnits();
    if (units.width() <= 0.0 || units.height() <= 0.0) return;
    const QSize avail = m_previewScroll->viewport()->size();
    const qreal margin = 22.0;
    const qreal availW = qMax<qreal>(60.0, avail.width() - 2.0 * margin);
    const qreal availH = qMax<qreal>(60.0, avail.height() - 2.0 * margin);
    const QString mode = m_zoomCombo ? m_zoomCombo->currentData().toString() : QStringLiteral("fit");
    const bool spread = m_viewModeKey == QLatin1String("spread");
    const qreal dpr = qMax<qreal>(2.0, devicePixelRatioF());
    const QColor paper = Theme::isDark() ? QColor(0xf4, 0xf1, 0xea) : QColor(0xff, 0xff, 0xff);
    // A two-page spread keeps a gutter of 22 units-proportional px between the two sheets.
    const qreal kGutter = 22.0;
    qreal px = 1.0;
    if (mode == QLatin1String("fit")) {
        // whole sheet (or both facing sheets) visible, no scrolling
        px = spread ? qMin(availW / (2.0 * units.width() + kGutter), availH / units.height())
                    : qMin(availW / units.width(), availH / units.height());
    } else if (mode == QLatin1String("width")) {
        const qreal target = qMax<qreal>(120.0, avail.width() - 16.0); // leave room for the vertical scroll bar
        px = spread ? (target - kGutter * 2.0) / (2.0 * units.width()) : target / units.width();
    } else {
        px = mode.toDouble() / 100.0; // 100% = 1 screen px per CSS px (an A5 page is 559 × 794)
    }
    px = qBound<qreal>(0.15, px, 8.0);

    if (m_viewModeKey == QLatin1String("scroll")) {
        // Fit page in scroll view means "fit the page width" — the sheets are stacked below each other.
        qreal spx = px;
        if (mode == QLatin1String("fit")) spx = availW / units.width();
        renderScrollPages(qBound<qreal>(0.15, spx, 8.0), dpr, paper);
        return;
    }

    const int page = qBound(1, m_pageSpin->value(), m_pages.pageCount()) - 1;
    QPixmap pm;
    if (!spread) {
        pm = m_pages.renderPage(page, px, dpr, paper);
    } else {
        // Facing pages: page 1 sits alone on the right; then (2,3), (4,5), …
        const int count = m_pages.pageCount();
        const int left = page == 0 ? -1 : ((page - 1) / 2) * 2 + 1;
        const int right = page == 0 ? 0 : left + 1;
        const qreal sheetW = units.width() * px;
        const qreal sheetH = units.height() * px;
        const qreal gutter = qMax<qreal>(8.0, px * kGutter);
        QImage spreadImg(QSize(qRound((2.0 * sheetW + gutter) * dpr), qRound(sheetH * dpr)), QImage::Format_ARGB32_Premultiplied);
        spreadImg.setDevicePixelRatio(dpr);
        spreadImg.fill(Qt::transparent);
        QPainter p(&spreadImg);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        if (left >= 0 && left < count) p.drawPixmap(QPointF(0.0, 0.0), m_pages.renderPage(left, px, dpr, paper));
        if (right < count) p.drawPixmap(QPointF(sheetW + gutter, 0.0), m_pages.renderPage(right, px, dpr, paper));
        p.end();
        pm = QPixmap::fromImage(spreadImg);
    }
    m_pageLabel->setFixedSize(pm.deviceIndependentSize().toSize());
    m_pageLabel->setPixmap(pm);
}

void MainWindow::renderScrollPages(qreal px, qreal dpr, const QColor &paper) {
    const int count = m_pages.pageCount();
    const int cap = 120; // keep the tall sheet manageable; longer books use the other views
    const int shown = qMin(count, cap);
    const QSizeF one = QSizeF(m_pages.pageSizeUnits()) * px; // logical px
    const qreal gap = qMax<qreal>(8.0, px * 18.0);
    const qreal side = qMax<qreal>(10.0, px * 14.0);
    const qreal bannerH = shown < count ? qMax<qreal>(34.0, px * 40.0) : 0.0;
    const qreal w = one.width() + 2.0 * side;
    const qreal h = side * 2.0 + shown * one.height() + (shown - 1) * gap + bannerH;
    QImage sheet(QSize(qRound(w * dpr), qRound(h * dpr)), QImage::Format_RGB32);
    sheet.setDevicePixelRatio(dpr);
    sheet.fill(paper);
    QPainter p(&sheet);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    for (int i = 0; i < shown; ++i) {
        p.drawPixmap(QPointF(side, side + i * (one.height() + gap)), m_pages.renderPage(i, px, dpr, paper));
    }
    if (bannerH > 0.0) {
        QFont f = p.font();
        f.setPixelSize(qBound(11, qRound(px * 17), 16));
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(0x8a, 0x55, 0x00));
        p.drawText(QRectF(side, h - bannerH, one.width(), bannerH), Qt::AlignCenter | Qt::TextWordWrap,
                   QStringLiteral("Showing the first %1 of %2 pages — switch to Single page or Two-page spread to reach the rest.").arg(shown).arg(count));
    }
    p.end();
    m_scrollPagePitch = one.height() + gap;
    m_scrollTopPad = side;
    m_pageLabel->setFixedSize(sheet.deviceIndependentSize().toSize());
    m_pageLabel->setPixmap(QPixmap::fromImage(sheet));
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (m_previewScroll && watched == m_previewScroll->viewport() && event->type() == QEvent::Resize) {
        renderPreviewPage();
        return QMainWindow::eventFilter(watched, event);
    }
    // Preview-local page keys: PgUp / PgDn (and Home / End) turn pages while the preview has focus,
    // unless the focus is in a text field (find box, header text, spin boxes) where those keys type.
    if (event->type() == QEvent::KeyPress && m_previewPage && m_pages.hasPages() && watched != m_previewScroll->viewport()) {
        const QWidget *focus = QApplication::focusWidget();
        const bool typing = qobject_cast<const QLineEdit *>(focus) != nullptr || qobject_cast<const QPlainTextEdit *>(focus) != nullptr;
        if (!typing && m_pageSpin) {
            const int key = static_cast<QKeyEvent *>(event)->key();
            const int count = m_pages.pageCount();
            const int cur = m_pageSpin->value();
            const bool spread = m_viewModeKey == QLatin1String("spread");
            auto step = [&](int delta) {
                int next = cur + delta;
                if (spread) {
                    // Spread k holds pages 2k-1 (left) and 2k (right) in 0-based terms, so page 1 (0)
                    // sits alone on the right. Turn to the same side of the neighbouring spread.
                    const int p = cur - 1;
                    const int k = (p + 1) / 2;
                    const bool onLeft = p > 0 && (p % 2 == 1);
                    const int nk = qMax(0, k + delta);
                    next = qBound(1, (onLeft ? 2 * nk - 1 : 2 * nk) + 1, count);
                }
                m_pageSpin->setValue(next);
            };
            if (key == Qt::Key_PageDown) { step(1); return true; }
            if (key == Qt::Key_PageUp) { step(-1); return true; }
            if (key == Qt::Key_Home) { m_pageSpin->setValue(1); return true; }
            if (key == Qt::Key_End) { m_pageSpin->setValue(count); return true; }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

// ---- chapters, find in book, view modes -----------------------------------

void MainWindow::fillChapterCombo() {
    if (!m_chapterCombo) return;
    const QSignalBlocker block(m_chapterCombo);
    m_chapterCombo->clear();
    const QVector<ChapterStart> chs = m_pages.chapterStarts();
    if (chs.isEmpty() || !m_pages.hasPages()) {
        m_chapterCombo->addItem(QStringLiteral("No chapters"));
        m_chapterCombo->setEnabled(false);
        return;
    }
    m_chapterCombo->setEnabled(true);
    for (int i = 0; i < chs.size(); ++i) {
        const QString title = chs.at(i).title.trimmed().isEmpty() ? QStringLiteral("Chapter %1").arg(i + 1) : chs.at(i).title.trimmed();
        m_chapterCombo->addItem(QStringLiteral("%1. %2  ·  p. %3").arg(i + 1).arg(title).arg(chs.at(i).page + 1), i);
    }
    syncChapterComboToPage();
}

void MainWindow::syncChapterComboToPage() {
    if (!m_chapterCombo || !m_pageSpin) return;
    const QVector<ChapterStart> chs = m_pages.chapterStarts();
    if (chs.isEmpty() || m_chapterCombo->count() != chs.size()) return;
    const int page = qMax(0, m_pageSpin->value() - 1);
    int current = 0;
    for (int i = 0; i < chs.size(); ++i) {
        if (chs.at(i).page <= page) current = i;
    }
    const QSignalBlocker block(m_chapterCombo);
    if (m_chapterCombo->currentIndex() != current) m_chapterCombo->setCurrentIndex(current);
}

bool MainWindow::jumpToChapter(int index) {
    const QVector<ChapterStart> chs = m_pages.chapterStarts();
    if (index < 0 || index >= chs.size() || !m_pages.hasPages()) return false;
    const int page = qBound(0, chs.at(index).page, m_pages.pageCount() - 1) + 1;
    setPreviewPage(page);
    return true;
}

void MainWindow::chapterChosen(int index) {
    jumpToChapter(index);
}

void MainWindow::findTextChanged(const QString &text) {
    if (!m_pages.hasPages()) {
        m_findQuery = text.trimmed();
        m_hits.clear();
        m_hitIndex = -1;
        updateFindLabel();
        return;
    }
    findInBook(text);
}

int MainWindow::findInBook(const QString &query) {
    m_findQuery = query.trimmed();
    m_hits = m_findQuery.isEmpty() ? QVector<SearchHit>() : m_pages.search(m_findQuery);
    m_hitIndex = -1;
    if (!m_hits.isEmpty()) {
        // Start at the first match on or after the page being read; wrap to the first otherwise.
        m_hitIndex = 0;
        const int cur = qMax(0, previewPage() - 1);
        for (int i = 0; i < m_hits.size(); ++i) {
            if (m_hits.at(i).page >= cur) {
                m_hitIndex = i;
                break;
            }
        }
        setPreviewPage(m_hits.at(m_hitIndex).page + 1);
    }
    updateFindLabel();
    return m_hits.size();
}

bool MainWindow::findNext() {
    if (m_hits.isEmpty()) return false;
    m_hitIndex = (m_hitIndex + 1) % m_hits.size();
    setPreviewPage(m_hits.at(m_hitIndex).page + 1);
    updateFindLabel();
    return true;
}

bool MainWindow::findPrev() {
    if (m_hits.isEmpty()) return false;
    m_hitIndex = (m_hitIndex - 1 + m_hits.size()) % m_hits.size();
    setPreviewPage(m_hits.at(m_hitIndex).page + 1);
    updateFindLabel();
    return true;
}

void MainWindow::updateFindLabel() {
    if (!m_findLabel) return;
    QString text;
    if (m_findQuery.isEmpty()) {
        text = QStringLiteral("Type a word or phrase to search the whole book.");
    } else if (m_hits.isEmpty()) {
        text = QStringLiteral("No matches for “%1”.").arg(m_findQuery);
    } else {
        const SearchHit &h = m_hits.at(qBound(0, m_hitIndex, m_hits.size() - 1));
        text = QStringLiteral("Match %1 of %2  ·  page %3  ·  “%4”").arg(m_hitIndex + 1).arg(m_hits.size()).arg(h.page + 1).arg(h.snippet);
    }
    m_findLabel->setText(text);
    m_findLabel->setToolTip(text);
    const bool has = !m_hits.isEmpty();
    if (m_findPrevBtn) m_findPrevBtn->setEnabled(has);
    if (m_findNextBtn) m_findNextBtn->setEnabled(has);
    setLabelState(m_findLabel, !m_findQuery.isEmpty() && m_hits.isEmpty() ? QStringLiteral("warnText") : QStringLiteral("hint"));
}

bool MainWindow::setViewMode(const QString &mode) {
    const QString m = (mode == QLatin1String("spread") || mode == QLatin1String("scroll")) ? mode : QStringLiteral("single");
    if (m_viewCombo) {
        const QSignalBlocker block(m_viewCombo);
        m_viewCombo->setCurrentIndex(qMax(0, m_viewCombo->findData(m)));
    }
    m_viewModeKey = m;
    renderPreviewPage();
    if (m_previewScroll) {
        const qreal y = (m == QLatin1String("scroll") && m_scrollPagePitch > 0.0) ? m_scrollTopPad + (previewPage() - 1) * m_scrollPagePitch - 8.0 : 0.0;
        m_previewScroll->verticalScrollBar()->setValue(qRound(qMax<qreal>(0.0, y)));
    }
    return true;
}

bool MainWindow::savePdfTo(const QString &output, QString *error) {
    if (output.isEmpty()) {
        if (error) *error = QStringLiteral("no output path");
        return false;
    }
    if (!m_pages.hasPages()) {
        if (error) *error = QStringLiteral("nothing to export — open a book first");
        return false;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString err;
    const bool ok = m_pages.savePdf(output, &err);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        if (error) *error = err;
        log(QStringLiteral("PDF export failed: %1").arg(err));
        statusBar()->showMessage(QStringLiteral("PDF export failed."), 5000);
        return false;
    }
    const QString line = QStringLiteral("PDF saved: %1 (%2, %3 page(s), %4)")
                             .arg(QDir::toNativeSeparators(output), formatBytes(QFileInfo(output).size()))
                             .arg(m_pages.pageCount())
                             .arg(m_pages.sizeLabel());
    log(line);
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(output).fileName()));
    return true;
}

void MainWindow::setPrintDefaults(PrintSideMode mode, bool allPages, const QString &pages, PageParity parity, const QString &excluded, bool pdfFill, bool a5Area, bool pictureZoom) {
    m_printSide = mode;
    m_printAll = allPages;
    m_printPages = pages.trimmed();
    m_printParity = parity;
    m_printExclude = excluded.trimmed();
    m_printPdfFill = pdfFill;
    m_printA5Area = a5Area;
    m_printPictureZoom = pictureZoom;
}

QVector<int> MainWindow::zeroBased(const QVector<int> &pages) {
    QVector<int> out;
    out.reserve(pages.size());
    for (int p : pages) out.append(p - 1);
    return out;
}

void MainWindow::choosePrint() {
    if (m_bookPath.isEmpty() || !m_pages.hasPages()) return;
    // The print assistant: printer + side mode, page selection (all / specific / odd / even /
    // excluded), a sheet-by-sheet preview, and a built-in test sheet to check duplex printing.
    PrintAssistantDialog dialog(m_pages.pageCount(), m_pages.bookTitle(), this);
    dialog.setSideMode(m_printSide);
    dialog.setAllPages(m_printAll);
    dialog.setPagesText(m_printPages);
    dialog.setParity(m_printParity);
    dialog.setExcludedText(m_printExclude);
    dialog.setA5Area(m_printA5Area);
    dialog.setPictureZoom(m_printPictureZoom);
    if (dialog.exec() != QDialog::Accepted) return;
    const QVector<int> pages = dialog.selectedPages();
    const QString printerName = dialog.printerName();
    if (pages.isEmpty() || printerName.isEmpty()) return;
    // Remember the choices for the next Print… (the printer itself is not stored).
    m_printSide = dialog.sideMode();
    m_printAll = dialog.allPages();
    m_printPages = dialog.pagesText().trimmed();
    m_printParity = dialog.parity();
    m_printExclude = dialog.excludedText().trimmed();
    m_printA5Area = dialog.a5Area();
    m_printPictureZoom = dialog.pictureZoom();
    // The paper chosen in Properties… (if any) is what the job prints on — unless only an A5
    // area of the sheet is printed: then the printer's own paper (e.g. A4 borderless) is the sheet.
    const QPageLayout pageLayout = dialog.hasPageLayout() ? dialog.pageLayout() : QPageLayout();

    QString err;
    const PrintOutcome outcome = runPrintJob(printerName, pages, m_printSide, pageLayout, m_printA5Area, m_printPictureZoom, &err);
    if (outcome == PrintOutcome::Failed) {
        log(QStringLiteral("Printing failed: %1").arg(err));
        QMessageBox::warning(this, QStringLiteral("Print"), QStringLiteral("The book could not be printed:\n%1").arg(err));
    } else if (outcome == PrintOutcome::Done) {
        statusBar()->showMessage(QStringLiteral("Sent to printer."), 5000);
    } else {
        statusBar()->showMessage(QStringLiteral("Printing stopped after the front sides — see the activity log."), 5000);
    }
}

// The shared job runner: books print their pages with BookPages::printTo, PDFs print the rendered
// page pictures. `printPages(printer, pages, &err)` prints one pass of 1-based pages.
PrintOutcome MainWindow::runPrintJobEx(const QString &docName, int pageCount, const QString &printerName, const QVector<int> &pages, PrintSideMode mode, const QPageLayout &pageLayout, bool a5Area,
                                       const std::function<bool(QPrinter *, const QVector<int> &, QString *)> &printPages, QString *error) {
    if (pages.isEmpty()) {
        if (error) *error = QStringLiteral("no pages selected");
        return PrintOutcome::Failed;
    }
    const QPrinterInfo info = QPrinterInfo::printerInfo(printerName);
    if (printerName.isEmpty() || info.isNull()) {
        if (error) *error = QStringLiteral("no printer is installed");
        return PrintOutcome::Failed;
    }
    // A fresh QPrinter per pass: the manual flow prints the fronts as one job, then the backs as
    // a second job after the reader has flipped the stack.
    auto makePrinter = [&]() {
        auto printer = std::make_unique<QPrinter>(info, QPrinter::HighResolution);
        printer->setDocName(docName);
        applyPageLayoutAndSide(printer.get(), jobPageLayout(pageLayout, a5Area), mode); // Properties… paper (not with the A5 area) + side mode
        return printer;
    };
    auto runPass = [&](const std::unique_ptr<QPrinter> &printer, const QVector<int> &pass, QString *err) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const bool ok = printPages(printer.get(), pass, err);
        QApplication::restoreOverrideCursor();
        return ok;
    };
    const QString plan = PrintAssistantDialog::planSummary(pageCount, pages, mode);
    if (!sideModeIsManual(mode)) {
        const std::unique_ptr<QPrinter> printer = makePrinter();
        QString err;
        if (!runPass(printer, pages, &err)) {
            if (error) *error = err;
            return PrintOutcome::Failed;
        }
        log(QStringLiteral("Sent to “%1” — %2.").arg(printerName, plan));
        return PrintOutcome::Done;
    }
    // Manual double-sided: the front sides of the sheets first ...
    const DuplexSplit split = splitForDuplex(pages);
    {
        const std::unique_ptr<QPrinter> printer = makePrinter();
        QString err;
        if (!runPass(printer, split.front, &err)) {
            if (error) *error = err;
            return PrintOutcome::Failed;
        }
    }
    log(QStringLiteral("Double-sided (manual): printed the front sides of %1 sheet(s) (pages %2) to “%3”.")
            .arg(split.front.size()).arg(formatPageList(split.front), printerName));
    if (split.back.isEmpty()) {
        log(QStringLiteral("Double-sided (manual): no back sides to print — every back stays blank."));
        return PrintOutcome::Done;
    }
    // ... then the reader flips the stack, then the back sides.
    const QString printed = QStringLiteral("the front sides of %1 sheet(s) (pages %2)").arg(split.front.size()).arg(formatPageList(split.front));
    const QString upNext = QStringLiteral("the back sides (pages %1)").arg(formatPageList(split.back));
    if (!promptForFlip(this, mode, printed, upNext, printerName)) {
        log(QStringLiteral("Double-sided (manual): stopped before the back sides — pages %1 are still unprinted. To finish later, print just those pages single-sided.")
                .arg(formatPageList(split.back)));
        if (error) *error = QStringLiteral("cancelled before the back sides were printed");
        return PrintOutcome::Cancelled;
    }
    {
        const std::unique_ptr<QPrinter> printer = makePrinter();
        QString err;
        if (!runPass(printer, split.back, &err)) {
            if (error) *error = err;
            return PrintOutcome::Failed;
        }
    }
    log(QStringLiteral("Double-sided (manual): printed the back sides (pages %1) to “%2” — %3.")
            .arg(formatPageList(split.back), printerName, plan));
    return PrintOutcome::Done;
}

PrintOutcome MainWindow::runPrintJob(const QString &printerName, const QVector<int> &pages, PrintSideMode mode, const QPageLayout &pageLayout, bool a5Area, bool pictureZoom, QString *error) {
    const QString docName = m_pages.bookTitle().isEmpty() ? QFileInfo(m_bookPath).completeBaseName() : m_pages.bookTitle();
    return runPrintJobEx(docName, m_pages.pageCount(), printerName, pages, mode, pageLayout, a5Area,
                         [this, a5Area, pictureZoom](QPrinter *printer, const QVector<int> &pass, QString *err) { return m_pages.printTo(printer, zeroBased(pass), err, a5Area, pictureZoom); }, error);
}

PrintOutcome MainWindow::runPdfPrintJob(const QString &input, int pageCount, const QString &printerName, const QVector<int> &pages, PrintSideMode mode, const QString &renderDir, bool fillSheet, bool a5Area,
                                        const QPageLayout &pageLayout, QString *error) {
    // The document name in the printer queue is the PDF's own name.
    const QString docName = QFileInfo(input).completeBaseName();
    return runPrintJobEx(docName, pageCount, printerName, pages, mode, pageLayout, a5Area,
                         [&renderDir, fillSheet, a5Area](QPrinter *printer, const QVector<int> &pass, QString *err) { return printPdfImagesTo(printer, renderDir, pass, err, fillSheet, a5Area); }, error);
}

bool MainWindow::printPdfImagesTo(QPrinter *printer, const QString &renderDir, const QVector<int> &pages, QString *error, bool fillSheet, bool a5Area) {
    auto fail = [&](const QString &msg) {
        if (error) *error = msg;
        return false;
    };
    if (!printer) return fail(QStringLiteral("no printer is available"));
    if (pages.isEmpty()) return fail(QStringLiteral("no pages selected"));
    if (renderDir.trimmed().isEmpty() || !QFileInfo(renderDir).isDir()) return fail(QStringLiteral("the page pictures are missing — the PDF was not rendered"));
    const QRect paper = printer->pageLayout().fullRectPixels(printer->resolution());
    if (paper.isEmpty()) return fail(QStringLiteral("the printer reported an empty page"));
    // "Only an A5 area": the pictures go into an A5 rectangle at the top-centre of the sheet; the rest
    // of the sheet stays white (the sheet can then be cut down to a borderless A5 page).
    const QRectF area = a5Area ? a5AreaOnPaper(QRectF(paper), printer->resolution() / 25.4) : QRectF(paper);
    // The pictures are placed on the full paper rect above, so the painter must cover the full
    // page too (otherwise it starts at the printable-area corner and clips the sheet).
    printer->setFullPage(true);
    QPainter p;
    if (!p.begin(printer)) return fail(QStringLiteral("could not start the print job"));
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    for (int i = 0; i < pages.size(); ++i) {
        const int page = pages.at(i);
        // Each page picture is printed whole and centred on its sheet, scaled to fit the paper.
        const QString path = QDir(renderDir).filePath(QStringLiteral("page-%1.png").arg(page, 4, 10, QLatin1Char('0')));
        const QImage img(path);
        if (img.isNull()) {
            p.end();
            return fail(QStringLiteral("the picture of page %1 is missing (%2)").arg(page).arg(QDir::toNativeSeparators(path)));
        }
        if (i > 0 && !printer->newPage()) {
            p.end();
            return fail(QStringLiteral("the printer stopped at page %1").arg(page));
        }
        p.fillRect(paper, Qt::white);
        // Whole page fitted and centred in the drawing area (the sheet, or its A5 area) — or, to
        // fill it for borderless printing, scaled to cover it with whatever sticks out cropped away.
        const QRectF target = pictureRectOnPaper(QSizeF(img.size()), area, fillSheet);
        p.save();
        p.setClipRect(area);
        p.drawImage(target, img);
        p.restore();
    }
    p.end();
    return true;
}

void MainWindow::chooseSavePdf() {
    if (m_bookPath.isEmpty() || !m_pages.hasPages()) return;
    const QFileInfo fi(m_bookPath);
    const QString suggested = fi.dir().filePath(fi.completeBaseName() + QStringLiteral("-preview.pdf"));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save PDF"), suggested, QStringLiteral("PDF files (*.pdf)"));
    if (path.isEmpty()) return;
    QString err;
    if (savePdfTo(path, &err)) {
        QMessageBox::information(this, QStringLiteral("Save PDF"),
                                 QStringLiteral("Saved %1 page(s) to:\n%2\n\nPage size: %3").arg(m_pages.pageCount()).arg(QDir::toNativeSeparators(path), m_pages.sizeLabel()));
    } else {
        QMessageBox::warning(this, QStringLiteral("Save PDF"), QStringLiteral("The PDF could not be saved:\n%1").arg(err));
    }
}

void MainWindow::log(const QString &line) {
    m_log->appendPlainText(QStringLiteral("%1  %2").arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), line));
}

void MainWindow::setBookLoaded(bool loaded) {
    for (QAction *a : {m_spellAct}) a->setEnabled(loaded);
    for (QWidget *w : {static_cast<QWidget *>(m_reformatBtn), static_cast<QWidget *>(m_htmlBtn), static_cast<QWidget *>(m_pdfBtn),
                       static_cast<QWidget *>(m_spellRunBtn), static_cast<QWidget *>(m_spellIgnoreBtn), static_cast<QWidget *>(m_spellClearBtn),
                       static_cast<QWidget *>(m_spellExportBtn), static_cast<QWidget *>(m_spellSaveCopyBtn), static_cast<QWidget *>(m_printBtn),
                       static_cast<QWidget *>(m_savePdfBtn), static_cast<QWidget *>(m_metaSaveBtn), static_cast<QWidget *>(m_tocRebuildBtn),
                       static_cast<QWidget *>(m_pageSpin), static_cast<QWidget *>(m_headerMode), static_cast<QWidget *>(m_pageNumbers),
                       static_cast<QWidget *>(m_firstPageNo), static_cast<QWidget *>(m_indentCheck), static_cast<QWidget *>(m_zoomCombo),
                       static_cast<QWidget *>(m_viewCombo)}) {
        if (w) w->setEnabled(loaded);
    }
    if (m_headerCustom) m_headerCustom->setEnabled(loaded && m_headerMode->currentData().toString() == QStringLiteral("custom"));
    if (m_chapterCombo && !loaded) m_chapterCombo->setEnabled(false);
    for (QPushButton *b : {m_prevBtn, m_nextBtn}) if (b) b->setEnabled(false);
}

bool MainWindow::ensureHost(QString *error) {
    if (m_host.isRunning()) return true;
    QString err;
    if (!m_host.start(m_hostPath, &err)) {
        if (error) *error = err;
        log(QStringLiteral("Host error: %1").arg(err));
        return false;
    }
    log(QStringLiteral("Rust host started (%1)").arg(m_host.hostPath()));
    return true;
}

// ---- report / validation / warnings ---------------------------------------

void MainWindow::fillWarnings(const QJsonArray &warnings) {
    m_warnList->clear();
    // While the details are folded away, the toggle still tells whether warnings exist.
    if (m_detailsToggle) {
        const int n = warnings.size();
        m_detailsToggle->setText(n == 0 ? QStringLiteral("Book details")
                                        : QStringLiteral("Book details · %1 warning%2").arg(n).arg(n == 1 ? QString() : QStringLiteral("s")));
    }
    const Theme::Colors &c = Theme::colors();
    if (warnings.isEmpty()) {
        auto *item = new QListWidgetItem(QStringLiteral("None — structure looks clean."));
        item->setForeground(QBrush(c.green));
        m_warnList->addItem(item);
        return;
    }
    for (const QJsonValue &w : warnings) {
        auto *item = new QListWidgetItem(QStringLiteral("• ") + w.toString());
        item->setForeground(QBrush(c.amber));
        m_warnList->addItem(item);
    }
}

void MainWindow::fillReport(const QJsonObject &report) {
    const QJsonObject meta = report.value(QStringLiteral("meta")).toObject();
    const QString title = meta.value(QStringLiteral("title")).toString();
    const QString creator = meta.value(QStringLiteral("creator")).toString();
    m_titleLabel->setText(title.isEmpty() ? QStringLiteral("(untitled)") : title);
    m_authorLabel->setText(creator.isEmpty() ? QStringLiteral("(author unknown)") : creator);
    m_pathLabel->setText(QDir::toNativeSeparators(report.value(QStringLiteral("file")).toString()));

    auto txt = [&](const QString &key, const QString &fallback = QStringLiteral("(none)")) {
        const QString v = report.value(key).toString();
        return v.isEmpty() ? fallback : v;
    };
    m_vLang->setText(meta.value(QStringLiteral("language")).toString(QStringLiteral("(none)")));
    m_vVersion->setText(txt(QStringLiteral("version")));
    m_vSize->setText(QStringLiteral("%1 · %2 files").arg(formatBytes(report.value(QStringLiteral("file_size_on_disk")).toInteger())).arg(report.value(QStringLiteral("file_count")).toInt()));
    m_vSpine->setText(QStringLiteral("%1 documents").arg(report.value(QStringLiteral("spine_count")).toInt()));
    m_vWords->setText(QStringLiteral("%1 (%2 images)").arg(compactNumber(report.value(QStringLiteral("total_words")).toInteger())).arg(report.value(QStringLiteral("total_images")).toInt()));
    m_vImages->setText(QStringLiteral("%1 in spine · %2 CSS file(s)").arg(report.value(QStringLiteral("total_images_in_spine")).toInt()).arg(report.value(QStringLiteral("css_files")).toInt()));
    const int toc = report.value(QStringLiteral("toc_entries")).toInt();
    m_vToc->setText(toc > 0 ? QStringLiteral("%1 entries (%2)").arg(toc).arg(report.value(QStringLiteral("toc_kind")).toString())
                            : QStringLiteral("none (%1)").arg(report.value(QStringLiteral("toc_kind")).toString()));
    if (report.value(QStringLiteral("mimetype_ok")).toBool()) {
        m_vMime->setText(QStringLiteral("OK"));
        m_vMime->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::colors().green.name()));
    } else {
        m_vMime->setText(QStringLiteral("INVALID"));
        m_vMime->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::colors().red.name()));
    }
    fillWarnings(report.value(QStringLiteral("warnings")).toArray());
}

void MainWindow::fillMetaForm() {
    if (!m_metaTitle) return;
    const QJsonObject meta = m_report.value(QStringLiteral("meta")).toObject();
    m_metaTitle->setText(meta.value(QStringLiteral("title")).toString());
    m_metaCreator->setText(meta.value(QStringLiteral("creator")).toString());
    m_metaLanguage->setText(meta.value(QStringLiteral("language")).toString());
    m_metaPublisher->setText(meta.value(QStringLiteral("publisher")).toString());
    m_metaDescription->setText(meta.value(QStringLiteral("description")).toString());
    m_metaRights->setText(meta.value(QStringLiteral("rights")).toString());
}

void MainWindow::fillValidation(const QJsonObject &validation) {
    m_lastValidation = validation;
    const QJsonArray checks = validation.value(QStringLiteral("checks")).toArray();
    const bool ok = validation.value(QStringLiteral("ok")).toBool();
    m_valTable->setRowCount(checks.size());
    const Theme::Colors &c = Theme::colors();
    for (int i = 0; i < checks.size(); ++i) {
        const QJsonObject ch = checks.at(i).toObject();
        const QString level = ch.value(QStringLiteral("level")).toString();
        QColor color = c.green;
        QString label = QStringLiteral("PASS");
        if (level == QStringLiteral("warn")) { color = c.amber; label = QStringLiteral("WARN"); }
        else if (level == QStringLiteral("fail")) { color = c.red; label = QStringLiteral("FAIL"); }
        auto *status = cell(label, Qt::AlignCenter);
        status->setForeground(QBrush(color));
        QFont bold = status->font();
        bold.setBold(true);
        status->setFont(bold);
        m_valTable->setItem(i, 0, status);
        m_valTable->setItem(i, 1, cell(ch.value(QStringLiteral("name")).toString()));
        auto *detail = cell(ch.value(QStringLiteral("detail")).toString());
        detail->setToolTip(detail->text());
        m_valTable->setItem(i, 2, detail);
        m_valTable->setRowHeight(i, 30);
    }
    m_valSummary->setText(ok ? QStringLiteral("No blocking problems — %1 checks ran.").arg(checks.size())
                             : QStringLiteral("Blocking problems found — see FAIL rows below."));
    setLabelState(m_valSummary, ok ? QStringLiteral("okText") : QStringLiteral("errorText"));
}

// ---- spell check ----------------------------------------------------------

void MainWindow::fillSpellTable(const QJsonObject &spellResult) {
    const QJsonObject summary = spellResult.value(QStringLiteral("summary")).toObject();
    const QJsonArray words = spellResult.value(QStringLiteral("words")).toArray();
    // Words already corrected in a saved copy (still in the open book) stay out of the table —
    // both those queued right now and those written by an earlier "Save corrected copy".
    QVector<int> rows;
    for (int i = 0; i < words.size(); ++i) {
        const QString word = words.at(i).toObject().value(QStringLiteral("word")).toString();
        bool fixed = m_correctedWords.contains(word, Qt::CaseInsensitive);
        for (int f = 0; !fixed && f < m_fixes.size(); ++f) fixed = word.compare(m_fixes.at(f).first, Qt::CaseInsensitive) == 0;
        if (!fixed) rows.append(i);
    }
    m_spellTable->setRowCount(rows.size());
    int r = 0;
    for (int idx : rows) {
        const int i = r++;
        const QJsonObject w = words.at(idx).toObject();
        const int count = w.value(QStringLiteral("count")).toInt();
        const int cap = w.value(QStringLiteral("capitalized_count")).toInt();
        auto *wordItem = cell(w.value(QStringLiteral("word")).toString());
        QFont bold = wordItem->font();
        bold.setBold(true);
        wordItem->setFont(bold);
        m_spellTable->setItem(i, 0, wordItem);
        m_spellTable->setItem(i, 1, cell(QString::number(count), Qt::AlignCenter));
        auto *note = cell(cap == count ? QStringLiteral("Cap") : QString());
        if (cap == count) note->setForeground(QBrush(Theme::colors().textDim));
        m_spellTable->setItem(i, 2, note);
        auto *ctx = cell(w.value(QStringLiteral("context")).toString());
        ctx->setToolTip(QStringLiteral("%1\nfirst seen in %2").arg(w.value(QStringLiteral("context")).toString(), w.value(QStringLiteral("sample_chapter")).toString()));
        m_spellTable->setItem(i, 3, ctx);
        m_spellTable->setRowHeight(i, 30);
    }
    const int tokens = summary.value(QStringLiteral("tokens")).toInt();
    const int chapters = summary.value(QStringLiteral("chapters")).toInt();
    const int unique = rows.size();
    const int occ = [&] {
        int n = 0;
        for (int idx : rows) n += words.at(idx).toObject().value(QStringLiteral("count")).toInt();
        return n;
    }();
    QString text = QStringLiteral("Checked %1 words across %2 spine documents. Not in dictionary: %3 unique word(s), %4 occurrence(s).")
                       .arg(compactNumber(tokens)).arg(chapters).arg(unique).arg(occ);
    if (!m_ignore.isEmpty()) text += QStringLiteral(" Ignoring: %1.").arg(m_ignore.join(QStringLiteral(", ")));
    m_spellSummary->setText(text);
    setLabelState(m_spellSummary, unique == 0 ? QStringLiteral("okText") : QStringLiteral("hint"));
}

bool MainWindow::spellTableHas(const QString &word) const {
    for (int i = 0; i < m_spellTable->rowCount(); ++i) {
        if (m_spellTable->item(i, 0) && m_spellTable->item(i, 0)->text() == word) return true;
    }
    return false;
}

bool MainWindow::selectSpellWord(const QString &word) {
    for (int i = 0; i < m_spellTable->rowCount(); ++i) {
        if (m_spellTable->item(i, 0) && m_spellTable->item(i, 0)->text() == word) {
            m_spellTable->selectRow(i);
            return true;
        }
    }
    return false;
}

void MainWindow::runSpellcheck() {
    if (m_bookPath.isEmpty()) return;
    QString err;
    if (!ensureHost(&err)) { if (!m_smoke) QMessageBox::critical(this, QStringLiteral("wide.print.book"), err); return; }
    QJsonArray ignore;
    for (const QString &w : m_ignore) ignore.append(w);
    const QJsonObject params{{QStringLiteral("ignore"), ignore}};
    const RpcReply reply = m_host.rpc().call(QStringLiteral("spell.check"), params);
    if (!reply.ok) {
        log(QStringLiteral("Spell check failed: %1").arg(reply.error));
        if (!m_smoke) QMessageBox::warning(this, QStringLiteral("Spell check"), reply.error);
        return;
    }
    const QJsonObject result = reply.result.toObject();
    fillSpellTable(result.value(QStringLiteral("result")).toObject());
    const QJsonObject summary = result.value(QStringLiteral("result")).toObject().value(QStringLiteral("summary")).toObject();
    log(QStringLiteral("Spell check: %1 words checked, %2 unknown word(s).")
            .arg(compactNumber(summary.value(QStringLiteral("tokens")).toInt())).arg(summary.value(QStringLiteral("unknown_unique")).toInt()));
    statusBar()->showMessage(QStringLiteral("Spell check complete."));
}

void MainWindow::ignoreSelected() {
    const QList<QTableWidgetItem *> selected = m_spellTable->selectedItems();
    if (selected.isEmpty()) {
        if (!m_smoke) statusBar()->showMessage(QStringLiteral("Select a word in the table first."), 4000);
        return;
    }
    const int row = selected.first()->row();
    if (QTableWidgetItem *item = m_spellTable->item(row, 0)) {
        const QString word = item->text();
        if (!m_ignore.contains(word)) m_ignore.append(word);
        QSettings().setValue(QStringLiteral("spell/ignore"), m_ignore); // remembered for every book
        log(QStringLiteral("Ignoring \"%1\"").arg(word));
        runSpellcheck();
    }
}

void MainWindow::clearIgnored() {
    if (m_ignore.isEmpty()) return;
    m_ignore.clear();
    QSettings().setValue(QStringLiteral("spell/ignore"), m_ignore);
    log(QStringLiteral("Ignore list cleared"));
    if (!m_bookPath.isEmpty()) runSpellcheck();
}

void MainWindow::exportSpellReport() {
    if (m_bookPath.isEmpty()) return;
    const QFileInfo fi(m_bookPath);
    const QString suggested = fi.dir().filePath(fi.completeBaseName() + QStringLiteral("-spellcheck.tsv"));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export spell-check report"), suggested, QStringLiteral("TSV files (*.tsv);;All files (*)"));
    if (path.isEmpty()) return;
    QString err;
    if (!ensureHost(&err)) { QMessageBox::critical(this, QStringLiteral("wide.print.book"), err); return; }
    QJsonArray ignore;
    for (const QString &w : m_ignore) ignore.append(w);
    const QJsonObject params{{QStringLiteral("output"), path}, {QStringLiteral("ignore"), ignore}};
    const RpcReply reply = m_host.rpc().call(QStringLiteral("spell.export"), params);
    if (!reply.ok) {
        log(QStringLiteral("Export failed: %1").arg(reply.error));
        QMessageBox::warning(this, QStringLiteral("Export report"), reply.error);
        return;
    }
    log(QStringLiteral("Spell report written: %1").arg(QDir::toNativeSeparators(path)));
    statusBar()->showMessage(QStringLiteral("Report saved."), 5000);
}

// ---- spell quick fix, metadata, table of contents ---------------------------

void MainWindow::updateFixLabel(const QString &message) {
    if (!m_fixLabel) return;
    if (!message.isEmpty()) {
        m_fixLabel->setText(message);
    } else if (m_fixes.isEmpty()) {
        m_fixLabel->setText(QStringLiteral("Select a word above, type its correction, then Add fix."));
    } else {
        QStringList parts;
        for (const QPair<QString, QString> &f : m_fixes) parts << QStringLiteral("%1 → %2").arg(f.first, f.second);
        m_fixLabel->setText(QStringLiteral("%1 fix(es) queued: %2 — then choose “Save corrected copy…”.").arg(m_fixes.size()).arg(parts.join(QStringLiteral(", "))));
    }
    m_fixLabel->setToolTip(m_fixLabel->text());
}

bool MainWindow::addSpellFix(const QString &from, const QString &to) {
    const QString a = from.trimmed();
    const QString b = to.trimmed();
    if (a.isEmpty() || b.isEmpty() || a.compare(b, Qt::CaseInsensitive) == 0) return false;
    for (QPair<QString, QString> &f : m_fixes) {
        if (f.first.compare(a, Qt::CaseInsensitive) == 0) {
            f.first = a;
            f.second = b;
            updateFixLabel();
            return true;
        }
    }
    m_fixes.append(qMakePair(a, b));
    updateFixLabel();
    return true;
}

void MainWindow::clearSpellFixes() {
    m_fixes.clear();
    updateFixLabel();
}

bool MainWindow::saveCorrectedCopyTo(const QString &output, QString *error) {
    if (m_bookPath.isEmpty()) { if (error) *error = QStringLiteral("no book is open"); return false; }
    if (m_fixes.isEmpty()) { if (error) *error = QStringLiteral("no spelling fixes are queued"); return false; }
    if (output.isEmpty()) { if (error) *error = QStringLiteral("no output path"); return false; }
    QString err;
    if (!ensureHost(&err)) { if (error) *error = err; return false; }
    QJsonArray fixes;
    for (const QPair<QString, QString> &f : m_fixes) fixes.append(QJsonObject{{QStringLiteral("from"), f.first}, {QStringLiteral("to"), f.second}});
    const QJsonObject params{{QStringLiteral("output"), QDir::toNativeSeparators(QFileInfo(output).absoluteFilePath())}, {QStringLiteral("fixes"), fixes}};
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RpcReply reply = m_host.rpc().call(QStringLiteral("book.fixSpell"), params);
    QApplication::restoreOverrideCursor();
    if (!reply.ok) {
        if (error) *error = reply.error;
        log(QStringLiteral("Corrected copy failed: %1").arg(reply.error));
        return false;
    }
    const QJsonObject res = reply.result.toObject();
    // The open book still has the typos, but these words are now corrected in the saved copy:
    // drop their rows so the table only lists what is still unfixed in the book itself.
    for (int row = m_spellTable->rowCount() - 1; row >= 0; --row) {
        QTableWidgetItem *it = m_spellTable->item(row, 0);
        if (!it) continue;
        for (const QPair<QString, QString> &f : m_fixes) {
            if (it->text().compare(f.first, Qt::CaseInsensitive) == 0) {
                m_spellTable->removeRow(row);
                break;
            }
        }
    }
    const QString msg = QStringLiteral("Saved corrected copy %1 — %2 replacement(s) in %3 document(s).")
                            .arg(QFileInfo(output).fileName())
                            .arg(res.value(QStringLiteral("replacements")).toInt())
                            .arg(res.value(QStringLiteral("docs")).toInt());
    log(QStringLiteral("%1 → %2 (%3)").arg(msg, QDir::toNativeSeparators(output), formatBytes(res.value(QStringLiteral("bytes")).toInteger())));
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(output).fileName()));
    for (const QPair<QString, QString> &f : m_fixes) {
        if (!m_correctedWords.contains(f.first, Qt::CaseInsensitive)) m_correctedWords.append(f.first);
    }
    m_fixes.clear();
    updateFixLabel(msg);
    return true;
}

void MainWindow::chooseSaveCorrectedCopy() {
    if (m_bookPath.isEmpty()) return;
    if (m_fixes.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Save corrected copy"), QStringLiteral("Queue at least one fix first: select a word, type its correction and choose “Add fix”."));
        return;
    }
    const QFileInfo fi(m_bookPath);
    const QString suggested = fi.dir().filePath(fi.completeBaseName() + QStringLiteral("-corrected.epub"));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save corrected copy"), suggested, QStringLiteral("EPUB books (*.epub)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).absoluteFilePath().compare(fi.absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, QStringLiteral("Save corrected copy"), QStringLiteral("Choose a different file name — the original stays untouched."));
        return;
    }
    QString err;
    if (saveCorrectedCopyTo(path, &err)) {
        QMessageBox::information(this, QStringLiteral("Corrected copy"), QStringLiteral("Saved the corrected copy to:\n%1\n\nThe open book still shows the original text.").arg(QDir::toNativeSeparators(path)));
    } else {
        QMessageBox::warning(this, QStringLiteral("Corrected copy"), err);
    }
}

bool MainWindow::saveMetadataCopyTo(const QString &output, QString *error) {
    if (m_bookPath.isEmpty()) { if (error) *error = QStringLiteral("no book is open"); return false; }
    if (output.isEmpty()) { if (error) *error = QStringLiteral("no output path"); return false; }
    QString err;
    if (!ensureHost(&err)) { if (error) *error = err; return false; }
    const QJsonObject meta = m_report.value(QStringLiteral("meta")).toObject();
    QJsonObject edit;
    QStringList changed;
    const struct { const char *key; QLineEdit *edit; } fields[] = {
        {"title", m_metaTitle}, {"creator", m_metaCreator}, {"language", m_metaLanguage},
        {"publisher", m_metaPublisher}, {"description", m_metaDescription}, {"rights", m_metaRights},
    };
    for (const auto &f : fields) {
        const QString key = QString::fromLatin1(f.key);
        const QString value = f.edit ? f.edit->text().trimmed() : QString();
        if (value != meta.value(key).toString().trimmed()) {
            edit.insert(key, value); // an emptied field removes that element from the OPF
            changed << key;
        }
    }
    if (edit.isEmpty()) {
        if (error) *error = QStringLiteral("nothing changed — edit a field first");
        return false;
    }
    const QJsonObject params{{QStringLiteral("output"), QDir::toNativeSeparators(QFileInfo(output).absoluteFilePath())}, {QStringLiteral("meta"), edit}};
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RpcReply reply = m_host.rpc().call(QStringLiteral("book.setMeta"), params);
    QApplication::restoreOverrideCursor();
    if (!reply.ok) {
        if (error) *error = reply.error;
        log(QStringLiteral("Metadata copy failed: %1").arg(reply.error));
        return false;
    }
    const QJsonObject res = reply.result.toObject();
    log(QStringLiteral("Metadata saved to copy %1 (%2) — fields: %3.").arg(QDir::toNativeSeparators(output), formatBytes(res.value(QStringLiteral("bytes")).toInteger()), changed.join(QStringLiteral(", "))));
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(output).fileName()));
    return true;
}

void MainWindow::chooseSaveMetadataCopy() {
    if (m_bookPath.isEmpty()) return;
    const QFileInfo fi(m_bookPath);
    const QString suggested = fi.dir().filePath(fi.completeBaseName() + QStringLiteral("-metadata.epub"));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save metadata to copy"), suggested, QStringLiteral("EPUB books (*.epub)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).absoluteFilePath().compare(fi.absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, QStringLiteral("Save metadata to copy"), QStringLiteral("Choose a different file name — the original stays untouched."));
        return;
    }
    QString err;
    if (saveMetadataCopyTo(path, &err)) {
        QMessageBox::information(this, QStringLiteral("Metadata saved"), QStringLiteral("Saved a copy with the edited metadata:\n%1\n\nThe open book keeps its original metadata.").arg(QDir::toNativeSeparators(path)));
    } else {
        QMessageBox::warning(this, QStringLiteral("Save metadata to copy"), err);
    }
}

bool MainWindow::rebuildTocTo(const QString &output, int maxLevel, QString *error) {
    if (m_bookPath.isEmpty()) { if (error) *error = QStringLiteral("no book is open"); return false; }
    if (output.isEmpty()) { if (error) *error = QStringLiteral("no output path"); return false; }
    QString err;
    if (!ensureHost(&err)) { if (error) *error = err; return false; }
    const QJsonObject params{
        {QStringLiteral("output"), QDir::toNativeSeparators(QFileInfo(output).absoluteFilePath())},
        {QStringLiteral("max_level"), qBound(1, maxLevel, 6)},
    };
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RpcReply reply = m_host.rpc().call(QStringLiteral("book.rebuildToc"), params);
    QApplication::restoreOverrideCursor();
    if (!reply.ok) {
        if (error) *error = reply.error;
        log(QStringLiteral("Rebuild TOC failed: %1").arg(reply.error));
        return false;
    }
    const QJsonObject res = reply.result.toObject();
    log(QStringLiteral("Table of contents rebuilt in %1: %2 entr(ies) in %3, %4 spine document(s) updated.")
            .arg(QDir::toNativeSeparators(output))
            .arg(res.value(QStringLiteral("entries")).toInt())
            .arg(res.value(QStringLiteral("nav_path")).toString())
            .arg(res.value(QStringLiteral("updated_docs")).toInt()));
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(output).fileName()));
    return true;
}

void MainWindow::chooseRebuildToc() {
    if (m_bookPath.isEmpty()) return;
    const QFileInfo fi(m_bookPath);
    const QString suggested = fi.dir().filePath(fi.completeBaseName() + QStringLiteral("-toc.epub"));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Rebuild table of contents"), suggested, QStringLiteral("EPUB books (*.epub)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).absoluteFilePath().compare(fi.absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, QStringLiteral("Rebuild table of contents"), QStringLiteral("Choose a different file name — the original stays untouched."));
        return;
    }
    QString err;
    if (rebuildTocTo(path, m_tocLevel->value(), &err)) {
        QMessageBox::information(this, QStringLiteral("Table of contents"), QStringLiteral("Rebuilt the navigation from the book's headings and saved a copy:\n%1\n\nThe open book keeps its original contents page.").arg(QDir::toNativeSeparators(path)));
    } else {
        QMessageBox::warning(this, QStringLiteral("Rebuild table of contents"), err);
    }
}

// ---- book open ------------------------------------------------------------

bool MainWindow::beginOpen(const QString &path) {
    m_openOk = false;
    m_openError.clear();
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile()) {
        m_openError = QStringLiteral("File not found: %1").arg(path);
        return false;
    }
    QString err;
    if (!ensureHost(&err)) {
        m_openError = err + QStringLiteral("\n\nThe helper program wide.print.book.cli.exe was not found next to wide.print.book.shell.exe. Keep the portable folder together (or set WPB_EXE to its path).");
        return false;
    }
    m_opening = true;
    m_openTimer.start();
    // Busy state: wait cursor, status message, and the window's controls locked until finishOpen().
    QApplication::setOverrideCursor(Qt::WaitCursor);
    statusBar()->showMessage(QStringLiteral("Opening %1…").arg(fi.fileName()));
    if (QWidget *central = centralWidget()) central->setEnabled(false);
    for (QAction *a : {m_openAct, m_importPdfAct, m_printPdfAct, m_spellAct, m_printAct, m_savePdfAct, m_findAct}) {
        if (a) a->setEnabled(false);
    }
    const QString abs = fi.absoluteFilePath();
    const QJsonObject params{{QStringLiteral("path"), QDir::toNativeSeparators(abs)}};
    m_host.rpc().callAsync(QStringLiteral("book.open"), params, [this, abs](const RpcReply &reply) { onBookOpened(abs, reply); });
    return true;
}

void MainWindow::openBookAsync(const QString &path) {
    if (m_opening) return;
    if (!beginOpen(path)) {
        const QString name = QFileInfo(path).fileName();
        log(QStringLiteral("Cannot open %1: %2").arg(name, m_openError));
        statusBar()->showMessage(QStringLiteral("Could not open %1").arg(name));
        if (!m_smoke) QMessageBox::warning(this, QStringLiteral("Open EPUB"), m_openError);
    }
}

void MainWindow::onBookOpened(const QString &absPath, const RpcReply &reply) {
    const QFileInfo fi(absPath);
    if (!reply.ok) {
        log(QStringLiteral("Cannot open %1: %2").arg(fi.fileName(), reply.error));
        statusBar()->showMessage(QStringLiteral("Could not open %1").arg(fi.fileName()));
        if (!m_smoke) QMessageBox::warning(this, QStringLiteral("Open EPUB"), reply.error);
        finishOpen(false, reply.error);
        return;
    }
    const QJsonObject res = reply.result.toObject();
    m_bookPath = absPath;
    m_report = res.value(QStringLiteral("report")).toObject();
    addRecentBook(m_bookPath);
    // This book's saved page recipe (or the global defaults when it has none yet).
    if (!loadBookSettings(m_bookPath)) loadSettings();
    fillReport(m_report);
    fillMetaForm();
    fillValidation(res.value(QStringLiteral("validation")).toObject());
    m_overview->setPlainText(res.value(QStringLiteral("text")).toString());
    m_spellTable->setRowCount(0);
    m_correctedWords.clear();
    clearSpellFixes();
    m_spellSummary->setText(QStringLiteral("Run a spell check to list words that are not in the dictionary."));
    setLabelState(m_spellSummary, QStringLiteral("hint"));
    m_layoutResult->setText(QStringLiteral("The EPUB keeps your text and images; a stylesheet with the page rules above is added to every chapter. The Preview tab shows these page rules and prints them directly (Print… / Save PDF…); print HTML and browser PDF use the same rules too."));
    setLabelState(m_layoutResult, QStringLiteral("hint"));

    // Preview / built-in printing: fetch the simplified chapters and paginate them.
    m_pages.setContent(QJsonObject());
    {
        const QSignalBlocker block(m_pageSpin);
        m_pageSpin->setRange(1, 1);
        m_pageSpin->setValue(1);
    }
    m_pageOfLabel->setText(QStringLiteral("of 0"));
    m_pageInfo->setText(QStringLiteral("Preparing pages…"));
    setLabelState(m_pageInfo, QStringLiteral("hint"));
    statusBar()->showMessage(QStringLiteral("Preparing pages for %1…").arg(fi.fileName()));
    m_host.rpc().callAsync(QStringLiteral("book.content"), QJsonObject(), [this, absPath](const RpcReply &contentReply) { onBookContent(absPath, contentReply); });
}

void MainWindow::onBookContent(const QString &absPath, const RpcReply &reply) {
    if (reply.ok) {
        m_pages.setContent(reply.result.toObject());
        if (m_pages.hasContent()) {
            syncPages();
        } else {
            m_pageInfo->setText(QStringLiteral("This book has no readable text to preview."));
            setLabelState(m_pageInfo, QStringLiteral("warnText"));
            m_pageLabel->setText(QStringLiteral("No readable text found in this EPUB."));
            renderPreviewPage();
        }
    } else {
        m_pageInfo->setText(QStringLiteral("Preview failed: %1").arg(reply.error));
        setLabelState(m_pageInfo, QStringLiteral("errorText"));
        m_pageLabel->setText(QStringLiteral("No preview available for this book."));
        renderPreviewPage();
        log(QStringLiteral("Preview content failed: %1").arg(reply.error));
    }

    const QFileInfo fi(absPath);
    setBookLoaded(true);
    m_tabs->setCurrentIndex(1); // open on Preview: the book's pages are what the reader wants first
    log(QStringLiteral("Opened %1 — %2 words, %3 spine documents, %4 warning(s) in %5 s.")
            .arg(fi.fileName()).arg(compactNumber(m_report.value(QStringLiteral("total_words")).toInteger()))
            .arg(m_report.value(QStringLiteral("spine_count")).toInt()).arg(m_report.value(QStringLiteral("warnings")).toArray().size())
            .arg(m_openTimer.elapsed() / 1000.0, 0, 'f', 1));
    statusBar()->showMessage(QStringLiteral("Loaded %1").arg(fi.fileName()));
    finishOpen(true, QString());
}

void MainWindow::clearBusy() {
    m_opening = false;
    if (QWidget *central = centralWidget()) central->setEnabled(true);
    QApplication::restoreOverrideCursor();
    if (m_openAct) m_openAct->setEnabled(true);
    if (m_importPdfAct) m_importPdfAct->setEnabled(true);
    if (m_printPdfAct) m_printPdfAct->setEnabled(true);
    if (m_spellAct) m_spellAct->setEnabled(!m_bookPath.isEmpty() && !m_report.isEmpty());
    for (QAction *a : {m_printAct, m_savePdfAct, m_findAct}) {
        if (a) a->setEnabled(true);
    }
}

void MainWindow::finishOpen(bool ok, const QString &error) {
    clearBusy();
    m_openOk = ok;
    m_openError = error;
    emit openSettled(ok, error);
}

bool MainWindow::openBook(const QString &path, QString *error) {
    if (m_opening) {
        if (error) *error = QStringLiteral("another book is still opening");
        return false;
    }
    if (!beginOpen(path)) {
        if (error) *error = m_openError;
        return false;
    }
    if (m_opening) {
        // Blocking callers (--book, smoke, tests): run a nested event loop until the open settles.
        // The callback may already have run synchronously (e.g. the host is not connected).
        QEventLoop loop;
        const QMetaObject::Connection conn = connect(this, &MainWindow::openSettled, &loop, [&loop](bool, const QString &) { loop.quit(); });
        loop.exec();
        disconnect(conn);
    }
    if (error) *error = m_openError;
    return m_openOk;
}

void MainWindow::chooseBook() {
    if (m_opening) return;
    const QString startDir = m_bookPath.isEmpty() ? QDir::currentPath() : QFileInfo(m_bookPath).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open EPUB"), startDir, QStringLiteral("EPUB books (*.epub);;All files (*)"));
    if (!path.isEmpty()) openBookAsync(path);
}

// ---- PDF import -----------------------------------------------------------

bool MainWindow::importPathsOk(const QString &input, const QString &output, QString *error) const {
    auto fail = [&](const QString &msg) {
        if (error) *error = msg;
        return false;
    };
    const QFileInfo fi(input), fo(output);
    if (input.trimmed().isEmpty() || !fi.exists() || !fi.isFile()) return fail(QStringLiteral("File not found: %1").arg(input));
    if (output.trimmed().isEmpty()) return fail(QStringLiteral("Choose where to save the imported EPUB copy."));
    if (fo.absoluteFilePath().compare(fi.absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        return fail(QStringLiteral("output path must differ from the input PDF — the PDF stays untouched"));
    }
    if (!m_bookPath.isEmpty() && fo.absoluteFilePath().compare(QFileInfo(m_bookPath).absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        return fail(QStringLiteral("output path must differ from the open book — it stays untouched"));
    }
    return true;
}

void MainWindow::logImportSummary(const QString &input, const QString &output, const QJsonObject &s) {
    log(QStringLiteral("Imported PDF %1 → %2 — %3 page(s): %4 chapter(s), %5 heading(s), %6 paragraph(s), %7 word(s), %8 page image(s).")
            .arg(QFileInfo(input).fileName(), QFileInfo(output).fileName())
            .arg(s.value(QStringLiteral("pages")).toInt())
            .arg(s.value(QStringLiteral("chapters")).toInt())
            .arg(s.value(QStringLiteral("headings")).toInt())
            .arg(s.value(QStringLiteral("paragraphs")).toInt())
            .arg(s.value(QStringLiteral("words")).toInt())
            .arg(s.value(QStringLiteral("images")).toInt()));
    for (const QJsonValue &w : s.value(QStringLiteral("warnings")).toArray()) {
        log(QStringLiteral("  note: %1").arg(w.toString()));
    }
}

bool MainWindow::importPdf(const QString &input, const QString &output, QString *error) {
    QString err;
    if (!importPathsOk(input, output, &err)) {
        log(QStringLiteral("Convert PDF to EPUB refused: %1").arg(err));
        if (error) *error = err;
        return false;
    }
    if (!ensureHost(&err)) {
        if (error) *error = err;
        return false;
    }
    const QString inAbs = QFileInfo(input).absoluteFilePath();
    const QString outAbs = QFileInfo(output).absoluteFilePath();
    const QJsonObject params{
        {QStringLiteral("input"), QDir::toNativeSeparators(inAbs)},
        {QStringLiteral("output"), QDir::toNativeSeparators(outAbs)},
    };
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RpcReply reply = m_host.rpc().call(QStringLiteral("pdf.import"), params);
    QApplication::restoreOverrideCursor();
    if (!reply.ok) {
        log(QStringLiteral("Convert PDF to EPUB failed for %1: %2").arg(QFileInfo(input).fileName(), reply.error));
        if (error) *error = reply.error;
        return false;
    }
    logImportSummary(inAbs, outAbs, reply.result.toObject());
    return true;
}

bool MainWindow::beginImportPdf(const QString &input, const QString &output) {
    m_openOk = false;
    m_openError.clear();
    QString err;
    if (!importPathsOk(input, output, &err)) {
        m_openError = err;
        return false;
    }
    if (!ensureHost(&err)) {
        m_openError = err + QStringLiteral("\n\nThe helper program wide.print.book.cli.exe was not found next to wide.print.book.shell.exe. Keep the portable folder together (or set WPB_EXE to its path).");
        return false;
    }
    const QFileInfo fi(input), fo(output);
    const QString inAbs = fi.absoluteFilePath();
    const QString outAbs = fo.absoluteFilePath();
    m_opening = true;
    m_openTimer.start();
    // The conversion runs in the host while the event loop keeps painting: same busy state as an open.
    QApplication::setOverrideCursor(Qt::WaitCursor);
    statusBar()->showMessage(QStringLiteral("Converting %1 to EPUB…").arg(fi.fileName()));
    if (QWidget *central = centralWidget()) central->setEnabled(false);
    for (QAction *a : {m_openAct, m_importPdfAct, m_printPdfAct, m_spellAct, m_printAct, m_savePdfAct, m_findAct}) {
        if (a) a->setEnabled(false);
    }
    const QJsonObject params{
        {QStringLiteral("input"), QDir::toNativeSeparators(inAbs)},
        {QStringLiteral("output"), QDir::toNativeSeparators(outAbs)},
    };
    m_host.rpc().callAsync(QStringLiteral("pdf.import"), params, [this, inAbs, outAbs](const RpcReply &reply) { onPdfImported(inAbs, outAbs, reply); });
    return true;
}

void MainWindow::importPdfAsync(const QString &input, const QString &output) {
    if (m_opening) return;
    if (!beginImportPdf(input, output)) {
        const QString name = QFileInfo(input).fileName();
        log(QStringLiteral("Cannot convert PDF %1: %2").arg(name, m_openError));
        statusBar()->showMessage(QStringLiteral("Could not convert %1").arg(name));
        if (!m_smoke) QMessageBox::warning(this, QStringLiteral("Convert PDF to EPUB"), m_openError);
    }
}

void MainWindow::onPdfImported(const QString &input, const QString &output, const RpcReply &reply) {
    const QFileInfo fi(input);
    if (!reply.ok) {
        log(QStringLiteral("Cannot convert PDF %1: %2").arg(fi.fileName(), reply.error));
        statusBar()->showMessage(QStringLiteral("Could not convert %1").arg(fi.fileName()));
        clearBusy();
        m_openError = reply.error;
        if (!m_smoke) QMessageBox::warning(this, QStringLiteral("Convert PDF to EPUB"), reply.error);
        return;
    }
    const QJsonObject summary = reply.result.toObject();
    logImportSummary(input, output, summary);
    const QJsonArray warnings = summary.value(QStringLiteral("warnings")).toArray();
    if (!m_smoke && !warnings.isEmpty()) {
        QStringList notes;
        for (const QJsonValue &w : warnings) notes << QStringLiteral("• %1").arg(w.toString());
        QMessageBox::information(this, QStringLiteral("Convert PDF to EPUB"),
                                 QStringLiteral("The PDF was converted to a reflowable EPUB copy with these notes:\n\n%1\n\nThe copy opens in the reader now; the PDF is left as it was.").arg(notes.join(QStringLiteral("\n"))));
    }
    // The conversion is done: release the busy state and open the new copy like any other book.
    clearBusy();
    openBookAsync(output);
}

void MainWindow::chooseImportPdf() {
    if (m_opening) return;
    const QString startDir = m_bookPath.isEmpty() ? QDir::currentPath() : QFileInfo(m_bookPath).absolutePath();
    const QString pdf = QFileDialog::getOpenFileName(this, QStringLiteral("Convert PDF to EPUB"), startDir, QStringLiteral("PDF files (*.pdf);;All files (*)"));
    if (pdf.isEmpty()) return;
    const QFileInfo fi(pdf);
    QString suggested = fi.dir().filePath(fi.completeBaseName() + QStringLiteral("-imported.epub"));
    if (!m_bookPath.isEmpty() && QFileInfo(suggested).absoluteFilePath().compare(QFileInfo(m_bookPath).absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        suggested = fi.dir().filePath(fi.completeBaseName() + QStringLiteral("-pdf.epub"));
    }
    const QString out = QFileDialog::getSaveFileName(this, QStringLiteral("Save the converted EPUB copy as"), suggested, QStringLiteral("EPUB books (*.epub)"));
    if (out.isEmpty()) return;
    QString err;
    if (!importPathsOk(pdf, out, &err)) {
        QMessageBox::warning(this, QStringLiteral("Convert PDF to EPUB"), err);
        return;
    }
    importPdfAsync(pdf, out);
}

// ---- direct PDF printing ---------------------------------------------------
// The PDF is printed as it is: the host renders the chosen pages to pictures in a temporary
// folder, those pictures go straight to the printer through the same print assistant as a book,
// and the folder is removed again. No EPUB is created and the PDF file is only read.

void MainWindow::choosePrintPdf() {
    if (m_opening) return;
    const QString startDir = m_bookPath.isEmpty() ? QDir::currentPath() : QFileInfo(m_bookPath).absolutePath();
    const QString pdf = QFileDialog::getOpenFileName(this, QStringLiteral("Print PDF"), startDir, QStringLiteral("PDF files (*.pdf);;All files (*)"));
    if (!pdf.isEmpty()) startPrintPdf(pdf);
}

bool MainWindow::pdfPageInfo(const QString &input, int *pages, QString *title, QString *error) {
    auto fail = [&](const QString &msg) {
        log(QStringLiteral("PDF info failed for %1: %2").arg(QFileInfo(input).fileName(), msg));
        if (error) *error = msg;
        return false;
    };
    if (input.trimmed().isEmpty() || !QFileInfo(input).isFile()) return fail(QStringLiteral("File not found: %1").arg(input));
    QString err;
    if (!ensureHost(&err)) return fail(err);
    const QJsonObject params{{QStringLiteral("input"), QDir::toNativeSeparators(QFileInfo(input).absoluteFilePath())}};
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RpcReply reply = m_host.rpc().call(QStringLiteral("pdf.info"), params);
    QApplication::restoreOverrideCursor();
    if (!reply.ok) return fail(reply.error);
    const QJsonObject res = reply.result.toObject();
    if (pages) *pages = res.value(QStringLiteral("pages")).toInt();
    if (title) *title = res.value(QStringLiteral("title")).toString();
    return true;
}

bool MainWindow::renderPdfPages(const QString &input, const QVector<int> &pages, const QString &outDir, QJsonObject *result, QString *error) {
    auto fail = [&](const QString &msg) {
        log(QStringLiteral("PDF page rendering failed for %1: %2").arg(QFileInfo(input).fileName(), msg));
        if (error) *error = msg;
        return false;
    };
    if (input.trimmed().isEmpty() || !QFileInfo(input).isFile()) return fail(QStringLiteral("File not found: %1").arg(input));
    if (outDir.trimmed().isEmpty()) return fail(QStringLiteral("no folder chosen for the page pictures"));
    QString err;
    if (!ensureHost(&err)) return fail(err);
    QJsonArray list;
    for (int p : pages) list.append(p);
    const QJsonObject params{
        {QStringLiteral("input"), QDir::toNativeSeparators(QFileInfo(input).absoluteFilePath())},
        {QStringLiteral("out_dir"), QDir::toNativeSeparators(QFileInfo(outDir).absoluteFilePath())},
        {QStringLiteral("pages"), list}, // empty = every page
    };
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RpcReply reply = m_host.rpc().call(QStringLiteral("pdf.render"), params);
    QApplication::restoreOverrideCursor();
    if (!reply.ok) return fail(reply.error);
    if (result) *result = reply.result.toObject();
    return true;
}

bool MainWindow::beginPdfRender(const QString &input, const QVector<int> &pages, const QString &outDir, const std::function<void(const RpcReply &)> &done) {
    m_pdfRenderOk = false;
    m_pdfRenderError.clear();
    const QFileInfo fi(input);
    auto refuse = [&](const QString &msg) {
        m_pdfRenderError = msg;
        log(QStringLiteral("Cannot render PDF %1: %2").arg(fi.fileName(), msg));
        return false;
    };
    if (m_opening) return refuse(QStringLiteral("another job is still running"));
    if (input.trimmed().isEmpty() || !fi.isFile()) return refuse(QStringLiteral("File not found: %1").arg(input));
    if (outDir.trimmed().isEmpty()) return refuse(QStringLiteral("no folder chosen for the page pictures"));
    QString err;
    if (!ensureHost(&err)) return refuse(err);
    QJsonArray list;
    for (int p : pages) list.append(p);
    const QJsonObject params{
        {QStringLiteral("input"), QDir::toNativeSeparators(fi.absoluteFilePath())},
        {QStringLiteral("out_dir"), QDir::toNativeSeparators(QFileInfo(outDir).absoluteFilePath())},
        {QStringLiteral("pages"), list}, // empty = every page
    };
    m_opening = true;
    m_openTimer.start();
    // The host renders the pages while the event loop keeps painting: the same busy state as an open.
    QApplication::setOverrideCursor(Qt::WaitCursor);
    statusBar()->showMessage(QStringLiteral("Preparing %1 for printing…").arg(fi.fileName()));
    if (QWidget *central = centralWidget()) central->setEnabled(false);
    for (QAction *a : {m_openAct, m_importPdfAct, m_printPdfAct, m_spellAct, m_printAct, m_savePdfAct, m_findAct}) {
        if (a) a->setEnabled(false);
    }
    m_host.rpc().callAsync(QStringLiteral("pdf.render"), params, [this, done](const RpcReply &reply) {
        clearBusy();
        m_pdfRenderOk = reply.ok;
        m_pdfRenderError = reply.ok ? QString() : reply.error;
        if (!reply.ok) log(QStringLiteral("PDF page rendering failed: %1").arg(reply.error));
        emit pdfRenderSettled(reply.ok, m_pdfRenderError);
        if (done) done(reply);
    });
    return true;
}

bool MainWindow::beginRenderPdfPages(const QString &input, const QVector<int> &pages, const QString &outDir) {
    return beginPdfRender(input, pages, outDir, std::function<void(const RpcReply &)>());
}

void MainWindow::startPrintPdf(const QString &input) {
    if (m_opening) return;
    const QFileInfo fi(input);
    auto refuse = [&](const QString &msg) {
        log(QStringLiteral("Cannot print PDF %1: %2").arg(fi.fileName(), msg));
        statusBar()->showMessage(QStringLiteral("Could not print %1").arg(fi.fileName()));
        if (!m_smoke) QMessageBox::warning(this, QStringLiteral("Print PDF"), msg);
    };
    if (input.trimmed().isEmpty() || !fi.isFile()) { refuse(QStringLiteral("File not found: %1").arg(input)); return; }
    int pageCount = 0;
    QString title, err;
    if (!pdfPageInfo(input, &pageCount, &title, &err)) { refuse(err); return; }
    if (pageCount <= 0) { refuse(QStringLiteral("This PDF has no pages.")); return; }
    if (title.trimmed().isEmpty()) title = fi.completeBaseName();
    // The same print assistant as for books: printer, side mode, page selection, sheet table —
    // plus, for PDFs, the choice to fill the whole sheet (cropped) for borderless printing.
    PrintAssistantDialog dialog(pageCount, title, this);
    dialog.setFillSheetAvailable(true);
    dialog.setFillSheet(m_printPdfFill);
    dialog.setA5Area(m_printA5Area);
    dialog.setSideMode(m_printSide);
    dialog.setAllPages(m_printAll);
    dialog.setPagesText(m_printPages);
    dialog.setParity(m_printParity);
    dialog.setExcludedText(m_printExclude);
    if (dialog.exec() != QDialog::Accepted) {
        statusBar()->showMessage(QStringLiteral("Printing cancelled."), 3000);
        return;
    }
    const QVector<int> pages = dialog.selectedPages();
    const QString printerName = dialog.printerName();
    if (pages.isEmpty() || printerName.isEmpty()) return;
    // Remember the choices for the next Print… / Print PDF… (the printer itself is not stored).
    m_printSide = dialog.sideMode();
    m_printAll = dialog.allPages();
    m_printPages = dialog.pagesText().trimmed();
    m_printParity = dialog.parity();
    m_printExclude = dialog.excludedText().trimmed();
    m_printPdfFill = dialog.fillSheet();
    m_printA5Area = dialog.a5Area();

    // The host renders only the chosen pages; when the pictures are ready the same pages are sent
    // straight to the printer, on the paper chosen in Properties… (if any; with the A5 area it is
    // the printer's own paper). Nothing here converts the PDF.
    const QString outDir = QDir::temp().filePath(QStringLiteral("wpb-pdf-print-%1").arg(QCoreApplication::applicationPid()));
    QDir(outDir).removeRecursively();
    const PrintSideMode mode = m_printSide;
    const bool fillSheet = m_printPdfFill;
    const bool a5Area = m_printA5Area;
    const QPageLayout pageLayout = dialog.hasPageLayout() ? dialog.pageLayout() : QPageLayout();
    const bool started = beginPdfRender(input, pages, outDir, [this, input, pageCount, pages, printerName, mode, fillSheet, a5Area, pageLayout, outDir](const RpcReply &reply) {
        finishPrintPdf(input, pageCount, pages, printerName, mode, fillSheet, a5Area, pageLayout, outDir, reply);
    });
    if (!started) {
        refuse(m_pdfRenderError);
        QDir(outDir).removeRecursively();
    }
}

void MainWindow::finishPrintPdf(const QString &input, int pageCount, const QVector<int> &pages, const QString &printerName, PrintSideMode mode, bool fillSheet, bool a5Area,
                                const QPageLayout &pageLayout, const QString &outDir, const RpcReply &reply) {
    const QString name = QFileInfo(input).fileName();
    QString err;
    auto fail = [&](const QString &msg) {
        log(QStringLiteral("Printing PDF %1 failed: %2").arg(name, msg));
        statusBar()->showMessage(QStringLiteral("Could not print %1").arg(name));
        if (!m_smoke) QMessageBox::warning(this, QStringLiteral("Print PDF"), QStringLiteral("The PDF could not be printed:\n%1").arg(msg));
    };
    if (!reply.ok) {
        fail(reply.error);
    } else {
        // The PDF itself was only read; the page pictures live in a temporary folder that is
        // removed again as soon as the job is done.
        const PrintOutcome outcome = runPdfPrintJob(input, pageCount, printerName, pages, mode, outDir, fillSheet, a5Area, pageLayout, &err);
        if (outcome == PrintOutcome::Failed) {
            fail(err);
        } else if (outcome == PrintOutcome::Done) {
            log(QStringLiteral("PDF %1 printed directly — the PDF was only read and no EPUB was made.").arg(name));
            statusBar()->showMessage(QStringLiteral("Sent %1 to the printer — no EPUB was made.").arg(name), 5000);
        } else {
            statusBar()->showMessage(QStringLiteral("Printing stopped after the front sides — see the activity log."), 5000);
        }
    }
    QDir(outDir).removeRecursively();
}

MainWindow::PdfAction MainWindow::askPdfAction(const QString &path) {
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(QStringLiteral("PDF file"));
    box.setText(QStringLiteral("“%1” is a PDF, not an EPUB.").arg(QFileInfo(path).fileName()));
    box.setInformativeText(QStringLiteral("Print it as it is (no EPUB is made), or convert a copy to EPUB and open that?\n\nThe PDF itself is only read either way."));
    QPushButton *printBtn = box.addButton(QStringLiteral("Print PDF…"), QMessageBox::AcceptRole);
    QPushButton *convertBtn = box.addButton(QStringLiteral("Convert to EPUB…"), QMessageBox::ActionRole);
    QPushButton *cancelBtn = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(printBtn);
    box.setEscapeButton(cancelBtn);
    box.exec();
    if (box.clickedButton() == printBtn) return PdfAction::Print;
    if (box.clickedButton() == convertBtn) return PdfAction::Convert;
    return PdfAction::None;
}

// ---- reformat / print -----------------------------------------------------

bool MainWindow::reformatTo(const QString &output, QString *error) {
    if (m_bookPath.isEmpty()) { if (error) *error = QStringLiteral("no book is open"); return false; }
    QString err;
    if (!ensureHost(&err)) { if (error) *error = err; return false; }
    QJsonObject params = layoutParams();
    params.insert(QStringLiteral("output"), QDir::toNativeSeparators(QFileInfo(output).absoluteFilePath()));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RpcReply reply = m_host.rpc().call(QStringLiteral("book.reformat"), params);
    QApplication::restoreOverrideCursor();
    if (!reply.ok) {
        log(QStringLiteral("Reformat failed: %1").arg(reply.error));
        m_layoutResult->setText(QStringLiteral("Reformat failed: %1").arg(reply.error));
        setLabelState(m_layoutResult, QStringLiteral("errorText"));
        if (error) *error = reply.error;
        return false;
    }
    const QJsonObject res = reply.result.toObject();
    const QJsonObject spec = res.value(QStringLiteral("spec")).toObject();
    const QString summary = QStringLiteral("Reformatted to %1 (%2 × %3 mm) — style injected into %4 spine document(s)%5.")
                                .arg(spec.value(QStringLiteral("size_name")).toString())
                                .arg(spec.value(QStringLiteral("w")).toDouble())
                                .arg(spec.value(QStringLiteral("h")).toDouble())
                                .arg(res.value(QStringLiteral("touched")).toInt())
                                .arg(res.value(QStringLiteral("skipped")).toArray().isEmpty() ? QString() : QStringLiteral(", %1 skipped").arg(res.value(QStringLiteral("skipped")).toArray().size()));
    m_layoutResult->setText(QStringLiteral("%1\nSaved: %2").arg(summary, QDir::toNativeSeparators(output)));
    setLabelState(m_layoutResult, QStringLiteral("okText"));
    log(QStringLiteral("%1 → %2 (%3)").arg(summary, QDir::toNativeSeparators(output), formatBytes(res.value(QStringLiteral("bytes")).toInteger())));
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(output).fileName()));
    return true;
}

bool MainWindow::buildPrintHtmlTo(const QString &outputDir, QString *error) {
    if (m_bookPath.isEmpty()) { if (error) *error = QStringLiteral("no book is open"); return false; }
    QString err;
    if (!ensureHost(&err)) { if (error) *error = err; return false; }
    QJsonObject params = layoutParams();
    params.insert(QStringLiteral("output_dir"), QDir::toNativeSeparators(QFileInfo(outputDir).absoluteFilePath()));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RpcReply reply = m_host.rpc().call(QStringLiteral("print.html"), params);
    QApplication::restoreOverrideCursor();
    if (!reply.ok) {
        log(QStringLiteral("Print HTML failed: %1").arg(reply.error));
        m_layoutResult->setText(QStringLiteral("Print HTML failed: %1").arg(reply.error));
        setLabelState(m_layoutResult, QStringLiteral("errorText"));
        if (error) *error = reply.error;
        return false;
    }
    const QJsonObject res = reply.result.toObject();
    m_layoutResult->setText(QStringLiteral("Print HTML ready: %1\nOpen it in Chrome or Edge → Print → Save as PDF to get a %2 PDF.")
                                .arg(QDir::toNativeSeparators(res.value(QStringLiteral("html_path")).toString()), res.value(QStringLiteral("spec")).toObject().value(QStringLiteral("size_name")).toString()));
    setLabelState(m_layoutResult, QStringLiteral("okText"));
    log(QStringLiteral("Print HTML: %1 (%2 chapter(s), %3 asset(s), %4 warning(s)).")
            .arg(QDir::toNativeSeparators(res.value(QStringLiteral("html_path")).toString()))
            .arg(res.value(QStringLiteral("sections")).toInt()).arg(res.value(QStringLiteral("assets")).toArray().size())
            .arg(res.value(QStringLiteral("warnings")).toArray().size()));
    statusBar()->showMessage(QStringLiteral("Print HTML ready."));
    return true;
}

QJsonObject MainWindow::exportPdfTo(const QString &output) {
    if (m_bookPath.isEmpty()) return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("no book is open")}};
    QString err;
    if (!ensureHost(&err)) return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), err}};
    QJsonObject params = layoutParams();
    params.insert(QStringLiteral("output"), QDir::toNativeSeparators(QFileInfo(output).absoluteFilePath()));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RpcReply reply = m_host.rpc().call(QStringLiteral("print.pdf"), params);
    QApplication::restoreOverrideCursor();
    if (!reply.ok) {
        log(QStringLiteral("Print PDF failed: %1").arg(reply.error));
        m_layoutResult->setText(QStringLiteral("Print PDF failed: %1").arg(reply.error));
        setLabelState(m_layoutResult, QStringLiteral("errorText"));
        return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), reply.error}};
    }
    const QJsonObject res = reply.result.toObject();
    if (res.value(QStringLiteral("ok")).toBool()) {
        m_layoutResult->setText(QStringLiteral("Print PDF saved: %1 (%2, rendered by %3).")
                                    .arg(QDir::toNativeSeparators(output), formatBytes(res.value(QStringLiteral("pdf_bytes")).toInteger()), res.value(QStringLiteral("browser")).toString()));
        setLabelState(m_layoutResult, QStringLiteral("okText"));
        log(QStringLiteral("Print PDF: %1 (%2, %3).").arg(QDir::toNativeSeparators(output), formatBytes(res.value(QStringLiteral("pdf_bytes")).toInteger()), res.value(QStringLiteral("browser")).toString()));
        statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(output).fileName()));
    } else {
        const QString why = res.value(QStringLiteral("error")).toString();
        log(QStringLiteral("Print PDF not rendered: %1").arg(why));
        m_layoutResult->setText(QStringLiteral("%1\nThe print HTML was kept: %2 — open it in Chrome or Edge → Print → Save as PDF.")
                                    .arg(why, QDir::toNativeSeparators(res.value(QStringLiteral("html_path")).toString())));
        setLabelState(m_layoutResult, QStringLiteral("warnText"));
    }
    return res;
}

void MainWindow::chooseReformat() {
    if (m_bookPath.isEmpty()) return;
    const QFileInfo fi(m_bookPath);
    const QString suggested = fi.dir().filePath(QStringLiteral("%1-%2.epub").arg(fi.completeBaseName(), currentSizeTag()));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save reformatted EPUB"), suggested, QStringLiteral("EPUB books (*.epub)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).absoluteFilePath() == fi.absoluteFilePath()) {
        QMessageBox::warning(this, QStringLiteral("Reformat"), QStringLiteral("Choose a different file name — the original stays untouched."));
        return;
    }
    if (reformatTo(path)) {
        QMessageBox::information(this, QStringLiteral("Reformatted"), QStringLiteral("Saved:\n%1").arg(QDir::toNativeSeparators(path)));
    } else {
        QMessageBox::warning(this, QStringLiteral("Reformat"), m_layoutResult->text());
    }
}

void MainWindow::choosePrintHtml() {
    if (m_bookPath.isEmpty()) return;
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Choose a folder for the print HTML"), QFileInfo(m_bookPath).absolutePath());
    if (dir.isEmpty()) return;
    if (buildPrintHtmlTo(dir)) {
        QMessageBox::information(this, QStringLiteral("Print HTML"), m_layoutResult->text());
    } else {
        QMessageBox::warning(this, QStringLiteral("Print HTML"), m_layoutResult->text());
    }
}

void MainWindow::choosePdf() {
    if (m_bookPath.isEmpty()) return;
    const QFileInfo fi(m_bookPath);
    const QString suggested = fi.dir().filePath(QStringLiteral("%1-print.pdf").arg(fi.completeBaseName()));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export print PDF"), suggested, QStringLiteral("PDF files (*.pdf)"));
    if (path.isEmpty()) return;
    const QJsonObject res = exportPdfTo(path);
    if (res.value(QStringLiteral("ok")).toBool()) {
        QMessageBox::information(this, QStringLiteral("Print PDF"), m_layoutResult->text());
        return;
    }
    const QString htmlPath = res.value(QStringLiteral("html_path")).toString();
    QMessageBox box(this);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(QStringLiteral("Print PDF"));
    box.setText(QStringLiteral("The PDF was not rendered automatically."));
    box.setInformativeText(res.value(QStringLiteral("error")).toString() + QStringLiteral("\n\nThe print HTML was kept and follows the CSS page size. Open it in Chrome or Edge → Print → Save as PDF."));
    QPushButton *open = box.addButton(QStringLiteral("Open print HTML"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Close);
    box.exec();
    if (box.clickedButton() == open && !htmlPath.isEmpty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(htmlPath));
    }
}

void MainWindow::toggleTheme(bool checked) {
    setThemeDark(!checked);
}

// ---- drag & drop ----------------------------------------------------------

void MainWindow::closeEvent(QCloseEvent *event) {
    saveSettings(); // layout, print settings, ignore list and recent books survive a restart
    QMainWindow::closeEvent(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            const QString lower = url.toLocalFile().toLower();
            if (url.isLocalFile() && (lower.endsWith(QStringLiteral(".epub")) || lower.endsWith(QStringLiteral(".pdf")))) {
                event->acceptProposedAction();
                return;
            }
        }
    }
}

void MainWindow::dropEvent(QDropEvent *event) {
    if (m_opening) return;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QString path = url.toLocalFile();
        const QString lower = path.toLower();
        if (lower.endsWith(QStringLiteral(".epub"))) {
            event->acceptProposedAction();
            openBookAsync(path);
            return;
        }
        if (lower.endsWith(QStringLiteral(".pdf"))) {
            // A dropped PDF is never converted on its own: ask whether to print it as it is or to
            // convert a copy to EPUB (Cancel changes nothing). When converting, the copy is written
            // next to the PDF (<name>-imported.epub) and opened.
            event->acceptProposedAction();
            const PdfAction action = askPdfAction(path);
            if (action == PdfAction::Print) {
                startPrintPdf(path);
            } else if (action == PdfAction::Convert) {
                const QFileInfo fi(path);
                QString out = fi.dir().filePath(fi.completeBaseName() + QStringLiteral("-imported.epub"));
                if (!m_bookPath.isEmpty() && QFileInfo(out).absoluteFilePath().compare(QFileInfo(m_bookPath).absoluteFilePath(), Qt::CaseInsensitive) == 0) {
                    out = fi.dir().filePath(fi.completeBaseName() + QStringLiteral("-pdf.epub"));
                }
                importPdfAsync(path, out);
            }
            return;
        }
    }
}

// ---- headless smoke -------------------------------------------------------

bool MainWindow::runSmoke(const QString &screenshotPath) {
    int passed = 0;
    QStringList failures;
    auto check = [&](bool cond, const QString &what) {
        if (cond) ++passed; else failures << what;
        log(QStringLiteral("%1 %2").arg(cond ? QStringLiteral("ok   ") : QStringLiteral("FAIL "), what));
    };

    check(!m_bookPath.isEmpty(), QStringLiteral("book path given"));
    check(!m_report.isEmpty(), QStringLiteral("book opened through the Rust host"));
    check(m_report.value(QStringLiteral("spine_count")).toInt() == 3, QStringLiteral("report: 3 spine documents"));
    check(m_report.value(QStringLiteral("total_words")).toInt() > 100, QStringLiteral("report: words counted"));
    check(m_report.value(QStringLiteral("mimetype_ok")).toBool(), QStringLiteral("report: mimetype ok"));
    check(m_report.value(QStringLiteral("warnings")).toArray().isEmpty(), QStringLiteral("report: no warnings for the sample"));
    check(m_valTable->rowCount() >= 9, QStringLiteral("validation table filled"));
    check(m_overview->toPlainText().contains(QStringLiteral("EPUB report")), QStringLiteral("overview text shown"));
    check(m_vWords->text().contains(QStringLiteral("images")), QStringLiteral("metadata panel filled"));
    check(recentBooks().size() == 1 && m_recentList->count() == 1 && m_recentList->item(0)->toolTip().endsWith(QStringLiteral("sample-book.epub"), Qt::CaseInsensitive),
          QStringLiteral("recent books: the opened book is listed"));
    // minimal window: the activity log and the book details stay folded away until asked for,
    // and a freshly opened book lands on Preview instead of the report
    check(!m_activityAct->isChecked() && !m_logPane->isVisible() && m_detailsToggle && !m_detailsToggle->isChecked() && !m_detailsBox->isVisible()
              && m_detailsToggle->text() == QStringLiteral("Book details") && m_tabs->currentIndex() == 1,
          QStringLiteral("minimal window: activity log hidden, book details folded, the book opens on Preview"));
    m_activityAct->trigger();
    const bool logShown = m_logPane->isVisible() && m_log->isVisible() && m_log->toPlainText().contains(QStringLiteral("Opened sample-book.epub"));
    m_activityAct->trigger();
    m_detailsToggle->click();
    QApplication::processEvents();
    const bool detailsShown = m_detailsBox->isVisible() && m_vWords->isVisible() && m_pathLabel->isVisible() && m_warnList->isVisible();
    if (m_smokeTabs && !screenshotPath.isEmpty()) {
        // visual proof of the unfolded left panel: smoke-<theme>-details.png
        const QFileInfo si(screenshotPath);
        const QString base = si.dir().filePath(si.completeBaseName());
        grab().save(base + QStringLiteral("-details.png"));
    }
    m_detailsToggle->click();
    QApplication::processEvents();
    check(logShown && !m_logPane->isVisible() && detailsShown && !m_detailsBox->isVisible() && m_detailsToggle->arrowType() == Qt::RightArrow,
          QStringLiteral("minimal window: Activity shows the log, Book details unfolds path / facts / warnings, and both fold away again"));
    const QJsonObject metaObj = m_report.value(QStringLiteral("meta")).toObject();
    const QString bookTitle = metaObj.value(QStringLiteral("title")).toString();
    const QString bookAuthor = metaObj.value(QStringLiteral("creator")).toString();
    check(m_metaTitle->text() == bookTitle && m_metaCreator->text() == bookAuthor && m_metaLanguage->text() == QStringLiteral("en"),
          QStringLiteral("metadata editor: form filled from the open book's metadata"));
    const QString tempDir = QDir::temp().filePath(QStringLiteral("wpb-smoke-%1").arg(QCoreApplication::applicationPid()));
    QDir().mkpath(tempDir);
    QString err;

    // spell check
    runSpellcheck();
    check(m_spellTable->rowCount() >= 3, QStringLiteral("spell check: table filled"));
    check(spellTableHas(QStringLiteral("teh")) && spellTableHas(QStringLiteral("recieved")) && spellTableHas(QStringLiteral("gardian")), QStringLiteral("spell check: planted typos listed"));
    check(!spellTableHas(QStringLiteral("lighthouse")), QStringLiteral("spell check: ordinary words not listed"));
    check(selectSpellWord(QStringLiteral("teh")), QStringLiteral("spell check: select \"teh\""));
    ignoreSelected();
    check(!spellTableHas(QStringLiteral("teh")), QStringLiteral("spell check: ignored word dropped from list"));
    clearIgnored();
    check(spellTableHas(QStringLiteral("teh")), QStringLiteral("spell check: ignore list cleared"));

    // spell quick fix: queue corrections and save a corrected copy (the open book stays as it is)
    check(!addSpellFix(QStringLiteral("teh"), QStringLiteral("teh")) && !addSpellFix(QString(), QStringLiteral("x")) && !addSpellFix(QStringLiteral("teh"), QStringLiteral("  ")),
          QStringLiteral("spell fix: empty or unchanged fixes refused"));
    check(addSpellFix(QStringLiteral("teh"), QStringLiteral("the")) && addSpellFix(QStringLiteral("recieved"), QStringLiteral("received")) && addSpellFix(QStringLiteral("gardian"), QStringLiteral("guardian")) && pendingFixCount() == 3,
          QStringLiteral("spell fix: three fixes queued"));
    check(addSpellFix(QStringLiteral("Teh"), QStringLiteral("the")) && pendingFixCount() == 3, QStringLiteral("spell fix: queuing the same word again replaces its correction"));
    clearSpellFixes();
    check(pendingFixCount() == 0, QStringLiteral("spell fix: clearing an unsaved queue drops the fixes"));
    // the ignore list is remembered in QSettings (a word still listed in the table is needed, so this
    // runs before the corrected copy hides the three typos)
    selectSpellWord(QStringLiteral("teh"));
    ignoreSelected();
    saveSettings();
    m_ignore.clear();
    loadSettings();
    runSpellcheck();
    check(m_ignore.contains(QStringLiteral("teh")) && !spellTableHas(QStringLiteral("teh")), QStringLiteral("spell check: ignore list persisted in QSettings and restored"));
    clearIgnored();
    check(spellTableHas(QStringLiteral("teh")), QStringLiteral("spell check: ignore list cleared again"));
    // queue the three fixes again and save the corrected copy
    check(addSpellFix(QStringLiteral("teh"), QStringLiteral("the")) && addSpellFix(QStringLiteral("recieved"), QStringLiteral("received")) && addSpellFix(QStringLiteral("gardian"), QStringLiteral("guardian")) && pendingFixCount() == 3,
          QStringLiteral("spell fix: three fixes queued again"));
    err.clear();
    check(!saveCorrectedCopyTo(m_bookPath, &err) && err.contains(QStringLiteral("must differ")) && pendingFixCount() == 3, QStringLiteral("spell fix: saving over the open book is refused and the queue is kept"));
    const QString corrected = QDir(tempDir).filePath(QStringLiteral("sample-corrected.epub"));
    QFile::remove(corrected);
    err.clear();
    const bool correctedOk = saveCorrectedCopyTo(corrected, &err);
    check(correctedOk && QFileInfo(corrected).size() > 1000, QStringLiteral("spell fix: corrected copy saved (%1)").arg(QFileInfo(corrected).size()));
    check(correctedOk && pendingFixCount() == 0 && m_fixLabel->text().contains(QStringLiteral("3 replacement(s) in 2 document(s)")), QStringLiteral("spell fix: host applied 3 replacements in 2 documents"));
    check(!spellTableHas(QStringLiteral("teh")) && !spellTableHas(QStringLiteral("recieved")) && !spellTableHas(QStringLiteral("gardian")), QStringLiteral("spell fix: corrected words leave the table"));
    runSpellcheck();
    check(!spellTableHas(QStringLiteral("teh")) && !spellTableHas(QStringLiteral("recieved")) && !spellTableHas(QStringLiteral("gardian")), QStringLiteral("spell fix: corrected words stay hidden after another spell check"));
    check(!saveCorrectedCopyTo(QDir(tempDir).filePath(QStringLiteral("sample-empty-fix.epub")), &err) && err.contains(QStringLiteral("no spelling fixes")), QStringLiteral("spell fix: nothing queued means nothing to save"));
    clearSpellFixes();
    runSpellcheck();
    check(!spellTableHas(QStringLiteral("teh")) && !spellTableHas(QStringLiteral("recieved")) && !spellTableHas(QStringLiteral("gardian")),
          QStringLiteral("spell fix: corrected words stay hidden after another spell check and clearing the queue"));

    // metadata editor: saves a copy, never the open book
    const QString metaCopy = QDir(tempDir).filePath(QStringLiteral("sample-metadata.epub"));
    QFile::remove(metaCopy);
    err.clear();
    check(!saveMetadataCopyTo(metaCopy, &err) && err.contains(QStringLiteral("nothing changed")), QStringLiteral("metadata: unchanged form saves nothing"));
    m_metaTitle->setText(QStringLiteral("The Lantern Keeper"));
    m_metaPublisher->setText(QStringLiteral("Marrow Bay Press"));
    err.clear();
    const bool metaOk = saveMetadataCopyTo(metaCopy, &err);
    check(metaOk && QFileInfo(metaCopy).size() > 1000, QStringLiteral("metadata: copy saved with the edited title and publisher"));
    check(!saveMetadataCopyTo(m_bookPath, &err) && err.contains(QStringLiteral("must differ")), QStringLiteral("metadata: saving over the open book is refused"));
    fillMetaForm();
    check(m_metaTitle->text() == bookTitle && m_metaPublisher->text() == metaObj.value(QStringLiteral("publisher")).toString() && m_metaCreator->text() == bookAuthor,
          QStringLiteral("metadata: form shows the open book's original metadata again (“%1”)").arg(m_metaPublisher->text()));

    // rebuild table of contents
    const QString tocCopy = QDir(tempDir).filePath(QStringLiteral("sample-toc.epub"));
    QFile::remove(tocCopy);
    err.clear();
    const bool tocOk = rebuildTocTo(tocCopy, 3, &err);
    check(tocOk && QFileInfo(tocCopy).size() > 1000, QStringLiteral("toc: rebuilt navigation saved to a copy"));
    check(!rebuildTocTo(m_bookPath, 3, &err) && err.contains(QStringLiteral("must differ")), QStringLiteral("toc: saving over the open book is refused"));
    check(rebuildTocTo(QDir(tempDir).filePath(QStringLiteral("sample-toc-again.epub")), 9, &err), QStringLiteral("toc: heading depth is clamped and the copy is written again"));

    // theme (restored to the startup theme so the screenshot reflects --theme)
    const bool themeAtStart = Theme::isDark();
    setThemeDark(!themeAtStart);
    check(Theme::isDark() == !themeAtStart, QStringLiteral("theme: switched"));
    setThemeDark(themeAtStart);
    check(Theme::isDark() == themeAtStart, QStringLiteral("theme: switched back"));

    // reformat
    const QString a5 = QDir(tempDir).filePath(QStringLiteral("sample-A5.epub"));
    QFile::remove(a5);
    err.clear();
    const bool reformatted = reformatTo(a5, &err);
    check(reformatted && QFileInfo(a5).exists() && QFileInfo(a5).size() > 1000, QStringLiteral("reformat: A5 EPUB written"));
    if (reformatted) {
        check(m_layoutResult->text().contains(QStringLiteral("148 × 210")), QStringLiteral("reformat: A5 size reported"));
        // custom values drive the request
        const int fontSizeBefore = m_fontSize->value();
        const QString sizeBefore = m_sizeCombo->currentData().toString();
        m_sizeCombo->setCurrentIndex(m_sizeCombo->findData(QStringLiteral("__custom__")));
        m_customW->setValue(135.0);
        m_customH->setValue(216.0);
        const QJsonObject custom = layoutParams();
        check(custom.value(QStringLiteral("size")).toString() == QStringLiteral("135x216"), QStringLiteral("layout: custom size serialised (135x216)"));
        check(custom.value(QStringLiteral("inside")).toString() == QStringLiteral("18mm"), QStringLiteral("layout: inside margin serialised (18mm)"));
        check(custom.value(QStringLiteral("font-size")).toDouble() == fontSizeBefore, QStringLiteral("layout: font size serialised"));
        m_sizeCombo->setCurrentIndex(m_sizeCombo->findData(sizeBefore));
    }

    // preview + built-in print settings
    m_tabs->setCurrentIndex(1);
    if (m_refreshTimer) m_refreshTimer->stop();
    QApplication::processEvents();
    check(m_pages.hasContent(), QStringLiteral("preview: book content loaded from host"));
    check(syncPages() && previewPageCount() > 1, QStringLiteral("preview: book paginated"));
    const int a5Pages = previewPageCount();
    check(m_pageSpin->maximum() == a5Pages && m_pageOfLabel->text() == QStringLiteral("of %1").arg(a5Pages), QStringLiteral("preview: page counter matches page count"));
    check(previewHeaderText().isEmpty(), QStringLiteral("preview: no running header by default"));
    const QSize paperA5 = previewPaperPixels();
    check(!previewPixmap().isNull() && paperA5.width() > 100, QStringLiteral("preview: page rendered"));
    check(paperA5.height() > 0 && qAbs(paperA5.width() * 210.0 / paperA5.height() - 148.0) < 3.0, QStringLiteral("preview: paper keeps A5 proportions (148 × 210)"));
    const QImage pageOne = m_pages.renderPage(0, 0.5, 1.0, Qt::white).toImage();
    const QImage pageTwo = m_pages.renderPage(1, 0.5, 1.0, Qt::white).toImage();
    check(!pageOne.isNull() && !pageTwo.isNull() && pageOne != pageTwo, QStringLiteral("preview: page 2 differs from page 1"));
    check(setPreviewPage(2) && previewPage() == 2 && m_prevBtn->isEnabled() && m_nextBtn->isEnabled() == (2 < a5Pages), QStringLiteral("preview: page navigation (next, prev enabled)"));
    check(!setPreviewPage(999) && !setPreviewPage(0) && previewPage() == 2, QStringLiteral("preview: out-of-range page rejected, still on page 2"));
    check(setPreviewPage(1) && !m_prevBtn->isEnabled(), QStringLiteral("preview: prev disabled on page 1"));

    // real images: the SVG lamp of the sample is decoded and drawn on chapter 2's page
    check(previewImageCount() == 1, QStringLiteral("preview: the book's image was decoded and placed (%1)").arg(previewImageCount()));
    const QVector<ChapterStart> chs = chapterStarts();
    check(chs.size() == 3 && chs.at(0).title.contains(QStringLiteral("Lamplight")) && chs.at(0).page == 0 && chs.at(1).title.contains(QStringLiteral("Ostrey"))
              && chs.at(1).page > 0 && chs.at(2).title.contains(QStringLiteral("Low Tide")) && chs.at(2).page > chs.at(1).page && chs.at(2).page < a5Pages,
          QStringLiteral("chapters: start pages recorded (Lamplight p. 1, Ostrey p. %1, Low Tide p. %2, %3 pages)").arg(chs.size() > 1 ? chs.at(1).page + 1 : 0).arg(chs.size() > 2 ? chs.at(2).page + 1 : 0).arg(a5Pages));
    // the artwork lives in "A Letter from Ostrey" (chapter 2); scan every page of it for colour
    bool coloured = false;
    int colouredOnPage = -1;
    if (chs.size() == 3) {
        for (int pg = chs.at(1).page; pg < chs.at(2).page && !coloured; ++pg) {
            const QImage imgPage = m_pages.renderPage(pg, 0.5, 1.0, Qt::white).toImage().convertToFormat(QImage::Format_RGB32);
            for (int y = 0; y < imgPage.height() && !coloured; y += 2) {
                for (int x = 0; x < imgPage.width(); x += 2) {
                    const QRgb c = imgPage.pixel(x, y);
                    if (qAbs(qRed(c) - qGreen(c)) > 30 || qAbs(qGreen(c) - qBlue(c)) > 30) { coloured = true; colouredOnPage = pg; break; }
                }
            }
        }
    }
    check(coloured, QStringLiteral("preview: the image page carries the artwork's colours (not a grey placeholder) — found on page %1").arg(colouredOnPage + 1));
    if (chs.size() == 3) {
        const int lowTide = chs.at(2).page;
        check(m_chapterCombo->count() == 3 && m_chapterCombo->itemText(0).contains(QStringLiteral("The Lamplight")) && m_chapterCombo->itemText(0).contains(QStringLiteral("p. 1"))
                  && m_chapterCombo->itemText(1).contains(QStringLiteral("A Letter from Ostrey")) && m_chapterCombo->itemText(1).contains(QStringLiteral("p. %1").arg(chs.at(1).page + 1))
                  && m_chapterCombo->itemText(2).contains(QStringLiteral("Low Tide")) && m_chapterCombo->itemText(2).contains(QStringLiteral("p. %1").arg(lowTide + 1)),
              QStringLiteral("chapters: combo names each chapter with its page"));
        m_chapterCombo->setCurrentIndex(1);
        check(previewPage() == chs.at(1).page + 1 && m_chapterCombo->currentIndex() == 1, QStringLiteral("chapters: choosing a chapter jumps to its first page"));
        m_chapterCombo->setCurrentIndex(2);
        check(previewPage() == lowTide + 1 && m_chapterCombo->currentIndex() == 2, QStringLiteral("chapters: choosing the last chapter jumps to its first page"));
        setPreviewPage(1);
        check(previewPage() == 1 && m_chapterCombo->currentIndex() == 0, QStringLiteral("chapters: combo follows the page being read"));
        check(!jumpToChapter(9) && !jumpToChapter(-1) && previewPage() == 1, QStringLiteral("chapters: out-of-range chapter rejected"));
    }

    // picture-only book: a page that is one tall picture must give exactly one page per picture.
    // (Qt's proportional line height also scaled the picture line, so every picture was followed
    // by a blank page — a comic came out twice as long.) Uses its own BookPages, leaving the open
    // book alone.
    {
        QImage panel(800, 1200, QImage::Format_RGB32); // a full-page picture; small bitmaps are never enlarged
        panel.fill(QColor(30, 110, 190));
        QByteArray png;
        {
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            panel.save(&buf, "PNG");
        }
        const QString encoded = QString::fromLatin1(png.toBase64());
        QJsonArray comicChapters, comicAssets;
        for (int i = 0; i < 4; ++i) {
            comicChapters.append(QJsonObject{{QStringLiteral("path"), QStringLiteral("p%1.xhtml").arg(i + 1)},
                                             {QStringLiteral("title"), QStringLiteral("Picture %1").arg(i + 1)},
                                             {QStringLiteral("words"), 0},
                                             {QStringLiteral("html"), QStringLiteral("<p align=\"center\"><img src=\"wpb-img:///img/%1\"/></p>").arg(i)}});
            comicAssets.append(QJsonObject{{QStringLiteral("path"), QStringLiteral("p%1.png").arg(i + 1)},
                                           {QStringLiteral("mime"), QStringLiteral("image/png")},
                                           {QStringLiteral("data"), encoded}});
        }
        BookPages comic;
        comic.setContent(QJsonObject{{QStringLiteral("title"), QStringLiteral("Comic")},
                                     {QStringLiteral("chapters"), comicChapters},
                                     {QStringLiteral("assets"), comicAssets}});
        comic.setSpec(PageSpec(), PrintSettings());
        const QVector<ChapterStart> starts = comic.chapterStarts();
        QStringList startPages;
        for (const ChapterStart &cs : starts) startPages << QString::number(cs.page + 1);
        bool oneEach = starts.size() == 4 && comic.pageCount() == 4 && comic.imageCount() == 4;
        for (int i = 0; i < starts.size(); ++i) oneEach = oneEach && starts.at(i).page == i;
        check(oneEach, QStringLiteral("preview: a picture-only book gives one page per picture, no blank pages in between (4 pictures → %1 pages, chapters at %2)").arg(comic.pageCount()).arg(startPages.join(QStringLiteral(", "))));
        // ... and the pictures fill the sheet: the text margins are dropped, so the panel spans the
        // page from top to bottom instead of sitting small inside the 18/15/18/20 mm margins.
        auto panelBlue = [](const QImage &im, int x, int y) {
            if (x < 0 || y < 0 || x >= im.width() || y >= im.height()) return false;
            const QRgb c = im.pixel(x, y);
            return qBlue(c) > 150 && qRed(c) < 80;
        };
        const QImage fullPage = comic.renderPage(0, 1.0, 1.0, Qt::white).toImage().convertToFormat(QImage::Format_RGB32);
        check(panelBlue(fullPage, fullPage.width() / 2, 6) && panelBlue(fullPage, fullPage.width() / 2, fullPage.height() - 6) && !panelBlue(fullPage, 3, fullPage.height() / 2),
              QStringLiteral("preview: a picture-only book fills the page with its pictures (no text margins, %1 × %2 sheet)").arg(fullPage.width()).arg(fullPage.height()));
        // a small bitmap is enlarged to fill the page as well, and the strip it cannot fill is
        // split evenly above and below it (centred vertically) instead of lying at the bottom only
        QImage smallPanel(250, 300, QImage::Format_RGB32);
        smallPanel.fill(QColor(30, 110, 190));
        QByteArray smallPng;
        {
            QBuffer buf(&smallPng);
            buf.open(QIODevice::WriteOnly);
            smallPanel.save(&buf, "PNG");
        }
        BookPages smallComic;
        smallComic.setContent(QJsonObject{{QStringLiteral("title"), QStringLiteral("Small pictures")},
                                          {QStringLiteral("chapters"), QJsonArray{QJsonObject{{QStringLiteral("path"), QStringLiteral("p.xhtml")},
                                                                                            {QStringLiteral("title"), QStringLiteral("Picture")},
                                                                                            {QStringLiteral("words"), 0},
                                                                                            {QStringLiteral("html"), QStringLiteral("<p align=\"center\"><img src=\"wpb-img:///img/0\"/></p>")}}}},
                                          {QStringLiteral("assets"), QJsonArray{QJsonObject{{QStringLiteral("path"), QStringLiteral("p.png")},
                                                                                           {QStringLiteral("mime"), QStringLiteral("image/png")},
                                                                                           {QStringLiteral("data"), QString::fromLatin1(smallPng.toBase64())}}}}});
        smallComic.setSpec(PageSpec(), PrintSettings());
        const QImage smallPage = smallComic.renderPage(0, 1.0, 1.0, Qt::white).toImage().convertToFormat(QImage::Format_RGB32);
        int firstBlue = -1, lastBlue = -1;
        for (int y = 0; y < smallPage.height(); ++y) {
            if (!panelBlue(smallPage, smallPage.width() / 2, y)) continue;
            if (firstBlue < 0) firstBlue = y;
            lastBlue = y;
        }
        const int gapTop = firstBlue, gapBottom = smallPage.height() - 1 - lastBlue;
        check(smallComic.pageCount() == 1 && firstBlue >= 0 && gapTop > 30 && qAbs(gapTop - gapBottom) <= 3 && panelBlue(smallPage, 20, smallPage.height() / 2),
              QStringLiteral("preview: a small bitmap in a picture-only book is enlarged to fill the page and centred vertically (gaps %1 px top, %2 px bottom on a %3 × %4 sheet)").arg(gapTop).arg(gapBottom).arg(smallPage.width()).arg(smallPage.height()));

        // The 5% zoom lives in the Print assistant now (checked with the print tests below), but
        // the preview must stay un-zoomed either way: the same pages, and the corners stay clear.
        check(comic.pageCount() == 4 && !panelBlue(fullPage, 3, 3) && panelBlue(fullPage, fullPage.width() / 2, fullPage.height() / 2),
              QStringLiteral("preview: a picture-only page is never zoomed in the preview (corners of the sheet stay clear)"));
    }

    // find in book
    m_findEdit->setText(QStringLiteral("gardian"));
    check(findHitCount() == 1 && previewPage() >= chs.at(1).page + 1 && previewPage() <= chs.at(2).page && m_findLabel->text().contains(QStringLiteral("Match 1 of 1")) && m_findLabel->text().contains(QStringLiteral("gardian")),
          QStringLiteral("find: “gardian” found once, on chapter 2's page, with its snippet"));
    m_findEdit->setText(QStringLiteral("the"));
    const int theHits = findHitCount();
    const int startHit = findHitIndex();
    check(theHits >= 4 && startHit >= 0 && m_findLabel->text().contains(QStringLiteral(" of %1 ").arg(theHits)) && m_findLabel->text().contains(QStringLiteral("page")),
          QStringLiteral("find: “the” has %1 matches, label shows position, total, page and snippet").arg(theHits));
    check(findNext() && findHitIndex() == (startHit + 1) % theHits && m_findLabel->text().contains(QStringLiteral("Match %1 of %2").arg(((startHit + 1) % theHits) + 1).arg(theHits)), QStringLiteral("find: next match advances"));
    check(findPrev() && findHitIndex() == startHit, QStringLiteral("find: previous match goes back"));
    while (findHitIndex() != theHits - 1) findNext();
    check(findNext() && findHitIndex() == 0 && previewPage() == 1, QStringLiteral("find: next wraps from the last match to the first (back on page 1)"));
    check(findPrev() && findHitIndex() == theHits - 1, QStringLiteral("find: previous wraps from the first match to the last"));
    m_findEdit->setText(QStringLiteral("zzzqqq"));
    check(findHitCount() == 0 && m_findLabel->text().contains(QStringLiteral("No matches")) && !m_findNextBtn->isEnabled() && !m_findPrevBtn->isEnabled(), QStringLiteral("find: a missing word reports no matches"));
    m_findEdit->clear();
    check(findHitCount() == 0 && m_findLabel->text().startsWith(QStringLiteral("Type a word")), QStringLiteral("find: clearing the box resets the label"));

    // zoom: Fit page keeps the sheet inside the pane; Fit width and 100% enlarge it (scrollable)
    const QSize fitPaper = previewPaperPixels();
    m_zoomCombo->setCurrentIndex(m_zoomCombo->findData(QStringLiteral("width")));
    QApplication::processEvents();
    const QSize widthPaper = previewPaperPixels();
    check(widthPaper.height() > fitPaper.height() && widthPaper.width() >= fitPaper.width(), QStringLiteral("preview: Fit width enlarges the page (%1 × %2)").arg(widthPaper.width()).arg(widthPaper.height()));
    check(m_previewScroll->verticalScrollBar()->maximum() > 0, QStringLiteral("preview: Fit width can scroll"));
    m_zoomCombo->setCurrentIndex(m_zoomCombo->findData(QStringLiteral("100")));
    QApplication::processEvents();
    const QSize fullPaper = previewPaperPixels();
    check(qAbs(fullPaper.width() - 559) <= 2 && qAbs(fullPaper.height() - 794) <= 2, QStringLiteral("preview: 100% zoom shows the A5 sheet at 559 × 794 px (got %1 × %2)").arg(fullPaper.width()).arg(fullPaper.height()));
    m_zoomCombo->setCurrentIndex(m_zoomCombo->findData(QStringLiteral("fit")));
    QApplication::processEvents();
    check(previewPaperPixels() == fitPaper && m_previewScroll->verticalScrollBar()->maximum() == 0, QStringLiteral("preview: back to Fit page without scrolling"));

    // keyboard shortcuts: window-wide actions exist with their standard keys
    check(m_printAct && m_printAct->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_P) && actions().contains(m_printAct), QStringLiteral("shortcuts: Ctrl+P prints"));
    check(m_savePdfAct && m_savePdfAct->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S) && actions().contains(m_savePdfAct), QStringLiteral("shortcuts: Ctrl+Shift+S saves the PDF"));
    check(m_findAct && m_findAct->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_F) && actions().contains(m_findAct), QStringLiteral("shortcuts: Ctrl+F starts a search"));
    bool tabsOk = m_tabActs.size() == 5;
    for (int i = 0; i < m_tabActs.size() && tabsOk; ++i) {
        tabsOk = m_tabActs.at(i)->shortcut() == QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)) && actions().contains(m_tabActs.at(i));
    }
    check(tabsOk, QStringLiteral("shortcuts: Ctrl+1 … Ctrl+5 select the five tabs"));
    m_tabActs.at(3)->trigger();
    const bool tabFour = m_tabs->currentIndex() == 3;
    m_tabActs.at(1)->trigger();
    check(tabFour && m_tabs->currentIndex() == 1, QStringLiteral("shortcuts: triggering the tab actions switches tabs"));
    m_findAct->trigger();
    check(m_tabs->currentIndex() == 1 && m_findEdit->hasFocus(), QStringLiteral("shortcuts: Ctrl+F puts the cursor in the find box"));
    m_zoomCombo->setFocus(Qt::OtherFocusReason); // leave the text field so the preview's page keys are active

    // view modes: two-page spread (page 1 alone on the right, then 2-3, 4-5) and scroll-all-pages
    check(setViewMode(QStringLiteral("spread")) && viewMode() == QStringLiteral("spread") && m_viewCombo->currentData().toString() == QStringLiteral("spread"), QStringLiteral("view: two-page spread selected"));
    setPreviewPage(1);
    QApplication::processEvents();
    const QSize spreadPaper = previewPaperPixels();
    const QImage spread1 = previewPixmap().toImage();
    // two A5 sheets plus the 22-unit gutter: (2 × 148 mm + 22 × 0.2646 mm) × 210/148
    const double spreadWmm = 2.0 * 148.0 + 22.0 * 25.4 / 96.0;
    check(spreadPaper.height() > 0 && qAbs(spreadPaper.width() * 210.0 / spreadPaper.height() - spreadWmm) < 6.0,
          QStringLiteral("view: spread shows two sheets plus a gutter (%1 × %2, expected ~%3 mm-equivalent width)").arg(spreadPaper.width()).arg(spreadPaper.height()).arg(spreadWmm, 0, 'f', 1));
    check(spread1.hasAlphaChannel() && qAlpha(spread1.pixel(spread1.width() / 4, spread1.height() / 2)) == 0 && qAlpha(spread1.pixel(spread1.width() * 3 / 4, spread1.height() / 2)) == 255,
          QStringLiteral("view: page 1 sits alone on the right-hand side"));
    setPreviewPage(2);
    const QImage spread23 = previewPixmap().toImage();
    check(qAlpha(spread23.pixel(spread23.width() / 4, spread23.height() / 2)) == 255 && qAlpha(spread23.pixel(spread23.width() * 3 / 4, spread23.height() / 2)) == 255 && spread23 != spread1,
          QStringLiteral("view: pages 2 and 3 share the next spread"));
    {
        QKeyEvent down(QEvent::KeyPress, Qt::Key_PageDown, Qt::NoModifier);
        QApplication::sendEvent(m_pageLabel, &down);
    }
    check(previewPage() == qMin(a5Pages, 4), QStringLiteral("keys: PgDn turns left page 2 to left page 4 of the next spread (got %1)").arg(previewPage()));
    {
        QKeyEvent up(QEvent::KeyPress, Qt::Key_PageUp, Qt::NoModifier);
        QApplication::sendEvent(m_pageLabel, &up);
    }
    check(previewPage() == 2, QStringLiteral("keys: PgUp turns back to page 2 (got %1)").arg(previewPage()));
    setViewMode(QStringLiteral("single"));
    {
        QKeyEvent endKey(QEvent::KeyPress, Qt::Key_End, Qt::NoModifier);
        QApplication::sendEvent(m_pageLabel, &endKey);
    }
    check(previewPage() == a5Pages, QStringLiteral("keys: End jumps to the last page"));
    {
        QKeyEvent down(QEvent::KeyPress, Qt::Key_PageDown, Qt::NoModifier);
        QApplication::sendEvent(m_pageLabel, &down);
    }
    check(previewPage() == a5Pages, QStringLiteral("keys: PgDn on the last page stays there"));
    {
        QKeyEvent home(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
        QApplication::sendEvent(m_pageLabel, &home);
    }
    check(previewPage() == 1, QStringLiteral("keys: Home jumps to page 1"));
    {
        QKeyEvent down(QEvent::KeyPress, Qt::Key_PageDown, Qt::NoModifier);
        QApplication::sendEvent(m_pageLabel, &down);
    }
    check(previewPage() == 2, QStringLiteral("keys: PgDn in single view turns one page (got %1)").arg(previewPage()));

    check(setViewMode(QStringLiteral("scroll")) && viewMode() == QStringLiteral("scroll"), QStringLiteral("view: scroll-all-pages selected"));
    QApplication::processEvents();
    const QSize scrollPaper = previewPaperPixels();
    check(scrollPaper.height() > fitPaper.height() * 2 && scrollPaper.height() > fitPaper.height() * a5Pages / 2 && m_previewScroll->verticalScrollBar()->maximum() > 0,
          QStringLiteral("view: scroll stacks all %1 pages in one tall sheet (%2 × %3)").arg(a5Pages).arg(scrollPaper.width()).arg(scrollPaper.height()));
    setPreviewPage(1);
    QApplication::processEvents();
    const int scrollTop = m_previewScroll->verticalScrollBar()->value();
    setPreviewPage(qMin(a5Pages, 2));
    QApplication::processEvents();
    check(m_previewScroll->verticalScrollBar()->value() > scrollTop, QStringLiteral("view: selecting a page in scroll view scrolls down to it"));
    setViewMode(QStringLiteral("single"));
    QApplication::processEvents();
    check(viewMode() == QStringLiteral("single") && previewPaperPixels() == fitPaper && m_previewScroll->verticalScrollBar()->maximum() == 0, QStringLiteral("view: back to single page restores the fit view"));

    // print settings: running header
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("title")));
    check(!bookTitle.isEmpty() && previewHeaderText() == bookTitle, QStringLiteral("print settings: running header = book title"));
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("author")));
    check(!bookAuthor.isEmpty() && previewHeaderText() == bookAuthor, QStringLiteral("print settings: running header = author"));
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("both")));
    check(previewHeaderText().contains(bookTitle) && previewHeaderText().contains(bookAuthor), QStringLiteral("print settings: running header = title · author"));
    check(!m_headerCustom->isEnabled(), QStringLiteral("print settings: custom header field locked for presets"));
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("custom")));
    check(m_headerCustom->isEnabled(), QStringLiteral("print settings: custom header field enabled"));
    m_headerCustom->setText(QStringLiteral("Reader's proof copy"));
    refreshPreviewNow();
    check(previewHeaderText() == QStringLiteral("Reader's proof copy"), QStringLiteral("print settings: custom header text used"));
    const QImage withChrome = m_pages.renderPage(0, 0.5, 1.0, Qt::white).toImage();
    check(withChrome != pageOne, QStringLiteral("print settings: header is painted on the page"));

    // print settings: page numbers
    m_pageNumbers->setCurrentIndex(m_pageNumbers->findData(QStringLiteral("of")));
    m_firstPageNo->setValue(7);
    refreshPreviewNow();
    const QImage withFolio = m_pages.renderPage(0, 0.5, 1.0, Qt::white).toImage();
    check(withFolio != withChrome, QStringLiteral("print settings: page numbers are painted on the page"));
    const PrintSettings ps = printSettings();
    check(ps.headerMode == QStringLiteral("custom") && ps.headerCustom == QStringLiteral("Reader's proof copy") && ps.pageNumbers == QStringLiteral("of") && ps.firstPageNumber == 7,
          QStringLiteral("print settings: serialised (header, custom text, numbers, first number)"));
    m_pageNumbers->setCurrentIndex(m_pageNumbers->findData(QStringLiteral("outside")));
    const QImage folioRight = m_pages.renderPage(0, 0.5, 1.0, Qt::white).toImage();
    const QImage folioLeft = m_pages.renderPage(1, 0.5, 1.0, Qt::white).toImage();
    check(folioRight != withFolio && folioLeft != folioRight, QStringLiteral("print settings: outside page numbers differ per side"));
    m_pageNumbers->setCurrentIndex(m_pageNumbers->findData(QStringLiteral("none")));
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("none")));
    check(m_pages.renderPage(0, 0.5, 1.0, Qt::white).toImage() == pageOne, QStringLiteral("print settings: decorations removed again"));

    // print settings: first-line indent flows into the layout request and the pages
    m_indentCheck->setChecked(false);
    const QJsonObject noIndent = layoutParams();
    check(noIndent.value(QStringLiteral("indent")).isBool() && !noIndent.value(QStringLiteral("indent")).toBool(), QStringLiteral("print settings: indent toggle serialised in the layout request"));
    syncPages();
    QList<QImage> plainPages;
    for (int i = 0; i < previewPageCount(); ++i) plainPages << m_pages.renderPage(i, 0.4, 1.0, Qt::white).toImage();
    m_indentCheck->setChecked(true);
    syncPages();
    bool anyIndentDifference = false;
    for (int i = 0; i < qMin(plainPages.size(), previewPageCount()); ++i) {
        if (plainPages.at(i) != m_pages.renderPage(i, 0.4, 1.0, Qt::white).toImage()) anyIndentDifference = true;
    }
    check(anyIndentDifference, QStringLiteral("print settings: indent toggle changes paragraph layout"));

    // built-in PDF (Qt print engine — no browser)
    const QString builtInPdf = QDir(tempDir).filePath(QStringLiteral("sample-preview.pdf"));
    QFile::remove(builtInPdf);
    err.clear();
    const bool builtInOk = savePdfTo(builtInPdf, &err);
    check(builtInOk && QFileInfo(builtInPdf).exists() && QFileInfo(builtInPdf).size() > 2000, QStringLiteral("print: built-in PDF written"));
    if (builtInOk) {
        QFile f(builtInPdf);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = f.readAll();
            check(bytes.startsWith("%PDF"), QStringLiteral("print: PDF signature"));
            const QString pdfText = QString::fromLatin1(bytes);
            const int pdfPages = pdfText.count(QRegularExpression(QStringLiteral("/Type\\s*/Page\\b")));
            check(pdfPages == a5Pages, QStringLiteral("print: PDF has %1 page(s) like the preview").arg(a5Pages));
            const QRegularExpressionMatch mb = QRegularExpression(QStringLiteral("/MediaBox\\s*\\[\\s*0\\s+0\\s+([0-9.]+)\\s+([0-9.]+)")).match(pdfText);
            const double mw = mb.hasMatch() ? mb.captured(1).toDouble() : 0.0;
            const double mh = mb.hasMatch() ? mb.captured(2).toDouble() : 0.0;
            check(qAbs(mw - 419.53) < 2.0 && qAbs(mh - 595.28) < 2.0, QStringLiteral("print: PDF page is 148 × 210 mm (pts %1 × %2)").arg(mw, 0, 'f', 1).arg(mh, 0, 'f', 1));
        }
    }

    // ---- print assistant: page lists, odd/even, exclusions, duplex pairing ---------------
    QVector<int> listed;
    QString perr;
    check(parsePageList(QStringLiteral("1-3, 5, 8-"), 10, &listed, &perr) && listed == QVector<int>({1, 2, 3, 5, 8, 9, 10}),
          QStringLiteral("print plan: parse “1-3, 5, 8-” (a trailing dash runs to the last page)"));
    check(parsePageList(QStringLiteral("  4 ; 2 , 2-3 1 - 2 "), 6, &listed, &perr) && listed == QVector<int>({1, 2, 3, 4}),
          QStringLiteral("print plan: parse tolerates semicolons, blanks, duplicates and unordered input"));
    check(parsePageList(QString(), 6, &listed, &perr) && listed.isEmpty(), QStringLiteral("print plan: an empty list is valid and selects nothing"));
    check(!parsePageList(QStringLiteral("abc"), 6, &listed, &perr) && perr.contains(QStringLiteral("not a page number")), QStringLiteral("print plan: bad token rejected"));
    check(!parsePageList(QStringLiteral("0"), 6, &listed, &perr) && perr.contains(QStringLiteral("start at 1")), QStringLiteral("print plan: page 0 rejected"));
    check(!parsePageList(QStringLiteral("3-1"), 6, &listed, &perr) && perr.contains(QStringLiteral("backwards")), QStringLiteral("print plan: backwards range rejected"));
    check(!parsePageList(QStringLiteral("7"), 4, &listed, &perr) && perr.contains(QStringLiteral("outside this book (1-4)")), QStringLiteral("print plan: page beyond the book rejected"));
    check(!parsePageList(QStringLiteral("3-9"), 4, &listed, &perr) && perr.contains(QStringLiteral("outside this book (1-4)")), QStringLiteral("print plan: range beyond the book rejected"));
    check(!parsePageList(QStringLiteral("5-"), 4, &listed, &perr) && perr.contains(QStringLiteral("outside this book (1-4)")), QStringLiteral("print plan: open-ended range starting past the end rejected"));
    check(!parsePageList(QStringLiteral("1-2-3"), 4, &listed, &perr), QStringLiteral("print plan: malformed range rejected"));
    check(formatPageList({1, 2, 4, 5, 6, 8}) == QStringLiteral("1-2, 4-6, 8") && formatPageList({}).isEmpty() && formatPageList({7, 3}) == QStringLiteral("3, 7"),
          QStringLiteral("print plan: page lists are formatted compactly"));

    check(selectPrintPages(9, PageParity::All, {}, {}) == QVector<int>({1, 2, 3, 4, 5, 6, 7, 8, 9}), QStringLiteral("print plan: all pages"));
    check(selectPrintPages(9, PageParity::Odd, {}, {}) == QVector<int>({1, 3, 5, 7, 9}), QStringLiteral("print plan: odd pages only (1, 3, 5, 7, 9)"));
    check(selectPrintPages(9, PageParity::Even, {}, {}) == QVector<int>({2, 4, 6, 8}), QStringLiteral("print plan: even pages only (2, 4, 6, 8)"));
    check(selectPrintPages(10, PageParity::All, {}, {2, 7, 8, 9}) == QVector<int>({1, 3, 4, 5, 6, 10}), QStringLiteral("print plan: excluded pages are dropped"));
    check(selectPrintPages(10, PageParity::Odd, {5, 6, 7, 8, 9, 10}, {7}) == QVector<int>({5, 9}), QStringLiteral("print plan: specific pages + odd only + exclusions combine"));
    check(selectPrintPages(10, PageParity::Even, {1, 2, 3, 4}, {2}) == QVector<int>({4}), QStringLiteral("print plan: specific pages + even only + exclusions combine"));
    check(selectPrintPages(4, PageParity::All, {}, {1, 2, 3, 4}).isEmpty() && selectPrintPages(0, PageParity::All, {}, {}).isEmpty(), QStringLiteral("print plan: selections that leave nothing come back empty"));
    check(describePrintRun({2, 4, 6}, PageParity::Even) == QStringLiteral("3 page(s) selected (even pages only): 2, 4, 6") && describePrintRun({}, PageParity::All) == QStringLiteral("No pages selected."),
          QStringLiteral("print plan: run description names the parity and the pages"));

    const DuplexSplit split6 = splitForDuplex({5, 6, 7, 8, 9, 10});
    check(split6.front == QVector<int>({5, 7, 9}) && split6.back == QVector<int>({6, 8, 10}), QStringLiteral("print plan: 6 pages pair into 3 sheets (fronts 5, 7, 9 · backs 6, 8, 10)"));
    const DuplexSplit split3 = splitForDuplex({2, 3, 4});
    check(split3.front == QVector<int>({2, 4}) && split3.back == QVector<int>({3}), QStringLiteral("print plan: an odd page count leaves the last back side unpaired"));
    const DuplexSplit split0 = splitForDuplex({});
    check(split0.front.isEmpty() && split0.back.isEmpty(), QStringLiteral("print plan: no pages make no sheets"));
    check(splitForDuplex({1, 2, 3, 4, 5}).front.size() == 3 && splitForDuplex({1, 2, 3, 4, 5}).back.size() == 2, QStringLiteral("print plan: 5 pages need 3 sheets, the third printed on the front only"));

    bool sideParsed = false;
    check(sideModeKey(PrintSideMode::SingleSide) == QStringLiteral("single") && sideModeKey(PrintSideMode::AutoDuplex) == QStringLiteral("auto")
              && sideModeKey(PrintSideMode::ManualDuplexLong) == QStringLiteral("manualLong") && sideModeKey(PrintSideMode::ManualDuplexShort) == QStringLiteral("manualShort")
              && sideModeFromKey(QStringLiteral("manualShort"), &sideParsed) == PrintSideMode::ManualDuplexShort && sideParsed
              && sideModeFromKey(QStringLiteral("bogus"), &sideParsed) == PrintSideMode::SingleSide && !sideParsed,
          QStringLiteral("print plan: side-mode keys round-trip; unknown keys fall back to single-sided"));
    check(sideModeIsManual(PrintSideMode::ManualDuplexLong) && sideModeIsManual(PrintSideMode::ManualDuplexShort) && !sideModeIsManual(PrintSideMode::AutoDuplex) && !sideModeIsManual(PrintSideMode::SingleSide),
          QStringLiteral("print plan: manual long/short-edge modes are two-pass jobs, single and auto are one-pass"));
    check(printerDuplexForMode(PrintSideMode::AutoDuplex) == QPrinter::DuplexLongSide && printerDuplexForMode(PrintSideMode::SingleSide) == QPrinter::DuplexNone
              && printerDuplexForMode(PrintSideMode::ManualDuplexLong) == QPrinter::DuplexNone && printerDuplexForMode(PrintSideMode::ManualDuplexShort) == QPrinter::DuplexNone,
          QStringLiteral("print plan: auto duplex asks the printer for long-edge duplex; manual and single-sided switch printer duplex off (the passes pair the sheets)"));
    // page pictures on paper: fitted whole and centred, or filling the sheet (edges past the paper cropped)
    {
        const QRectF sheet(0, 0, 2480, 3508); // A4 at 300 dpi
        const QRectF fitA5 = pictureRectOnPaper(QSizeF(1748, 2479), sheet, false);
        const QRectF fillA5 = pictureRectOnPaper(QSizeF(1748, 2479), sheet, true);
        check(qAbs(fitA5.width() - 2473.57) < 0.5 && qAbs(fitA5.height() - 3508) < 0.01 && qAbs(fitA5.center().x() - sheet.center().x()) < 0.01 && fitA5.top() >= 0 && fitA5.bottom() <= sheet.height(),
              QStringLiteral("picture on paper: fit keeps the whole page inside the sheet, centred"));
        check(qAbs(fillA5.width() - 2480) < 0.01 && fillA5.height() > sheet.height() && qAbs(fillA5.center().x() - sheet.center().x()) < 0.01 && fillA5.top() < 0 && fillA5.bottom() > sheet.height(),
              QStringLiteral("picture on paper: fill covers the whole sheet (the top and bottom stick out past the paper and are cropped)"));
        const QRectF fitWide = pictureRectOnPaper(QSizeF(400, 100), QRectF(0, 0, 210, 297), false);
        const QRectF fillWide = pictureRectOnPaper(QSizeF(400, 100), QRectF(0, 0, 210, 297), true);
        check(qAbs(fitWide.width() - 210) < 0.01 && qAbs(fitWide.height() - 52.5) < 0.01 && qAbs(fitWide.center().y() - 148.5) < 0.01,
              QStringLiteral("picture on paper: a wide page is shown whole with blank space above and below"));
        check(qAbs(fillWide.height() - 297) < 0.01 && qAbs(fillWide.width() - 1188) < 0.01 && fillWide.left() < 0 && fillWide.right() > 210,
              QStringLiteral("picture on paper: a wide page fills the sheet and sticks out left and right (cropped by the paper)"));
        check(pictureRectOnPaper(QSizeF(), sheet, false).isEmpty() && pictureRectOnPaper(QSizeF(10, 10), QRectF(), true).isEmpty(),
              QStringLiteral("picture on paper: an empty picture or sheet has no target"));
    }
    // an A5 area at the top-centre of the sheet: print A5 on an A4 sheet, then cut the A5 area out
    {
        const QRectF a4(0, 0, 2480.31, 3507.87); // A4 at 300 dpi (210 × 297 mm)
        const qreal mm = 300.0 / 25.4;
        const QRectF portrait = a5AreaOnPaper(a4, mm);
        check(qAbs(portrait.width() - 148.0 * mm) < 0.5 && qAbs(portrait.height() - 210.0 * mm) < 0.5 && qAbs(portrait.center().x() - a4.center().x()) < 0.01
                  && qAbs(portrait.top() - a4.top()) < 0.01 && portrait.left() > 0 && portrait.right() < a4.width() && qAbs(a4.bottom() - portrait.bottom() - 87.0 * mm) < 0.5,
              QStringLiteral("a5 area: on an A4 sheet the A5 area is 148 × 210 mm, at the top edge and centred left to right, with 87 mm of blank paper below it and blank bands at the sides"));
        const QRectF landscape = a5AreaOnPaper(QRectF(0, 0, 3507.87, 2480.31), mm);
        check(landscape.width() > landscape.height() && qAbs(landscape.width() - 210.0 * mm) < 0.5 && qAbs(landscape.height() - 148.0 * mm) < 0.5
                  && qAbs(landscape.center().x() - 3507.87 / 2.0) < 0.01 && qAbs(landscape.top()) < 0.01,
              QStringLiteral("a5 area: on a landscape sheet the A5 area is turned landscape too (210 × 148 mm), at the top edge and centred left to right"));
        const QRectF onA5(10, 20, 148.0 * mm, 210.0 * mm);
        const QRectF same = a5AreaOnPaper(onA5, mm);
        const QRectF onA6(0, 0, 105.0 * mm, 148.0 * mm);
        const QRectF small = a5AreaOnPaper(onA6, mm);
        check(qAbs(same.width() - onA5.width()) < 0.01 && qAbs(same.height() - onA5.height()) < 0.01 && qAbs(same.left() - 10) < 0.01 && qAbs(small.width() - onA6.width()) < 0.01
                  && qAbs(small.height() - onA6.height()) < 0.01,
              QStringLiteral("a5 area: on a sheet that is already A5 size or smaller the area is the whole sheet (the print is unchanged)"));
        check(a5AreaOnPaper(QRectF(), mm).isEmpty() && a5AreaOnPaper(a4, 0.0).isEmpty(), QStringLiteral("a5 area: an empty sheet or a zero scale has no area"));
        const QRectF areaMm = a5AreaOnPaper(QRectF(0, 0, 210.0, 297.0), 1.0); // A4 in millimetres
        check(qAbs(areaMm.left() - 31.0) < 0.01 && qAbs(areaMm.top()) < 0.01 && qAbs(areaMm.width() - 148.0) < 0.01 && qAbs(areaMm.height() - 210.0) < 0.01,
              QStringLiteral("a5 area: in millimetres the A5 area of an A4 sheet starts at the top edge, 31 mm from the left, 148 mm wide"));
    }
    check(PrintAssistantDialog::planSummary(a5Pages, {1, 2, 3, 4}, PrintSideMode::AutoDuplex) == QStringLiteral("4 of 4 pages · double-sided automatic: 2 sheets · fronts 1, 3 · backs 2, 4"),
          QStringLiteral("print plan: auto-duplex summary names sheets, fronts and backs"));
    const QString manualSummary = PrintAssistantDialog::planSummary(a5Pages, {1, 2, 3}, PrintSideMode::ManualDuplexShort);
    check(manualSummary.contains(QStringLiteral("double-sided manual, short edge, like a notepad")) && manualSummary.contains(QStringLiteral("2 sheets")) && manualSummary.contains(QStringLiteral("fronts 1, 3"))
              && manualSummary.contains(QStringLiteral("backs 2")) && manualSummary.contains(QStringLiteral("1 back side stays blank")),
          QStringLiteral("print plan: manual summary explains the flip, the pairing and the blank back side (“%1”)").arg(manualSummary));
    check(PrintAssistantDialog::planSummary(a5Pages, {1, 2, 3}, PrintSideMode::SingleSide) == QStringLiteral("3 of 4 pages · single-sided: 3 sheets · 1-3"),
          QStringLiteral("print plan: single-sided summary counts one sheet per page"));

    // the assistant dialog itself (never shown: offscreen smoke drives it through its API)
    {
        PrintAssistantDialog dlg(m_pages.pageCount(), m_pages.bookTitle(), this);
        check(dlg.pageCount() == a5Pages && dlg.allPages() && dlg.selectionValid() && dlg.selectedPages() == QVector<int>({1, 2, 3, 4}) && dlg.sheetRowCount() == 4,
              QStringLiteral("print assistant: starts single-sided with all %1 pages, one sheet each").arg(a5Pages));
        check(!dlg.fillSheetAvailable() && !dlg.fillSheet() && dlg.printerInfoText().contains(QStringLiteral("the book is scaled to fit the paper")) && !dlg.hasPageLayout(),
              QStringLiteral("print assistant: a book dialog has no fill-the-sheet option and no paper of its own until Properties… is used (%1)").arg(dlg.printerInfoText()));
        check(!dlg.a5Area(), QStringLiteral("print assistant: the A5-area option starts off"));
        check(!dlg.pictureZoom() && !dlg.printerInfoText().contains(QStringLiteral("zoomed by 5%")),
              QStringLiteral("print assistant: “Zoom picture-only pages by 5%” starts off and is not named in the printer line (%1)").arg(dlg.printerInfoText()));
        dlg.setPictureZoom(true);
        check(dlg.pictureZoom() && dlg.printerInfoText().contains(QStringLiteral("picture-only pages zoomed by 5%")),
              QStringLiteral("print assistant: ticking “Zoom picture-only pages by 5%” names it in the printer line (%1)").arg(dlg.printerInfoText()));
        dlg.setPictureZoom(false);
        check(!dlg.pictureZoom() && dlg.printerInfoText().contains(QStringLiteral("the book is scaled to fit the paper")),
              QStringLiteral("print assistant: unticking the 5% zoom returns to scaling the book to the paper"));
        dlg.setA5Area(true);
        check(dlg.a5Area() && dlg.printerInfoText().contains(QStringLiteral("paper: the printer's own")) && dlg.printerInfoText().contains(QStringLiteral("the book prints at A5 size at the top of the sheet")),
              QStringLiteral("print assistant: “Print only in an A5 area of the sheet” prints a book page at A5 size at the top of the sheet on the printer's own paper (%1)").arg(dlg.printerInfoText()));
        const QPageLayout a5Chosen(QPageSize(QPageSize::A5), QPageLayout::Portrait, QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
        check(!jobPageLayout(a5Chosen, true).isValid() && jobPageLayout(a5Chosen, false).pageSize().id() == QPageSize::A5 && !jobPageLayout(QPageLayout(), true).isValid(),
              QStringLiteral("print assistant: with the A5 area the job keeps the printer's own paper (the Properties… paper is not applied); without it the chosen paper is"));
        dlg.setA5Area(false);
        check(!dlg.a5Area() && dlg.printerInfoText().contains(QStringLiteral("the book is scaled to fit the paper")),
              QStringLiteral("print assistant: unticking the A5 area returns to scaling the book to the paper"));
        check(dlg.sheetCellText(0, 0) == QStringLiteral("Sheet 1") && dlg.sheetCellText(0, 1) == QStringLiteral("Page 1") && dlg.sheetCellText(0, 2) == QStringLiteral("—")
                  && dlg.sheetCellText(a5Pages - 1, 1) == QStringLiteral("Page %1").arg(a5Pages),
              QStringLiteral("print assistant: single-sided sheet table lists every sheet with no back side"));
        check(dlg.statusText() == dlg.summaryText() && dlg.summaryText().startsWith(QStringLiteral("4 of 4 pages · single-sided: 4 sheets · 1-4")),
              QStringLiteral("print assistant: status line shows the plan (%1)").arg(dlg.summaryText()));
        check(dlg.testPrintEnabled() == (dlg.printerNames().size() > 0) && dlg.printEnabled() == (dlg.printerNames().size() > 0),
              QStringLiteral("print assistant: Print and Test print follow the installed printers (found: %1)").arg(dlg.printerNames().join(QStringLiteral(", "))));

        dlg.setSideMode(PrintSideMode::AutoDuplex);
        check(dlg.sideMode() == PrintSideMode::AutoDuplex && dlg.sheetRowCount() == 2 && dlg.sheetCellText(0, 1) == QStringLiteral("Page 1") && dlg.sheetCellText(0, 2) == QStringLiteral("Page 2")
                  && dlg.sheetCellText(1, 1) == QStringLiteral("Page 3") && dlg.sheetCellText(1, 2) == QStringLiteral("Page 4"),
              QStringLiteral("print assistant: automatic double-sided pairs consecutive pages on 2 sheets"));
        check(dlg.summaryText().contains(QStringLiteral("double-sided automatic")) && dlg.summaryText().contains(QStringLiteral("fronts 1, 3")) && dlg.summaryText().contains(QStringLiteral("backs 2, 4")),
              QStringLiteral("print assistant: automatic double-sided summary names fronts and backs"));

        dlg.setParity(PageParity::Odd);
        check(dlg.selectedPages() == QVector<int>({1, 3}) && dlg.sheetRowCount() == 1 && dlg.sheetCellText(0, 1) == QStringLiteral("Page 1") && dlg.sheetCellText(0, 2) == QStringLiteral("Page 3"),
              QStringLiteral("print assistant: odd pages only leaves 2 pages (1, 3)"));
        dlg.setSideMode(PrintSideMode::SingleSide);
        check(dlg.selectedPages() == QVector<int>({1, 3}) && dlg.sheetRowCount() == 2 && dlg.sheetCellText(1, 1) == QStringLiteral("Page 3") && dlg.sheetCellText(1, 2) == QStringLiteral("—"),
              QStringLiteral("print assistant: odd pages only on single-sided sheets = two sheets (1, 3)"));
        dlg.setParity(PageParity::Even);
        check(dlg.selectedPages() == QVector<int>({2, 4}) && dlg.sheetCellText(0, 1) == QStringLiteral("Page 2") && dlg.sheetCellText(1, 1) == QStringLiteral("Page 4"),
              QStringLiteral("print assistant: even pages only on single-sided sheets = two sheets (2, 4)"));

        dlg.setParity(PageParity::All);
        dlg.setSideMode(PrintSideMode::ManualDuplexLong);
        dlg.setExcludedText(QStringLiteral("2"));
        check(dlg.selectionValid() && dlg.selectedPages() == QVector<int>({1, 3, 4}), QStringLiteral("print assistant: excluding page 2 leaves 1, 3, 4"));
        check(dlg.sheetRowCount() == 2 && dlg.sheetCellText(0, 1) == QStringLiteral("Page 1") && dlg.sheetCellText(0, 2) == QStringLiteral("Page 3") && dlg.sheetCellText(1, 1) == QStringLiteral("Page 4")
                  && dlg.sheetCellText(1, 2).contains(QStringLiteral("blank")),
              QStringLiteral("print assistant: manual duplex pairs the remaining pages and flags the blank back side"));
        check(dlg.summaryText().contains(QStringLiteral("double-sided manual, long edge, like a book page")) && dlg.summaryText().contains(QStringLiteral("1 back side stays blank")),
              QStringLiteral("print assistant: manual long-edge summary explains the flip and the blank back (%1)").arg(dlg.summaryText()));
        dlg.setSideMode(PrintSideMode::ManualDuplexShort);
        check(dlg.summaryText().contains(QStringLiteral("short edge, like a notepad")), QStringLiteral("print assistant: manual short-edge summary explains the other flip"));

        dlg.setSideMode(PrintSideMode::SingleSide);
        dlg.setExcludedText(QString());
        dlg.setAllPages(false);
        dlg.setPagesText(QStringLiteral("1-3"));
        check(dlg.allPages() == false && dlg.selectedPages() == QVector<int>({1, 2, 3}) && dlg.sheetRowCount() == 3 && dlg.summaryText().startsWith(QStringLiteral("3 of 4 pages · single-sided: 3 sheets · 1-3")),
              QStringLiteral("print assistant: specific pages “1-3”"));
        dlg.setParity(PageParity::Even);
        check(dlg.selectedPages() == QVector<int>({2}) && dlg.sheetRowCount() == 1 && dlg.summaryText().startsWith(QStringLiteral("1 of 4 pages")),
              QStringLiteral("print assistant: specific pages + even pages only leaves page 2"));
        dlg.setParity(PageParity::All);
        dlg.setPagesText(QStringLiteral("1-3, 9"));
        check(!dlg.selectionValid() && dlg.statusText().contains(QStringLiteral("outside this book (1-4)")) && dlg.sheetRowCount() == 0 && !dlg.printEnabled(),
              QStringLiteral("print assistant: an out-of-range page is explained and Print stays disabled"));
        dlg.setPagesText(QStringLiteral("x"));
        check(!dlg.selectionValid() && dlg.statusText().contains(QStringLiteral("not a page number")) && dlg.sheetRowCount() == 0 && !dlg.printEnabled(),
              QStringLiteral("print assistant: bad page syntax is explained and Print stays disabled"));
        dlg.setPagesText(QString());
        check(!dlg.selectionValid() && dlg.statusText().contains(QStringLiteral("enter page numbers")) && !dlg.printEnabled(),
              QStringLiteral("print assistant: “Specific pages” with an empty box is refused"));
        dlg.setPagesText(QStringLiteral("1-4"));
        dlg.setExcludedText(QStringLiteral("1-4"));
        check(!dlg.selectionValid() && dlg.statusText().contains(QStringLiteral("nothing left to print")) && dlg.sheetRowCount() == 0 && !dlg.printEnabled(),
              QStringLiteral("print assistant: excluding every selected page leaves nothing to print"));
        dlg.setExcludedText(QStringLiteral("zzz"));
        check(!dlg.selectionValid() && dlg.statusText().startsWith(QStringLiteral("Exclude pages:")) && !dlg.printEnabled(),
              QStringLiteral("print assistant: bad excluded-pages syntax is explained in the status line"));
        dlg.setExcludedText(QStringLiteral("2"));
        dlg.setParity(PageParity::Odd);
        check(dlg.selectionValid() && dlg.selectedPages() == QVector<int>({1, 3}) && dlg.printEnabled() == (dlg.printerNames().size() > 0) && dlg.summaryText().startsWith(QStringLiteral("2 of 4 pages · single-sided: 2 sheets · 1, 3")),
              QStringLiteral("print assistant: valid selection re-enables Print and updates the summary (%1)").arg(dlg.summaryText()));
        // invalid state never closes the dialog as "accepted"
        dlg.setPagesText(QStringLiteral("99"));
        dlg.accept();
        check(dlg.result() != QDialog::Accepted && !dlg.selectionValid(), QStringLiteral("print assistant: accept() refuses an invalid page selection"));

        // test sheet previews (side A and side B are real, different sheets)
        const QImage frontThumb = dlg.testPreview(PrintTest::Front, QSize(180, 254));
        const QImage backThumb = dlg.testPreview(PrintTest::Back, QSize(180, 254));
        auto darkPixels = [](const QImage &img) {
            int dark = 0;
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    const QRgb c = img.pixel(x, y);
                    if (qRed(c) + qGreen(c) + qBlue(c) < 3 * 200) ++dark;
                }
            }
            return dark;
        };
        check(frontThumb.size() == QSize(180, 254) && backThumb.size() == QSize(180, 254) && darkPixels(frontThumb) > 400 && darkPixels(backThumb) > 400 && frontThumb != backThumb,
              QStringLiteral("print assistant: test sheet previews render two different, inked sides (%1 / %2 dark pixels)").arg(darkPixels(frontThumb)).arg(darkPixels(backThumb)));
        // white border stays clean: the frame is inset, the outer 8 px ring is plain paper
        bool cleanBorder = true;
        for (int x = 0; x < frontThumb.width(); ++x) {
            for (int y : {2, frontThumb.height() - 3}) if (frontThumb.pixel(x, y) != qRgb(255, 255, 255)) cleanBorder = false;
        }
        check(cleanBorder, QStringLiteral("print assistant: test sheet thumbnails sit on a clean white sheet"));

        // on a short screen the dialog must stay usable: the options scroll inside the dialog
        // while Test print / Cancel / Print… stay pinned and visible at the bottom
        {
            PrintAssistantDialog small(m_pages.pageCount(), m_pages.bookTitle(), this);
            small.setAttribute(Qt::WA_DontShowOnScreen, true);
            small.resize(small.minimumSizeHint().width(), 420);
            small.show();
            QApplication::processEvents();
            QPushButton *printBtn = nullptr, *cancelBtn = nullptr, *testBtn = nullptr;
            for (QPushButton *b : small.findChildren<QPushButton *>()) {
                if (b->text() == QStringLiteral("Print…")) printBtn = b;
                else if (b->text() == QStringLiteral("Cancel")) cancelBtn = b;
                else if (b->text() == QStringLiteral("Test print")) testBtn = b;
            }
            const QScrollArea *body = small.findChild<QScrollArea *>();
            const QScrollBar *bar = body ? body->verticalScrollBar() : nullptr;
            auto shown = [&small](const QPushButton *b) {
                return b && b->isVisible() && small.rect().contains(b->mapTo(&small, QPoint(0, 0))) && small.rect().contains(b->mapTo(&small, QPoint(b->width() - 1, b->height() - 1)));
            };
            check(body && bar && bar->maximum() > 0 && shown(printBtn) && shown(cancelBtn) && shown(testBtn) && small.minimumSizeHint().height() <= 420,
                  QStringLiteral("print assistant: in a short 420 px tall window the options scroll and Print… / Cancel / Test print stay visible at the bottom (scroll range %1, smallest height %2)").arg(bar ? bar->maximum() : -1).arg(small.minimumSizeHint().height()));
            if (!screenshotPath.isEmpty()) {
                const QFileInfo si(screenshotPath);
                const QString dir = si.dir().absolutePath();
                if (QDir().mkpath(dir)) small.grab().save(QDir(dir).filePath(QStringLiteral("print-assistant-short.png")));
            }
            small.hide();
        }

        // screenshot of the real dialog for visual review (offscreen: never actually shown on a desktop)
        if (m_smokeTabs && !screenshotPath.isEmpty()) {
            dlg.setSideMode(PrintSideMode::AutoDuplex);
            dlg.setAllPages(true);
            dlg.setParity(PageParity::All);
            dlg.setPagesText(QStringLiteral("1-3"));
            dlg.setExcludedText(QStringLiteral("2"));
            dlg.setAttribute(Qt::WA_DontShowOnScreen, true);
            dlg.resize(880, 780);
            dlg.show();
            QApplication::processEvents();
            const QFileInfo si(screenshotPath);
            const QString base = si.dir().filePath(si.completeBaseName());
            dlg.grab().save(base + QStringLiteral("-print-assistant.png"));
            dlg.hide();
        }
    }

    // test sheet print path: side A and side B to a 2-page PDF, then a single side
    {
        auto testPdf = [&](const QString &name, const QVector<int> &sides) {
            const QString pdf = QDir(tempDir).filePath(name);
            QFile::remove(pdf);
            QPrinter printer(QPrinter::HighResolution);
            printer.setOutputFormat(QPrinter::PdfFormat);
            printer.setOutputFileName(pdf);
            printer.setResolution(600);
            printer.setPageSize(QPageSize(QSize(210, 297), QPageSize::Millimeter));
            printer.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
            QString terr;
            const bool ok = PrintTest::printSides(&printer, sides, &terr);
            QFile f(pdf);
            QByteArray bytes;
            if (f.open(QIODevice::ReadOnly)) bytes = f.readAll();
            return std::make_tuple(ok, bytes, terr);
        };
        const auto [okBoth, bytesBoth, errBoth] = testPdf(QStringLiteral("print-test-sheet.pdf"), {PrintTest::Front, PrintTest::Back});
        const int testPages = QString::fromLatin1(bytesBoth).count(QRegularExpression(QStringLiteral("/Type\\s*/Page\\b")));
        check(okBoth && bytesBoth.startsWith("%PDF") && testPages == 2, QStringLiteral("print test sheet: sides A + B print as a 2-page duplex job (%1 page(s), %2)").arg(testPages).arg(errBoth));
        check(bytesBoth.size() > 20000, QStringLiteral("print test sheet: the PDF carries the drawn sheet (%1 bytes)").arg(bytesBoth.size()));
        const auto [okOne, bytesOne, errOne] = testPdf(QStringLiteral("print-test-front.pdf"), {PrintTest::Front});
        const int onePages = QString::fromLatin1(bytesOne).count(QRegularExpression(QStringLiteral("/Type\\s*/Page\\b")));
        check(okOne && onePages == 1 && bytesOne != bytesBoth, QStringLiteral("print test sheet: a single side prints one page (front pass of a manual job)"));
        check(!PrintTest::printSides(nullptr, {PrintTest::Front}, &perr) && !perr.isEmpty() && !PrintTest::printSides(nullptr, {}, &perr), QStringLiteral("print test sheet: no printer / no side is refused"));
        // the paper and orientation chosen in Properties… reach the printer that does the job, with the side mode
        {
            QPrinter setup(QPrinter::HighResolution);
            setup.setOutputFormat(QPrinter::PdfFormat);
            setup.setOutputFileName(QDir(tempDir).filePath(QStringLiteral("print-layout-a5.pdf")));
            const QPageLayout a5(QPageSize(QPageSize::A5), QPageLayout::Landscape, QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
            applyPageLayoutAndSide(&setup, a5, PrintSideMode::AutoDuplex);
            const QPageLayout got = setup.pageLayout();
            const QRectF gotMm = got.fullRect(QPageLayout::Millimeter);
            check(got.pageSize().id() == QPageSize::A5 && got.orientation() == QPageLayout::Landscape && qAbs(gotMm.width() - 210.0) < 0.5 && qAbs(gotMm.height() - 148.0) < 0.5,
                  QStringLiteral("print layout: A5 landscape chosen in Properties… is applied to the job's printer (%1 × %2 mm)").arg(gotMm.width()).arg(gotMm.height()));
            setup.setPageLayout(QPageLayout(QPageSize(QPageSize::A4), QPageLayout::Portrait, QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter));
            applyPageLayoutAndSide(&setup, QPageLayout(), PrintSideMode::SingleSide);
            check(setup.pageLayout().pageSize().id() == QPageSize::A4 && setup.pageLayout().orientation() == QPageLayout::Portrait,
                  QStringLiteral("print layout: without a Properties… choice the printer's own paper stays"));
            // a PDF printer has no duplex setting, so the side mode is checked on the default printer (no job is started)
            const QPrinterInfo def = QPrinterInfo::defaultPrinter();
            if (!def.isNull()) {
                // Whether auto duplex can be switched on depends on the printer's current mode: while
                // a driver sits in a borderless / photo mode it may report no automatic duplex at
                // all (e.g. the Canon G3010 queue in its A4 borderless mode), and Qt then keeps the
                // job single-sided. Single-sided must always be reached.
                const bool canDuplex = def.supportedDuplexModes().contains(QPrinter::DuplexLongSide);
                QPrinter real(def, QPrinter::HighResolution);
                applyPageLayoutAndSide(&real, a5, PrintSideMode::AutoDuplex);
                const QPageLayout rg = real.pageLayout();
                const bool duplexOn = rg.pageSize().id() == QPageSize::A5 && rg.orientation() == QPageLayout::Landscape && real.duplex() == (canDuplex ? QPrinter::DuplexLongSide : QPrinter::DuplexNone);
                applyPageLayoutAndSide(&real, a5, PrintSideMode::SingleSide);
                check(duplexOn && real.duplex() == QPrinter::DuplexNone,
                      QStringLiteral("print layout: on the default printer the A5 landscape paper and the side mode reach the job's printer (auto duplex %1, single-sided off)").arg(canDuplex ? QStringLiteral("on") : QStringLiteral("not offered by the driver in its current mode")));
            }
        }
        // keep the rendered test sheet next to the other artifacts when a screenshot folder is known
        if (!screenshotPath.isEmpty()) {
            const QFileInfo si(screenshotPath);
            const QString dir = si.dir().absolutePath();
            if (QDir().mkpath(dir)) {
                for (int side : {PrintTest::Front, PrintTest::Back}) {
                    const QImage img = PrintTest::renderSide(side, QSize(540, 763));
                    img.save(QDir(dir).filePath(side == PrintTest::Front ? QStringLiteral("print-test-sheet-A.png") : QStringLiteral("print-test-sheet-B.png")));
                }
            }
        }
    }

    // printing a subset of the book through the new page-list overload (to PDF, 600 dpi like Save PDF)
    {
        auto subsetPdf = [&](const QString &name, const QVector<int> &pages1, PrintSideMode mode, QVector<int> *sent = nullptr) {
            const QString pdf = QDir(tempDir).filePath(name);
            QFile::remove(pdf);
            QPrinter printer(QPrinter::HighResolution);
            printer.setOutputFormat(QPrinter::PdfFormat);
            printer.setOutputFileName(pdf);
            printer.setResolution(600);
            printer.setPageSize(QPageSize(QSizeF(m_pages.spec().pageWmm(), m_pages.spec().pageHmm()), QPageSize::Millimeter));
            printer.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
            applySideMode(&printer, mode);
            // a manual job prints the fronts first (splitForDuplex), the backs in a second pass
            const DuplexSplit sp = splitForDuplex(pages1);
            const QVector<int> pass = sideModeIsManual(mode) ? sp.front : pages1;
            if (sent) *sent = pass;
            QString serr;
            const bool ok = m_pages.printTo(&printer, zeroBased(pass), &serr);
            QFile f(pdf);
            QByteArray bytes;
            if (f.open(QIODevice::ReadOnly)) bytes = f.readAll();
            return std::make_tuple(ok, bytes, serr);
        };
        const auto pdfPageCount = [](const QByteArray &b) {
            return QString::fromLatin1(b).count(QRegularExpression(QStringLiteral("/Type\\s*/Page\\b")));
        };
        QVector<int> sent;
        const auto [okEx, bytesEx, errEx] = subsetPdf(QStringLiteral("print-pages-2-4.pdf"), {2, 4}, PrintSideMode::SingleSide);
        check(okEx && pdfPageCount(bytesEx) == 2 && bytesEx.size() > 3000, QStringLiteral("print subset: pages 2 and 4 print as a 2-page PDF (%1 bytes, %2)").arg(bytesEx.size()).arg(errEx));
        const auto [okOdd, bytesOdd, errOdd] = subsetPdf(QStringLiteral("print-pages-odd.pdf"), selectPrintPages(a5Pages, PageParity::Odd, {}, {}), PrintSideMode::SingleSide);
        check(okOdd && pdfPageCount(bytesOdd) == 2 && bytesOdd != bytesEx, QStringLiteral("print subset: odd pages only (1, 3) print as a 2-page PDF"));
        const auto [okExcl, bytesExcl, errExcl] = subsetPdf(QStringLiteral("print-pages-excl.pdf"), selectPrintPages(a5Pages, PageParity::All, {}, {2, 4}), PrintSideMode::SingleSide);
        check(okExcl && pdfPageCount(bytesExcl) == 2 && bytesExcl != bytesEx, QStringLiteral("print subset: excluding pages 2 and 4 leaves pages 1 and 3 on 2 sheets"));
        const auto [okDup, bytesDup, errDup] = subsetPdf(QStringLiteral("print-pages-auto.pdf"), {1, 2, 3, 4}, PrintSideMode::AutoDuplex);
        check(okDup && pdfPageCount(bytesDup) == 4, QStringLiteral("print subset: automatic double-sided sends all 4 pages in one job (the printer pairs them)"));
        const auto [okMan, bytesMan, errMan] = subsetPdf(QStringLiteral("print-pages-manual-fronts.pdf"), {1, 2, 3, 4}, PrintSideMode::ManualDuplexLong, &sent);
        check(okMan && sent == QVector<int>({1, 3}) && pdfPageCount(bytesMan) == 2, QStringLiteral("print subset: manual duplex pass 1 prints only the fronts (pages 1, 3)"));
        check(zeroBased({1, 3, 4}) == QVector<int>({0, 2, 3}) && zeroBased({}).isEmpty(), QStringLiteral("print subset: 1-based page lists convert to 0-based document indexes"));

        // BookPages::printTo still honours a 1-based range set on the printer (the old behaviour)
        const QString ranged = QDir(tempDir).filePath(QStringLiteral("print-pages-range.pdf"));
        QFile::remove(ranged);
        QPrinter rangedPrinter(QPrinter::HighResolution);
        rangedPrinter.setOutputFormat(QPrinter::PdfFormat);
        rangedPrinter.setOutputFileName(ranged);
        rangedPrinter.setResolution(600);
        rangedPrinter.setPageSize(QPageSize(QSizeF(m_pages.spec().pageWmm(), m_pages.spec().pageHmm()), QPageSize::Millimeter));
        rangedPrinter.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
        rangedPrinter.setFromTo(2, 3);
        rangedPrinter.setPrintRange(QPrinter::PageRange);
        QString rerr;
        const bool okRange = m_pages.printTo(&rangedPrinter, &rerr);
        QFile rf(ranged);
        const QByteArray rangeBytes = rf.open(QIODevice::ReadOnly) ? rf.readAll() : QByteArray();
        check(okRange && pdfPageCount(rangeBytes) == 2, QStringLiteral("print subset: the old printer page range (2-3) still prints 2 pages (%1)").arg(rerr));
        check(m_pages.pagesMatchingRange(2, 3) == QVector<int>({1, 2}) && m_pages.pagesMatchingRange(3, 99) == QVector<int>({2, 3}) && m_pages.pagesMatchingRange(0, 0) == QVector<int>({0}),
              QStringLiteral("print subset: pagesMatchingRange clamps a 1-based range to the book"));
        check(!m_pages.printTo(&rangedPrinter, QVector<int>(), &rerr) && rerr.contains(QStringLiteral("no pages selected")), QStringLiteral("print subset: an empty page list is refused"));
        check(!m_pages.printTo(&rangedPrinter, QVector<int>({99}), &rerr) && rerr.contains(QStringLiteral("none of the selected pages")), QStringLiteral("print subset: page indexes outside the book are refused"));

        // "Print only in an A5 area of the sheet": the A5 book page is printed at A5 size at the
        // top of an A4 sheet. Printed on A4, rendered back and compared: the full-sheet print
        // puts ink all over the sheet (outside the top A5 area too); the A5-area print has ink
        // inside the A5 area and none at all outside it.
        auto bookOnA4 = [&](const QString &name, bool area, const QString &pngDir) {
            const QString pdf = QDir(tempDir).filePath(name);
            QFile::remove(pdf);
            QDir(pngDir).removeRecursively();
            QPrinter printer(QPrinter::HighResolution);
            printer.setOutputFormat(QPrinter::PdfFormat);
            printer.setOutputFileName(pdf);
            printer.setResolution(300);
            printer.setPageSize(QPageSize(QSize(210, 297), QPageSize::Millimeter));
            printer.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
            QString serr;
            const bool ok = m_pages.printTo(&printer, {0}, &serr, area);
            const QJsonObject params{{QStringLiteral("input"), QDir::toNativeSeparators(pdf)}, {QStringLiteral("out_dir"), QDir::toNativeSeparators(pngDir)},
                                     {QStringLiteral("pages"), QJsonArray{1}}, {QStringLiteral("dpi"), 72}};
            const RpcReply r = m_host.rpc().call(QStringLiteral("pdf.render"), params);
            return std::make_pair(ok, r.ok ? QImage(QDir(pngDir).filePath(QStringLiteral("page-0001.png"))) : QImage());
        };
        auto inkCount = [](const QImage &img, const QRectF &skip) {
            int n = 0;
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    if (skip.contains(QPointF(x + 0.5, y + 0.5))) continue;
                    const QColor c = img.pixelColor(x, y);
                    if (c.red() < 170 && c.green() < 170 && c.blue() < 170) ++n;
                }
            }
            return n;
        };
        const QString fullPngDir = QDir(tempDir).filePath(QStringLiteral("print-book-a4-full-png"));
        const QString areaPngDir = QDir(tempDir).filePath(QStringLiteral("print-book-a5area-png"));
        const auto [okFull, fullImg] = bookOnA4(QStringLiteral("print-book-a4-full.pdf"), false, fullPngDir);
        const auto [okArea, areaImg] = bookOnA4(QStringLiteral("print-book-a5area.pdf"), true, areaPngDir);
        const QRectF a5OnSheet = areaImg.isNull() ? QRectF() : a5AreaOnPaper(QRectF(0, 0, areaImg.width(), areaImg.height()), areaImg.width() / 210.0);
        const QRectF a5Inner = a5OnSheet.adjusted(-2, -2, 2, 2); // tolerance for the edge of the area at 72 dpi
        const int fullInk = fullImg.isNull() ? -1 : inkCount(fullImg, QRectF());
        const int fullInkOutside = fullImg.isNull() ? -1 : inkCount(fullImg, a5Inner);
        const int areaInk = areaImg.isNull() ? -1 : inkCount(areaImg, QRectF());
        const int areaInkOutside = areaImg.isNull() ? -1 : inkCount(areaImg, a5Inner);
        check(okFull && okArea && !fullImg.isNull() && !areaImg.isNull() && fullInk > 500 && fullInkOutside > 500 && areaInk > 500 && areaInkOutside == 0,
              QStringLiteral("print subset: with the A5-area option the book page is printed at A5 size at the top of the A4 sheet — ink inside the A5 area, none outside it (%1 ink, %2 outside; full sheet: %3 ink, %4 outside)").arg(areaInk).arg(areaInkOutside).arg(fullInk).arg(fullInkOutside));
        if (!screenshotPath.isEmpty() && !areaImg.isNull()) {
            const QFileInfo si(screenshotPath);
            const QString dir = si.dir().absolutePath();
            if (QDir().mkpath(dir)) areaImg.save(QDir(dir).filePath(QStringLiteral("print-book-a5-area.png")));
        }
        QDir(fullPngDir).removeRecursively();
        QDir(areaPngDir).removeRecursively();
    }

    // "Zoom picture-only pages by 5%": a book Print… option now (in the Print assistant, where
    // "Print only in an A5 area…" lives) — the printed page comes out 5% larger around its centre
    // and trimmed at the edges, while the preview (renderPage) stays un-zoomed. Prints page 1 of
    // a picture-only book to PDF and renders it back; blue is the test panel's colour.
    {
        QImage panel(800, 1200, QImage::Format_RGB32); // same shape as the preview comic test above
        panel.fill(QColor(30, 110, 190));
        QByteArray png;
        {
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            panel.save(&buf, "PNG");
        }
        BookPages zoomComic;
        zoomComic.setContent(QJsonObject{{QStringLiteral("title"), QStringLiteral("Zoom comic")},
                                         {QStringLiteral("chapters"), QJsonArray{QJsonObject{{QStringLiteral("path"), QStringLiteral("p.xhtml")},
                                                                                           {QStringLiteral("title"), QStringLiteral("Picture")},
                                                                                           {QStringLiteral("words"), 0},
                                                                                           {QStringLiteral("html"), QStringLiteral("<p align=\"center\"><img src=\"wpb-img:///img/0\"/></p>")}}}},
                                         {QStringLiteral("assets"), QJsonArray{QJsonObject{{QStringLiteral("path"), QStringLiteral("p.png")},
                                                                                          {QStringLiteral("mime"), QStringLiteral("image/png")},
                                                                                          {QStringLiteral("data"), QString::fromLatin1(png.toBase64())}}}}});
        zoomComic.setSpec(PageSpec(), PrintSettings());
        const QImage previewPage = zoomComic.renderPage(0, 1.0, 1.0, Qt::white).toImage().convertToFormat(QImage::Format_RGB32);
        auto printedPage = [&](bool zoom) {
            const QString pdf = QDir(tempDir).filePath(zoom ? QStringLiteral("print-zoom.pdf") : QStringLiteral("print-nozoom.pdf"));
            const QString pngDir = QDir(tempDir).filePath(zoom ? QStringLiteral("print-zoom-png") : QStringLiteral("print-nozoom-png"));
            QFile::remove(pdf);
            QDir(pngDir).removeRecursively();
            QPrinter printer(QPrinter::HighResolution);
            printer.setOutputFormat(QPrinter::PdfFormat);
            printer.setOutputFileName(pdf);
            printer.setResolution(300);
            printer.setPageSize(QPageSize(QSizeF(zoomComic.spec().pageWmm(), zoomComic.spec().pageHmm()), QPageSize::Millimeter));
            printer.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
            QString perr;
            const bool ok = zoomComic.printTo(&printer, {0}, &perr, false, zoom);
            const QJsonObject params{{QStringLiteral("input"), QDir::toNativeSeparators(pdf)}, {QStringLiteral("out_dir"), QDir::toNativeSeparators(pngDir)},
                                     {QStringLiteral("pages"), QJsonArray{1}}, {QStringLiteral("dpi"), 72}};
            const RpcReply r = m_host.rpc().call(QStringLiteral("pdf.render"), params);
            return std::make_pair(ok, r.ok ? QImage(QDir(pngDir).filePath(QStringLiteral("page-0001.png"))) : QImage());
        };
        const auto [okNoZoom, noZoomImg] = printedPage(false);
        const auto [okZoom, zoomImg] = printedPage(true);
        auto panelBlue = [](const QImage &im, int x, int y) {
            if (x < 0 || y < 0 || x >= im.width() || y >= im.height()) return false;
            const QRgb c = im.pixel(x, y);
            return qBlue(c) > 150 && qRed(c) < 80;
        };
        const QImage noZoom = noZoomImg.convertToFormat(QImage::Format_RGB32);
        const QImage zoomed = zoomImg.convertToFormat(QImage::Format_RGB32);
        const bool cornersClear = !noZoom.isNull() && !panelBlue(noZoom, 3, 3) && !panelBlue(noZoom, noZoom.width() - 4, noZoom.height() - 4)
                                  && panelBlue(noZoom, noZoom.width() / 2, noZoom.height() / 2);
        const bool cornersFilled = !zoomed.isNull() && panelBlue(zoomed, 3, 3) && panelBlue(zoomed, zoomed.width() - 4, zoomed.height() - 4)
                                   && panelBlue(zoomed, zoomed.width() / 2, zoomed.height() / 2);
        check(zoomComic.pageCount() == 1 && okNoZoom && okZoom && cornersClear && cornersFilled
                  && !panelBlue(previewPage, 3, 3) && panelBlue(previewPage, previewPage.width() / 2, previewPage.height() / 2),
              QStringLiteral("print: “Zoom picture-only pages by 5%” prints the picture 5% larger (corners filled, edges trimmed) while the preview stays un-zoomed (%1 × %2 sheet)")
                  .arg(zoomed.isNull() ? 0 : zoomed.width()).arg(zoomed.isNull() ? 0 : zoomed.height()));
        QDir(QDir(tempDir).filePath(QStringLiteral("print-nozoom-png"))).removeRecursively();
        QDir(QDir(tempDir).filePath(QStringLiteral("print-zoom-png"))).removeRecursively();
    }

    // print assistant settings are remembered with the rest (QSettings group "print/")
    setPrintDefaults(PrintSideMode::ManualDuplexLong, false, QStringLiteral("1-3, 5"), PageParity::Odd, QStringLiteral("3"), true, true, true);
    saveSettings();
    setPrintDefaults(PrintSideMode::SingleSide, true, QString(), PageParity::All, QString());
    loadSettings();
    {
        QSettings s;
        check(printSideMode() == PrintSideMode::ManualDuplexLong && !printAllPages() && printPagesText() == QStringLiteral("1-3, 5") && printParity() == PageParity::Odd && printExcludedText() == QStringLiteral("3")
                  && printPdfFillSheet() && printA5Area() && printPictureZoom() && s.value(QStringLiteral("print/sideMode")).toString() == QStringLiteral("manualLong") && s.value(QStringLiteral("print/parity")).toString() == QStringLiteral("odd")
                  && s.value(QStringLiteral("print/pdfFill")).toBool() && s.value(QStringLiteral("print/a5Area")).toBool() && s.value(QStringLiteral("print/pictureZoom")).toBool(),
              QStringLiteral("print assistant settings: side mode, page selection, parity, exclusions, PDF fill-the-sheet, the A5 area and the 5% picture zoom restored from QSettings"));
    }
    setPrintDefaults(PrintSideMode::SingleSide, true, QString(), PageParity::All, QString());
    saveSettings();

    // re-pagination follows page size and type settings (then back to A5 defaults)
    const int sizeIdx0 = m_sizeCombo->currentIndex();
    const double font0 = m_fontSize->value();
    const QString chapters0 = m_chapters->text();
    m_chapters->setText(QString());
    m_fontSize->setValue(6.0);
    m_sizeCombo->setCurrentIndex(m_sizeCombo->findData(QStringLiteral("A4")));
    refreshPreviewNow();
    const int tinyPages = previewPageCount();
    check(previewSizeLabel().startsWith(QStringLiteral("A4")) && tinyPages >= 1, QStringLiteral("preview: page size resolved through the host (A4)"));
    const QSize paperA4 = previewPaperPixels();
    check(paperA4.height() > 0 && qAbs(paperA4.width() * 297.0 / paperA4.height() - 210.0) < 4.0, QStringLiteral("preview: paper keeps A4 proportions (210 × 297)"));
    m_fontSize->setValue(24.0);
    refreshPreviewNow();
    check(previewPageCount() > tinyPages, QStringLiteral("preview: larger type re-paginates to more pages (%1 → %2)").arg(tinyPages).arg(previewPageCount()));
    m_fontSize->setValue(font0);
    m_chapters->setText(chapters0);
    m_sizeCombo->setCurrentIndex(sizeIdx0);
    refreshPreviewNow();
    check(previewPageCount() == a5Pages && previewSizeLabel().startsWith(QStringLiteral("A5")), QStringLiteral("preview: back to the A5 pagination"));

    // layout presets (editing fields above switched the combo to Custom; picking a recipe applies it)
    check(layoutPresetKeys().size() == 5 && m_presetCombo->count() == 6 && m_presetCombo->itemData(5).toString() == QStringLiteral("__custom__"), QStringLiteral("presets: five built-in recipes plus Custom in the combo"));
    m_presetCombo->setCurrentIndex(m_presetCombo->findData(QStringLiteral("a5-paperback")));
    check(currentLayoutPreset() == QStringLiteral("a5-paperback") && layoutParams().value(QStringLiteral("font-size")).toDouble() == 11.0 && layoutParams().value(QStringLiteral("inside")).toString() == QStringLiteral("18mm"),
          QStringLiteral("presets: choosing A5 paperback in the combo applies its values"));
    check(applyLayoutPreset(QStringLiteral("a5-large-print")) && currentLayoutPreset() == QStringLiteral("a5-large-print"), QStringLiteral("presets: large print A5 applied"));
    refreshPreviewNow();
    const QJsonObject largePrint = layoutParams();
    check(largePrint.value(QStringLiteral("font-size")).toDouble() == 15.0 && largePrint.value(QStringLiteral("line-height")).toDouble() == 1.6 && largePrint.value(QStringLiteral("size")).toString() == QStringLiteral("A5") && previewPageCount() > a5Pages,
          QStringLiteral("presets: large print uses 15 pt / 1.6 and needs more pages (%1 > %2)").arg(previewPageCount()).arg(a5Pages));
    m_fontSize->setValue(14.0);
    check(currentLayoutPreset() == QStringLiteral("__custom__") && m_presetCombo->currentData().toString() == QStringLiteral("__custom__"), QStringLiteral("presets: editing any field switches the combo to Custom"));
    check(applyLayoutPreset(QStringLiteral("manuscript-letter")) && layoutParams().value(QStringLiteral("size")).toString() == QStringLiteral("Letter") && layoutParams().value(QStringLiteral("align")).toString() == QStringLiteral("left") && layoutParams().value(QStringLiteral("font-size")).toDouble() == 12.0,
          QStringLiteral("presets: manuscript is Letter, 12 pt, left aligned"));
    check(applyLayoutPreset(QStringLiteral("trade-6x9")) && layoutParams().value(QStringLiteral("size")).toString() == QStringLiteral("US-Trade"), QStringLiteral("presets: trade paperback is 6 × 9 in"));
    check(applyLayoutPreset(QStringLiteral("a6-pocket")), QStringLiteral("presets: pocket A6 applied"));
    refreshPreviewNow();
    check(previewSizeLabel().startsWith(QStringLiteral("A6")) && previewPageCount() >= 2, QStringLiteral("presets: pocket A6 resolves to an A6 sheet with %1 page(s)").arg(previewPageCount()));
    check(!applyLayoutPreset(QStringLiteral("no-such-preset")) && currentLayoutPreset() == QStringLiteral("a6-pocket"), QStringLiteral("presets: unknown key rejected, current preset kept"));
    // the combo drives the same code path
    m_presetCombo->setCurrentIndex(m_presetCombo->findData(QStringLiteral("a5-paperback")));
    refreshPreviewNow();
    check(currentLayoutPreset() == QStringLiteral("a5-paperback") && previewPageCount() == a5Pages && previewSizeLabel().startsWith(QStringLiteral("A5")), QStringLiteral("presets: choosing A5 paperback in the combo restores the original pagination"));
    // custom size preset: custom width/height become editable and drive the layout
    m_sizeCombo->setCurrentIndex(m_sizeCombo->findData(QStringLiteral("__custom__")));
    check(m_customW->isEnabled() && m_customH->isEnabled() && currentLayoutPreset() == QStringLiteral("__custom__"), QStringLiteral("presets: custom size enables the width/height fields"));
    m_sizeCombo->setCurrentIndex(m_sizeCombo->findData(QStringLiteral("A5")));
    check(!m_customW->isEnabled() && !m_customH->isEnabled(), QStringLiteral("presets: leaving custom size disables the width/height fields"));

    // remembered settings: global defaults + a per-book copy keyed by the path hash
    applyLayoutPreset(QStringLiteral("a6-pocket"));
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("custom")));
    m_headerCustom->setText(QStringLiteral("Reading copy"));
    m_pageNumbers->setCurrentIndex(m_pageNumbers->findData(QStringLiteral("of")));
    m_firstPageNo->setValue(3);
    setViewMode(QStringLiteral("spread"));
    m_zoomCombo->setCurrentIndex(m_zoomCombo->findData(QStringLiteral("width")));
    check(currentLayoutPreset() == QStringLiteral("a6-pocket"), QStringLiteral("settings: print and view changes keep the chosen preset"));
    saveSettings();
    // change everything, then load the global settings back
    applyLayoutPreset(QStringLiteral("a5-paperback"));
    setViewMode(QStringLiteral("single"));
    m_zoomCombo->setCurrentIndex(m_zoomCombo->findData(QStringLiteral("fit")));
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("none")));
    m_headerCustom->clear();
    m_pageNumbers->setCurrentIndex(m_pageNumbers->findData(QStringLiteral("none")));
    m_firstPageNo->setValue(1);
    loadSettings();
    const QJsonObject restored = settingsValues();
    check(restored.value(QStringLiteral("size")).toString() == QStringLiteral("A6") && restored.value(QStringLiteral("fontSize")).toDouble() == 9.5 && currentLayoutPreset() == QStringLiteral("a6-pocket") && m_sizeCombo->currentData().toString() == QStringLiteral("A6"),
          QStringLiteral("settings: layout preset and values restored from QSettings"));
    check(restored.value(QStringLiteral("headerMode")).toString() == QStringLiteral("custom") && restored.value(QStringLiteral("headerCustom")).toString() == QStringLiteral("Reading copy") && m_headerCustom->isEnabled()
              && restored.value(QStringLiteral("pageNumbers")).toString() == QStringLiteral("of") && restored.value(QStringLiteral("firstPage")).toInt() == 3,
          QStringLiteral("settings: print settings restored (custom header text, page numbers, first number)"));
    check(restored.value(QStringLiteral("view")).toString() == QStringLiteral("spread") && viewMode() == QStringLiteral("spread") && m_viewCombo->currentData().toString() == QStringLiteral("spread")
              && restored.value(QStringLiteral("zoom")).toString() == QStringLiteral("width") && m_zoomCombo->currentData().toString() == QStringLiteral("width"),
          QStringLiteral("settings: view mode and zoom restored"));
    const QString bookKey = bookSettingsKey(m_bookPath);
    {
        QSettings s;
        check(s.contains(bookKey + QStringLiteral("/size")) && s.value(bookKey + QStringLiteral("/preset")).toString() == QStringLiteral("a6-pocket") && s.value(bookKey + QStringLiteral("/headerCustom")).toString() == QStringLiteral("Reading copy"),
              QStringLiteral("settings: per-book copy stored under %1…").arg(bookKey));
    }
    // per-book: what was saved for this book wins over different global settings
    applyLayoutPreset(QStringLiteral("trade-6x9"));
    setViewMode(QStringLiteral("single"));
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("none")));
    const bool bookRestored = loadBookSettings(m_bookPath);
    refreshPreviewNow();
    check(bookRestored && settingsValues().value(QStringLiteral("size")).toString() == QStringLiteral("A6") && currentLayoutPreset() == QStringLiteral("a6-pocket") && viewMode() == QStringLiteral("spread") && previewHeaderText() == QStringLiteral("Reading copy") && previewSizeLabel().startsWith(QStringLiteral("A6")),
          QStringLiteral("settings: reopening the book restores its own layout, print and view settings"));
    check(!loadBookSettings(QDir(tempDir).filePath(QStringLiteral("never-opened.epub"))), QStringLiteral("settings: a book that was never saved has no per-book settings"));
    // back to clean A5 defaults for the rest of the checks
    applyLayoutPreset(QStringLiteral("a5-paperback"));
    setViewMode(QStringLiteral("single"));
    m_zoomCombo->setCurrentIndex(m_zoomCombo->findData(QStringLiteral("fit")));
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("none")));
    m_headerCustom->clear();
    m_pageNumbers->setCurrentIndex(m_pageNumbers->findData(QStringLiteral("none")));
    m_firstPageNo->setValue(1);
    refreshPreviewNow();
    check(previewPageCount() == a5Pages && viewMode() == QStringLiteral("single") && previewHeaderText().isEmpty(), QStringLiteral("settings: defaults restored — A5, single page, no header"));

    // print html
    const QString htmlDir = QDir(tempDir).filePath(QStringLiteral("print"));
    err.clear();
    const bool htmlBuilt = buildPrintHtmlTo(htmlDir, &err);
    check(htmlBuilt && QFileInfo::exists(htmlDir + QStringLiteral("/sample-book-print.html")), QStringLiteral("print: HTML written"));
    if (htmlBuilt) {
        QFile f(htmlDir + QStringLiteral("/sample-book-print.html"));
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = f.readAll();
            check(bytes.contains("size: 148mm 210mm;"), QStringLiteral("print: A5 @page rule present"));
            check(bytes.contains("@import url(\"sample-book-assets/OEBPS/style.css\");"), QStringLiteral("print: original stylesheet linked"));
            check(bytes.contains("epub-toolkit · page layout"), QStringLiteral("print: toolkit layout active"));
        }
    }

    // pdf export (headless browser may not exist: both outcomes are valid)
    const QString pdfPath = QDir(tempDir).filePath(QStringLiteral("sample-A5.pdf"));
    const QJsonObject pdf = exportPdfTo(pdfPath);
    if (pdf.value(QStringLiteral("ok")).toBool()) {
        check(QFileInfo::exists(pdfPath) && QFileInfo(pdfPath).size() > 1000, QStringLiteral("pdf: rendered by %1").arg(pdf.value(QStringLiteral("browser")).toString()));
    } else {
        check(!pdf.value(QStringLiteral("error")).toString().isEmpty() && QFileInfo::exists(pdf.value(QStringLiteral("html_path")).toString()),
              QStringLiteral("pdf: no browser — print HTML kept and message shown"));
    }

    // optional screenshots of the other tabs (for visual review)
    if (m_smokeTabs && !screenshotPath.isEmpty()) {
        const QFileInfo si(screenshotPath);
        const QString base = si.dir().filePath(si.completeBaseName());
        const QList<QPair<int, QString>> shots{
            {0, QStringLiteral("-overview.png")},
            {1, QStringLiteral("-preview.png")},
            {2, QStringLiteral("-spell.png")},
            {3, QStringLiteral("-validate.png")},
            {4, QStringLiteral("-layout.png")},
        };
        for (const auto &shot : shots) {
            m_tabs->setCurrentIndex(shot.first);
            if (shot.first == 2 && m_spellTable->rowCount() > 0) {
                selectSpellWord(QStringLiteral("recieved"));
            }
            QApplication::processEvents();
            renderPreviewPage(); // the viewport was resized when the tab became visible
            QApplication::processEvents();
            grab().save(base + shot.second);
        }
    }

    // non-blocking open: returns at once, the book arrives through the event loop, busy state is
    // cleared again and the real --book smoke run (nested event loop) still ends synchronized
    {
        const QString abs = m_bookPath;
        const int pagesBefore = previewPageCount();
        bool settledOk = false;
        int settledCount = 0;
        const QMetaObject::Connection settled = connect(this, &MainWindow::openSettled, this, [&](bool ok, const QString &) { settledOk = ok; ++settledCount; });
        openBookAsync(abs);
        check(m_opening && m_host.rpc().isBusy() && !m_openAct->isEnabled() && !m_spellAct->isEnabled() && !centralWidget()->isEnabled(),
              QStringLiteral("async open: openBookAsync() returns while the host answer is pending, controls locked and a wait cursor is shown"));
        check(m_bookPath == abs && previewPageCount() == pagesBefore, QStringLiteral("async open: the window is still listening to the event loop for the reply"));
        QEventLoop wait;
        connect(this, &MainWindow::openSettled, &wait, [&wait](bool, const QString &) { wait.quit(); });
        wait.exec();
        disconnect(settled);
        check(settledOk && settledCount == 1 && !m_opening && !m_host.rpc().isBusy() && centralWidget()->isEnabled() && m_openAct->isEnabled() && m_spellAct->isEnabled()
                  && m_bookPath == abs && previewPageCount() > 0 && recentBooks().size() == 1 && m_report.value(QStringLiteral("spine_count")).toInt() == 3,
              QStringLiteral("async open: the reply re-opens the same book, settles once and unlocks the window [ok=%1 count=%2 opening=%3 busy=%4 enabled=%5/%6/%7 sameBook=%8 pages %9/%10 recent=%11 spine=%12]")
                  .arg(settledOk).arg(settledCount).arg(m_opening).arg(m_host.rpc().isBusy()).arg(centralWidget()->isEnabled()).arg(m_openAct->isEnabled()).arg(m_spellAct->isEnabled())
                  .arg(m_bookPath == abs).arg(previewPageCount()).arg(pagesBefore).arg(recentBooks().size()).arg(m_report.value(QStringLiteral("spine_count")).toInt()));
        check(QApplication::overrideCursor() == nullptr, QStringLiteral("async open: the wait cursor is restored afterwards"));
        // a second open while one is in flight is ignored
        int duringCount = 0;
        const QMetaObject::Connection counted = connect(this, &MainWindow::openSettled, this, [&](bool, const QString &) { ++duringCount; });
        openBookAsync(abs);
        openBookAsync(abs);
        check(m_opening && m_host.rpc().isBusy(), QStringLiteral("async open: a second request while one is in flight is ignored"));
        QEventLoop wait2;
        connect(this, &MainWindow::openSettled, &wait2, [&wait2](bool, const QString &) { wait2.quit(); });
        wait2.exec();
        disconnect(counted);
        check(duringCount == 1 && !m_opening && m_bookPath == abs, QStringLiteral("async open: the first request still settles once"));
        // failures come back through the same signal: a missing file is refused before the host is asked
        bool failOk = false;
        QString failError;
        int failCount = 0;
        const QMetaObject::Connection failConn = connect(this, &MainWindow::openSettled, this, [&](bool ok, const QString &) { failOk = ok; ++failCount; });
        const bool missing = openBook(QDir(tempDir).filePath(QStringLiteral("does-not-exist.epub")), &failError);
        check(!missing && !failOk && failCount == 0 && failError.contains(QStringLiteral("File not found")) && !m_opening && centralWidget()->isEnabled()
                  && m_bookPath == abs && recentBooks().size() == 1,
              QStringLiteral("open: a missing file is refused before the host is asked, the open book is untouched"));
        // a rejected book.open (not an EPUB) reports the host's error and leaves the window usable
        const QString notEpub = QDir(tempDir).filePath(QStringLiteral("not-a-book.epub"));
        {
            QFile junk(notEpub);
            junk.open(QIODevice::WriteOnly);
            junk.write("this is not a zip archive");
        }
        failOk = true;
        failError.clear();
        const bool bad = openBook(notEpub, &failError);
        disconnect(failConn);
        check(!bad && !failOk && failCount == 1 && !failError.isEmpty() && !m_opening && !m_host.rpc().isBusy() && centralWidget()->isEnabled() && m_openAct->isEnabled() && m_bookPath == abs
                  && recentBooks().size() == 1,
              QStringLiteral("open: a book the host rejects keeps the previous book open (%1)").arg(failError));
    }

    // A showcase state for the preview screenshots: clean A5, single page, running header + "x / y"
    // folios, page 1. (The async-open checks above re-opened the book, which restored its saved
    // per-book layout, so reset to A5 first.)
    applyLayoutPreset(QStringLiteral("a5-paperback"));
    setViewMode(QStringLiteral("single"));
    m_zoomCombo->setCurrentIndex(m_zoomCombo->findData(QStringLiteral("fit")));
    m_headerCustom->clear();
    m_headerMode->setCurrentIndex(m_headerMode->findData(QStringLiteral("both")));
    m_pageNumbers->setCurrentIndex(m_pageNumbers->findData(QStringLiteral("of")));
    m_firstPageNo->setValue(1);
    setPreviewPage(1);
    statusBar()->showMessage(QStringLiteral("Loaded %1").arg(QFileInfo(m_bookPath).fileName()));
    QApplication::processEvents();

    // main screenshot: the Preview tab with the book's first page
    m_tabs->setCurrentIndex(1);
    setPreviewPage(1);
    QApplication::processEvents();
    renderPreviewPage();
    QApplication::processEvents();
    if (!screenshotPath.isEmpty()) {
        QDir().mkpath(QFileInfo(screenshotPath).absolutePath());
        check(grab().save(screenshotPath), QStringLiteral("screenshot saved"));
    }

    // PDF import (after the screenshots, so they still show the sample book): the PDF written by
    // the built-in print engine earlier is turned into a reflowable EPUB copy and opened.
    {
        const QString pdfSource = QDir(tempDir).filePath(QStringLiteral("sample-preview.pdf"));
        const QString imported = QDir(tempDir).filePath(QStringLiteral("sample-imported.epub"));
        const QString imported2 = QDir(tempDir).filePath(QStringLiteral("sample-imported-2.epub"));
        const QString bookBefore = m_bookPath;
        auto fileBytes = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const QByteArray pdfBefore = fileBytes(pdfSource);
        check(pdfBefore.size() > 2000 && pdfBefore.startsWith("%PDF-"), QStringLiteral("pdf import: the PDF printed earlier is the source"));
        // refusals are decided before the host is asked
        err.clear();
        check(!importPdf(pdfSource, pdfSource, &err) && err.contains(QStringLiteral("must differ")), QStringLiteral("pdf import: output == input PDF is refused"));
        err.clear();
        check(!importPdf(pdfSource, bookBefore, &err) && err.contains(QStringLiteral("open book")), QStringLiteral("pdf import: output == the open book is refused"));
        err.clear();
        check(!importPdf(QDir(tempDir).filePath(QStringLiteral("no-such.pdf")), imported, &err) && err.contains(QStringLiteral("File not found")), QStringLiteral("pdf import: a missing PDF is refused"));
        const QString junkPdf = QDir(tempDir).filePath(QStringLiteral("junk.pdf"));
        {
            QFile f(junkPdf);
            if (f.open(QIODevice::WriteOnly)) f.write("this is not a PDF");
        }
        QFile::remove(imported);
        err.clear();
        check(!importPdf(junkPdf, imported, &err) && err.contains(QStringLiteral("Not a PDF")) && !QFileInfo::exists(imported) && m_bookPath == bookBefore,
              QStringLiteral("pdf import: a file that is not a PDF is refused with a clear message and nothing is written"));
        // blocking conversion of the real PDF
        err.clear();
        const bool direct = importPdf(pdfSource, imported, &err);
        check(direct && QFileInfo(imported).exists() && QFileInfo(imported).size() > 1500 && m_bookPath == bookBefore && m_report.value(QStringLiteral("spine_count")).toInt() == 3
                  && fileBytes(pdfSource) == pdfBefore,
              QStringLiteral("pdf import: the PDF is converted to an EPUB copy; the PDF and the open book stay as they were"));
        // background import, then the copy opens like any other book
        QFile::remove(imported2);
        bool impSettled = false;
        int impCount = 0;
        QString impError = QStringLiteral("unset");
        const QMetaObject::Connection impConn = connect(this, &MainWindow::openSettled, this, [&](bool ok, const QString &e) {
            impSettled = ok;
            impError = e;
            ++impCount;
        });
        const bool started = beginImportPdf(pdfSource, imported2);
        check(started && m_opening && m_host.rpc().isBusy() && !m_importPdfAct->isEnabled() && !m_openAct->isEnabled() && !centralWidget()->isEnabled(),
              QStringLiteral("pdf import: beginImportPdf() returns while the host converts, controls locked and a wait cursor is shown"));
        check(m_bookPath == bookBefore && !QFileInfo::exists(imported2), QStringLiteral("pdf import: the window keeps listening to the event loop for the reply"));
        if (started) {
            QEventLoop waitImp;
            connect(this, &MainWindow::openSettled, &waitImp, [&waitImp](bool, const QString &) { waitImp.quit(); });
            waitImp.exec();
        }
        disconnect(impConn);
        check(impSettled && impError.isEmpty() && impCount == 1 && !m_opening && !m_host.rpc().isBusy() && QApplication::overrideCursor() == nullptr && centralWidget()->isEnabled()
                  && m_openAct->isEnabled() && m_importPdfAct->isEnabled(),
              QStringLiteral("pdf import: the copy is converted, opened in the reader and the window is unlocked"));
        check(m_bookPath == QFileInfo(imported2).absoluteFilePath() && previewPageCount() > 0 && m_pages.chapterStarts().size() == 3
                  && m_report.value(QStringLiteral("total_words")).toInt() == 547 && m_report.value(QStringLiteral("spine_count")).toInt() == 3
                  && m_lastValidation.value(QStringLiteral("ok")).toBool() && m_report.value(QStringLiteral("warnings")).toArray().isEmpty(),
              QStringLiteral("pdf import: the imported EPUB opens like any book (%1 preview pages, %2 words, validation ok) [chapters=%3 spine=%4 valid=%5 warnings=%6]")
                  .arg(previewPageCount()).arg(m_report.value(QStringLiteral("total_words")).toInt()).arg(m_pages.chapterStarts().size())
                  .arg(m_report.value(QStringLiteral("spine_count")).toInt()).arg(m_lastValidation.value(QStringLiteral("ok")).toBool()).arg(m_report.value(QStringLiteral("warnings")).toArray().size()));
    }

    // Direct PDF printing (after the PDF import block, so the converted copy is the open book): the
    // same PDF is printed as it is — the host renders the chosen pages to pictures and the print
    // assistant sends them straight to the printer. No EPUB is made; the open book and the PDF
    // itself stay exactly as they were.
    {
        const QString pdfSource = QDir(tempDir).filePath(QStringLiteral("sample-preview.pdf"));
        const QString junkPdf = QDir(tempDir).filePath(QStringLiteral("junk.pdf"));
        const QString bookBefore = m_bookPath;
        const int bookPagesBefore = previewPageCount();
        const int bookWordsBefore = m_report.value(QStringLiteral("total_words")).toInt();
        auto fileBytes = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const QByteArray pdfBefore = fileBytes(pdfSource);
        const QStringList epubsBefore = QDir(tempDir).entryList({QStringLiteral("*.epub")}, QDir::Files, QDir::Name);

        // the toolbar offers both PDF actions; converting is one explicit choice among two
        check(m_printPdfAct && m_printPdfAct->text() == QStringLiteral("Print PDF…") && m_printPdfAct->isEnabled() && m_importPdfAct && m_importPdfAct->text() == QStringLiteral("Convert PDF to EPUB…")
                  && m_importPdfAct->isEnabled(),
              QStringLiteral("pdf print: toolbar has Print PDF… next to Convert PDF to EPUB…"));

        // page info: bad inputs are refused before the host is asked; the real PDF reports its pages
        int infoPages = -1;
        QString infoTitle = QStringLiteral("unset");
        err.clear();
        check(!pdfPageInfo(QDir(tempDir).filePath(QStringLiteral("no-such.pdf")), &infoPages, &infoTitle, &err) && err.contains(QStringLiteral("File not found")) && infoPages == -1 && infoTitle == QStringLiteral("unset"),
              QStringLiteral("pdf print: page info refuses a missing PDF"));
        err.clear();
        check(!pdfPageInfo(junkPdf, &infoPages, &infoTitle, &err) && err.contains(QStringLiteral("Not a PDF")) && infoPages == -1, QStringLiteral("pdf print: page info refuses a file that is not a PDF (%1)").arg(err));
        err.clear();
        const bool infoOk = pdfPageInfo(pdfSource, &infoPages, &infoTitle, &err);
        check(infoOk && infoPages == 4 && infoTitle == QStringLiteral("sample-preview"), QStringLiteral("pdf print: the PDF reports 4 pages and its own title (%1, %2)").arg(infoTitle, err));

        // render only the chosen pages to PNG pictures (1 and 3 of 4)
        const QString renderDir = QDir(tempDir).filePath(QStringLiteral("pdf-print-render"));
        QDir(renderDir).removeRecursively();
        QJsonObject rendered;
        err.clear();
        const bool renderOk = renderPdfPages(pdfSource, {1, 3}, renderDir, &rendered, &err);
        const QJsonArray renderedPages = rendered.value(QStringLiteral("pages")).toArray();
        const QString pic1 = QDir(renderDir).filePath(QStringLiteral("page-0001.png"));
        const QString pic3 = QDir(renderDir).filePath(QStringLiteral("page-0003.png"));
        check(renderOk && renderedPages.size() == 2 && rendered.value(QStringLiteral("dpi")).toInt() == 300 && QFileInfo(pic1).size() > 1000 && QFileInfo(pic3).size() > 1000
                  && !QFileInfo::exists(QDir(renderDir).filePath(QStringLiteral("page-0002.png"))) && !QFileInfo::exists(QDir(renderDir).filePath(QStringLiteral("page-0004.png"))),
              QStringLiteral("pdf print: pages 1 and 3 are rendered to pictures at 300 dpi, the other pages are not (%1)").arg(err));
        const QImage img1(pic1), img3(pic3);
        check(!img1.isNull() && !img3.isNull() && img3.size() == img1.size() && img1.width() >= 1700 && img1.width() <= 1800 && img1.height() >= 2400 && img1.height() <= 2550 && img1 != img3,
              QStringLiteral("pdf print: the pictures load as real page images (%1 × %2 px)").arg(img1.width()).arg(img1.height()));
        check(renderedPages.size() == 2 && renderedPages.at(0).toObject().value(QStringLiteral("page")).toInt() == 1 && renderedPages.at(1).toObject().value(QStringLiteral("page")).toInt() == 3
                  && renderedPages.at(0).toObject().value(QStringLiteral("path")).toString().endsWith(QStringLiteral("page-0001.png"), Qt::CaseInsensitive)
                  && renderedPages.at(1).toObject().value(QStringLiteral("width")).toInt() == img3.width(),
              QStringLiteral("pdf print: the render result lists the rendered pages with their picture paths and sizes"));
        err.clear();
        check(!renderPdfPages(pdfSource, {9}, QDir(renderDir).filePath(QStringLiteral("outside")), nullptr, &err) && err.contains(QStringLiteral("outside this PDF"))
                  && !QFileInfo::exists(QDir(renderDir).filePath(QStringLiteral("outside"))),
              QStringLiteral("pdf print: a page outside the PDF is refused with a clear message and nothing is rendered (%1)").arg(err));
        err.clear();
        check(!renderPdfPages(junkPdf, {1}, QDir(renderDir).filePath(QStringLiteral("junkout")), nullptr, &err) && err.contains(QStringLiteral("Not a PDF")),
              QStringLiteral("pdf print: rendering a file that is not a PDF is refused"));
        err.clear();
        check(!renderPdfPages(QDir(tempDir).filePath(QStringLiteral("no-such.pdf")), {1}, renderDir, nullptr, &err) && err.contains(QStringLiteral("File not found")),
              QStringLiteral("pdf print: rendering a missing PDF is refused"));
        err.clear();
        check(!beginRenderPdfPages(QDir(tempDir).filePath(QStringLiteral("no-such.pdf")), {1}, renderDir) && pdfRenderError().contains(QStringLiteral("File not found")) && !pdfRenderSucceeded() && !m_opening
                  && centralWidget()->isEnabled(),
              QStringLiteral("pdf print: background rendering refuses a missing PDF before the host is asked"));

        // the pictures go straight to a printer; here the printer writes a PDF file (QPrinter::PdfFormat)
        auto pdfPrinter = [&](const QString &name) {
            const QString pdf = QDir(tempDir).filePath(name);
            QFile::remove(pdf);
            auto printer = std::make_unique<QPrinter>(QPrinter::HighResolution);
            printer->setOutputFormat(QPrinter::PdfFormat);
            printer->setOutputFileName(pdf);
            printer->setResolution(300);
            printer->setPageSize(QPageSize(QSize(210, 297), QPageSize::Millimeter));
            printer->setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
            return printer;
        };
        auto printPictures = [&](const QString &name, const QString &dir, const QVector<int> &pages, QString *perr = nullptr, bool fill = false) {
            const auto printer = pdfPrinter(name);
            QString lerr;
            const bool ok = printPdfImagesTo(printer.get(), dir, pages, &lerr, fill);
            if (perr) *perr = lerr;
            return std::make_tuple(ok, fileBytes(printer->outputFileName()), lerr);
        };
        const auto pdfPageCount = [](const QByteArray &b) {
            return QString::fromLatin1(b).count(QRegularExpression(QStringLiteral("/Type\\s*/Page\\b")));
        };
        const auto [okPics, bytesPics, errPics] = printPictures(QStringLiteral("pdf-print-pictures.pdf"), renderDir, {1, 3});
        check(okPics && bytesPics.startsWith("%PDF") && pdfPageCount(bytesPics) == 2 && bytesPics.size() > 20000,
              QStringLiteral("pdf print: the two page pictures print as a 2-page job on the chosen printer (%1, %2)").arg(formatBytes(bytesPics.size()), errPics));
        const auto [okOnePic, bytesOnePic, errOnePic] = printPictures(QStringLiteral("pdf-print-picture-one.pdf"), renderDir, {3});
        check(okOnePic && pdfPageCount(bytesOnePic) == 1 && bytesOnePic != bytesPics, QStringLiteral("pdf print: a single chosen page prints one sheet (%1)").arg(errOnePic));
        const auto [okFitOne, bytesFitOne, errFitOne] = printPictures(QStringLiteral("pdf-print-fit-one.pdf"), renderDir, {1});
        const auto [okFillOne, bytesFillOne, errFillOne] = printPictures(QStringLiteral("pdf-print-fill-one.pdf"), renderDir, {1}, nullptr, true);
        check(okFitOne && pdfPageCount(bytesFitOne) == 1 && okFillOne && pdfPageCount(bytesFillOne) == 1 && bytesFillOne.size() > 20000 && bytesFitOne != bytesFillOne,
              QStringLiteral("pdf print: filling the sheet (crop) prints the same page across the whole paper, unlike fitting it (%1, %2)").arg(errFitOne, errFillOne));
        // fit vs fill end to end: a wide red picture (3:1) on A4 paper. Fitted it sits in the middle
        // with white bands above and below; filled, the red reaches all four paper corners and the
        // left and right of the picture are cropped away.
        {
            const QString wideDir = QDir(tempDir).filePath(QStringLiteral("pdf-print-wide"));
            const QString fitPngDir = QDir(tempDir).filePath(QStringLiteral("pdf-print-wide-fit-png"));
            const QString fillPngDir = QDir(tempDir).filePath(QStringLiteral("pdf-print-wide-fill-png"));
            for (const QString &d : {wideDir, fitPngDir, fillPngDir}) QDir(d).removeRecursively();
            QDir().mkpath(wideDir);
            QImage wide(600, 200, QImage::Format_RGB32);
            wide.fill(QColor(220, 30, 30));
            const bool picSaved = wide.save(QDir(wideDir).filePath(QStringLiteral("page-0001.png")));
            const auto [okFitW, bytesFitW, errFitW] = printPictures(QStringLiteral("pdf-print-wide-fit.pdf"), wideDir, {1});
            const auto [okFillW, bytesFillW, errFillW] = printPictures(QStringLiteral("pdf-print-wide-fill.pdf"), wideDir, {1}, nullptr, true);
            auto renderBack = [&](const QString &pdfName, const QString &outDir) {
                const QJsonObject params{{QStringLiteral("input"), QDir::toNativeSeparators(QDir(tempDir).filePath(pdfName))},
                                         {QStringLiteral("out_dir"), QDir::toNativeSeparators(outDir)},
                                         {QStringLiteral("pages"), QJsonArray{1}},
                                         {QStringLiteral("dpi"), 72}};
                const RpcReply r = m_host.rpc().call(QStringLiteral("pdf.render"), params);
                return r.ok ? QImage(QDir(outDir).filePath(QStringLiteral("page-0001.png"))) : QImage();
            };
            const QImage fitImg = renderBack(QStringLiteral("pdf-print-wide-fit.pdf"), fitPngDir);
            const QImage fillImg = renderBack(QStringLiteral("pdf-print-wide-fill.pdf"), fillPngDir);
            auto isRed = [](const QColor &c) { return c.red() > 170 && c.green() < 100 && c.blue() < 100; };
            auto isWhite = [](const QColor &c) { return c.red() > 235 && c.green() > 235 && c.blue() > 235; };
            const bool fitOk = !fitImg.isNull() && isWhite(fitImg.pixelColor(fitImg.width() / 2, 3)) && isRed(fitImg.pixelColor(fitImg.width() / 2, fitImg.height() / 2))
                               && isWhite(fitImg.pixelColor(fitImg.width() / 2, fitImg.height() - 4)) && isRed(fitImg.pixelColor(2, fitImg.height() / 2));
            const bool fillOk = !fillImg.isNull() && isRed(fillImg.pixelColor(3, 3)) && isRed(fillImg.pixelColor(fillImg.width() - 4, 3)) && isRed(fillImg.pixelColor(3, fillImg.height() - 4))
                                && isRed(fillImg.pixelColor(fillImg.width() - 4, fillImg.height() - 4)) && isRed(fillImg.pixelColor(fillImg.width() / 2, fillImg.height() / 2));
            check(picSaved && okFitW && okFillW && bytesFitW != bytesFillW && fitOk && fillOk,
                  QStringLiteral("pdf print: on the printed A4 sheet the wide picture is fitted with white above and below, but fills the sheet corner to corner when filling (%1, %2)").arg(errFitW, errFillW));
            if (!screenshotPath.isEmpty() && !fitImg.isNull() && !fillImg.isNull()) {
                const QFileInfo si(screenshotPath);
                const QString dir = si.dir().absolutePath();
                if (QDir().mkpath(dir)) {
                    fitImg.save(QDir(dir).filePath(QStringLiteral("print-pdf-wide-fit.png")));
                    fillImg.save(QDir(dir).filePath(QStringLiteral("print-pdf-wide-fill.png")));
                }
            }
            for (const QString &d : {wideDir, fitPngDir, fillPngDir}) QDir(d).removeRecursively();
        }
        // "Print only in an A5 area of the sheet": a red A5-shaped page picture printed on an A4
        // sheet only covers the top-centre A5 area (flush with the top edge, centred left to
        // right) — the rest of the sheet stays white, so the A5 area can be cut out as a
        // borderless A5 page (e.g. from an A4 borderless print).
        {
            const QString a5Dir = QDir(tempDir).filePath(QStringLiteral("pdf-print-a5pic"));
            const QString a5PngDir = QDir(tempDir).filePath(QStringLiteral("pdf-print-a5area-png"));
            for (const QString &d : {a5Dir, a5PngDir}) QDir(d).removeRecursively();
            QDir().mkpath(a5Dir);
            QImage a5Pic(420, 595, QImage::Format_RGB32);
            a5Pic.fill(QColor(220, 30, 30));
            const bool saved5 = a5Pic.save(QDir(a5Dir).filePath(QStringLiteral("page-0001.png")));
            const auto p5 = pdfPrinter(QStringLiteral("pdf-print-a5area.pdf"));
            QString err5;
            const bool ok5 = printPdfImagesTo(p5.get(), a5Dir, {1}, &err5, false, true);
            const QJsonObject rparams{{QStringLiteral("input"), QDir::toNativeSeparators(p5->outputFileName())}, {QStringLiteral("out_dir"), QDir::toNativeSeparators(a5PngDir)},
                                      {QStringLiteral("pages"), QJsonArray{1}}, {QStringLiteral("dpi"), 72}};
            const RpcReply rr5 = m_host.rpc().call(QStringLiteral("pdf.render"), rparams);
            const QImage img5 = rr5.ok ? QImage(QDir(a5PngDir).filePath(QStringLiteral("page-0001.png"))) : QImage();
            auto isRed5 = [](const QColor &c) { return c.red() > 170 && c.green() < 100 && c.blue() < 100; };
            auto isWhite5 = [](const QColor &c) { return c.red() > 235 && c.green() > 235 && c.blue() > 235; };
            const QRectF area5 = a5AreaOnPaper(QRectF(0, 0, img5.width(), img5.height()), img5.width() / 210.0);
            const QRectF inner5 = area5.adjusted(3, 3, -3, -3);
            const bool extentOk = !img5.isNull() && isRed5(img5.pixelColor(img5.width() / 2, img5.height() / 2)) && isRed5(img5.pixelColor(img5.width() / 2, 1)) // red reaches the top edge
                                  && isRed5(img5.pixelColor(int(inner5.left()) + 1, int(inner5.top()) + 1)) && isRed5(img5.pixelColor(int(inner5.right()) - 1, int(inner5.top()) + 1))
                                  && isRed5(img5.pixelColor(int(inner5.left()) + 1, int(inner5.bottom()) - 1)) && isRed5(img5.pixelColor(int(inner5.right()) - 1, int(inner5.bottom()) - 1));
            const int midY = int(area5.center().y());
            const bool blankOk = !img5.isNull() && qAbs(area5.top()) < 0.01 && isWhite5(img5.pixelColor(img5.width() / 2, img5.height() - 2)) && isWhite5(img5.pixelColor(img5.width() / 2, int(area5.bottom()) + 6))
                                 && isWhite5(img5.pixelColor(1, midY)) && isWhite5(img5.pixelColor(img5.width() - 2, midY)) && isWhite5(img5.pixelColor(3, 3)) && isWhite5(img5.pixelColor(img5.width() - 4, 3))
                                 && isWhite5(img5.pixelColor(int(area5.left()) - 6, midY)) && isWhite5(img5.pixelColor(int(area5.right()) + 6, midY)) && isWhite5(img5.pixelColor(3, img5.height() - 4))
                                 && isWhite5(img5.pixelColor(img5.width() - 4, img5.height() - 4));
            check(saved5 && ok5 && !img5.isNull() && extentOk && blankOk,
                  QStringLiteral("pdf print: with the A5-area option the picture only covers the A5 area at the top-centre of the A4 sheet (flush with the top edge); the rest of the sheet stays white (%1; %2 × %3 mm)").arg(err5).arg(area5.width() / (img5.width() / 210.0), 0, 'f', 1).arg(area5.height() / (img5.width() / 210.0), 0, 'f', 1));
            if (!screenshotPath.isEmpty() && !img5.isNull()) {
                const QFileInfo si(screenshotPath);
                const QString dir = si.dir().absolutePath();
                if (QDir().mkpath(dir)) img5.save(QDir(dir).filePath(QStringLiteral("print-pdf-a5-area.png")));
            }
            for (const QString &d : {a5Dir, a5PngDir}) QDir(d).removeRecursively();
        }
        QString perr;
        const auto badDirPrinter = pdfPrinter(QStringLiteral("pdf-print-bad-dir.pdf"));
        check(!printPdfImagesTo(badDirPrinter.get(), QDir(tempDir).filePath(QStringLiteral("no-such-render-dir")), {1}, &perr) && perr.contains(QStringLiteral("page pictures are missing")),
              QStringLiteral("pdf print: printing without rendered page pictures is refused (%1)").arg(perr));
        perr.clear();
        const auto missingPicPrinter = pdfPrinter(QStringLiteral("pdf-print-missing-picture.pdf"));
        check(!printPdfImagesTo(missingPicPrinter.get(), renderDir, {2}, &perr) && perr.contains(QStringLiteral("the picture of page 2 is missing")),
              QStringLiteral("pdf print: an unrendered page is reported by page number (%1)").arg(perr));
        perr.clear();
        const auto noPagesPrinter = pdfPrinter(QStringLiteral("pdf-print-no-pages.pdf"));
        check(!printPdfImagesTo(noPagesPrinter.get(), renderDir, {}, &perr) && perr.contains(QStringLiteral("no pages selected")) && !printPdfImagesTo(nullptr, renderDir, {1}, &perr),
              QStringLiteral("pdf print: no printer or no pages is refused"));

        // the print assistant works for a PDF, not just a book: same page maths, the PDF's own title
        PrintAssistantDialog pdfDialog(infoPages, infoTitle, this);
        check(pdfDialog.pageCount() == 4 && pdfDialog.windowTitle() == QStringLiteral("Print - sample-preview") && pdfDialog.selectedPages() == QVector<int>({1, 2, 3, 4}),
              QStringLiteral("pdf print: the print assistant plans a PDF by page count and title only"));
        check(!pdfDialog.fillSheetAvailable() && !pdfDialog.fillSheet(), QStringLiteral("pdf print: fill-the-sheet stays hidden until the dialog is told it plans a PDF"));
        pdfDialog.setFillSheetAvailable(true);
        pdfDialog.setFillSheet(true);
        check(pdfDialog.fillSheetAvailable() && pdfDialog.fillSheet() && pdfDialog.printerInfoText().contains(QStringLiteral("each page fills the sheet")),
              QStringLiteral("pdf print: fill the sheet (crop the edges) can be chosen for a PDF and is named in the printer line (%1)").arg(pdfDialog.printerInfoText()));
        pdfDialog.setFillSheet(false);
        check(!pdfDialog.fillSheet() && pdfDialog.printerInfoText().contains(QStringLiteral("each page is scaled to fit the paper")),
              QStringLiteral("pdf print: with fill off each PDF page is scaled to fit the paper (%1)").arg(pdfDialog.printerInfoText()));
        pdfDialog.setA5Area(true);
        check(pdfDialog.a5Area() && pdfDialog.printerInfoText().contains(QStringLiteral("paper: the printer's own")) && pdfDialog.printerInfoText().contains(QStringLiteral("each page fits an A5 area at the top of the sheet")),
              QStringLiteral("pdf print: the A5-area option names the printer's own paper and an A5 area at the top of the sheet (%1)").arg(pdfDialog.printerInfoText()));
        pdfDialog.setFillSheet(true);
        check(pdfDialog.printerInfoText().contains(QStringLiteral("each page fills an A5 area at the top of the sheet (edges cropped)")),
              QStringLiteral("pdf print: with fill on too the printer line says each page fills the A5 area (edges cropped) (%1)").arg(pdfDialog.printerInfoText()));
        pdfDialog.setFillSheet(false);
        pdfDialog.setA5Area(false);
        check(!pdfDialog.a5Area() && pdfDialog.printerInfoText().contains(QStringLiteral("each page is scaled to fit the paper")) && !pdfDialog.printerInfoText().contains(QStringLiteral("A5 area")),
              QStringLiteral("pdf print: unticking the A5 area returns to scaling each PDF page to the paper (%1)").arg(pdfDialog.printerInfoText()));
        pdfDialog.setPictureZoom(true);
        check(!pdfDialog.pictureZoom() || !pdfDialog.printerInfoText().contains(QStringLiteral("zoomed by 5%")),
              QStringLiteral("pdf print: the 5% picture zoom is a book option and never named for a PDF (%1)").arg(pdfDialog.printerInfoText()));
        pdfDialog.setSideMode(PrintSideMode::ManualDuplexLong);
        pdfDialog.setAllPages(false);
        pdfDialog.setPagesText(QStringLiteral("2-4"));
        const DuplexSplit pdfSplit = splitForDuplex(pdfDialog.selectedPages());
        check(pdfDialog.selectionValid() && pdfDialog.selectedPages() == QVector<int>({2, 3, 4}) && pdfDialog.sheetRowCount() == 2 && pdfDialog.sheetCellText(0, 1) == QStringLiteral("Page 2")
                  && pdfDialog.sheetCellText(0, 2) == QStringLiteral("Page 3") && pdfDialog.sheetCellText(1, 1) == QStringLiteral("Page 4") && pdfDialog.sheetCellText(1, 2).contains(QStringLiteral("blank"))
                  && pdfSplit.front == QVector<int>({2, 4}) && pdfSplit.back == QVector<int>({3}),
              QStringLiteral("pdf print: the print assistant plans PDF pages 2-4 in manual duplex — 2 sheets, fronts 2 and 4, back 3, last back blank"));
        pdfDialog.setAllPages(true);
        pdfDialog.setParity(PageParity::Odd);
        check(pdfDialog.selectedPages() == QVector<int>({1, 3}), QStringLiteral("pdf print: odd pages only of the PDF leaves pages 1 and 3"));
        pdfDialog.setAllPages(false);
        pdfDialog.setPagesText(QStringLiteral("1-9"));
        pdfDialog.setParity(PageParity::All);
        check(!pdfDialog.selectionValid() && pdfDialog.statusText().contains(QStringLiteral("outside this book (1-4)")),
              QStringLiteral("pdf print: a page beyond the PDF's 4 pages is refused by the assistant"));
        if (m_smokeTabs && !screenshotPath.isEmpty()) { // screenshot of the assistant in PDF mode for visual review
            pdfDialog.setFillSheetAvailable(true);
            pdfDialog.setFillSheet(true);
            pdfDialog.setA5Area(true);
            pdfDialog.setSideMode(PrintSideMode::SingleSide);
            pdfDialog.setAllPages(true);
            pdfDialog.setParity(PageParity::All);
            pdfDialog.setAttribute(Qt::WA_DontShowOnScreen, true);
            pdfDialog.resize(880, 780);
            pdfDialog.show();
            QApplication::processEvents();
            const QFileInfo si(screenshotPath);
            pdfDialog.grab().save(si.dir().filePath(si.completeBaseName() + QStringLiteral("-print-assistant-pdf.png")));
            pdfDialog.hide();
        }

        // background rendering (the path used by Print PDF…): busy state like an open, the reply
        // arrives through the event loop and the window is unlocked again
        const QString asyncDir = QDir(tempDir).filePath(QStringLiteral("pdf-print-async"));
        QDir(asyncDir).removeRecursively();
        bool renderSettled = false;
        int renderCount = 0;
        QString renderError = QStringLiteral("unset");
        const QMetaObject::Connection renderConn = connect(this, &MainWindow::pdfRenderSettled, this, [&](bool ok, const QString &e) {
            renderSettled = ok;
            renderError = e;
            ++renderCount;
        });
        const bool renderStarted = beginRenderPdfPages(pdfSource, {4}, asyncDir);
        check(renderStarted && m_opening && m_host.rpc().isBusy() && !m_printPdfAct->isEnabled() && !m_openAct->isEnabled() && !m_importPdfAct->isEnabled() && !centralWidget()->isEnabled()
                  && QApplication::overrideCursor() != nullptr,
              QStringLiteral("pdf print: beginRenderPdfPages() returns while the host renders, controls locked and a wait cursor is shown"));
        check(m_bookPath == bookBefore && previewPageCount() == bookPagesBefore && !QFileInfo::exists(QDir(asyncDir).filePath(QStringLiteral("page-0004.png"))),
              QStringLiteral("pdf print: the window keeps listening to the event loop while the page is rendered; the open book is untouched"));
        if (renderStarted && m_opening) {
            QEventLoop waitRender;
            const QMetaObject::Connection quitRender = connect(this, &MainWindow::pdfRenderSettled, &waitRender, [&waitRender](bool, const QString &) { waitRender.quit(); });
            waitRender.exec();
            disconnect(quitRender);
        }
        disconnect(renderConn);
        check(renderStarted && renderSettled && renderError.isEmpty() && renderCount == 1 && !m_opening && !m_host.rpc().isBusy() && QApplication::overrideCursor() == nullptr && centralWidget()->isEnabled()
                  && m_openAct->isEnabled() && m_importPdfAct->isEnabled() && m_printPdfAct->isEnabled() && pdfRenderSucceeded() && pdfRenderError().isEmpty(),
              QStringLiteral("pdf print: the reply settles the rendering once and unlocks the window (%1)").arg(renderError));
        check(QFileInfo::exists(QDir(asyncDir).filePath(QStringLiteral("page-0004.png"))) && !QFileInfo::exists(QDir(asyncDir).filePath(QStringLiteral("page-0001.png"))) && m_bookPath == bookBefore
                  && previewPageCount() == bookPagesBefore && m_report.value(QStringLiteral("total_words")).toInt() == bookWordsBefore && m_report.value(QStringLiteral("spine_count")).toInt() == 3,
              QStringLiteral("pdf print: only the chosen page is rendered and the open book stays exactly as it was"));
        // a failed background rendering settles too, reports the host's message and writes no pictures
        renderSettled = true;
        renderError.clear();
        renderCount = 0;
        const QMetaObject::Connection renderFailConn = connect(this, &MainWindow::pdfRenderSettled, this, [&](bool ok, const QString &e) {
            renderSettled = ok;
            renderError = e;
            ++renderCount;
        });
        const QString junkDir = QDir(tempDir).filePath(QStringLiteral("pdf-print-async-junk"));
        QDir(junkDir).removeRecursively();
        const bool junkStarted = beginRenderPdfPages(junkPdf, {1}, junkDir);
        check(junkStarted && m_opening && m_host.rpc().isBusy() && !m_printPdfAct->isEnabled(), QStringLiteral("pdf print: the host rejects a bad PDF while the window shows the busy state"));
        if (junkStarted && m_opening) {
            QEventLoop waitJunk;
            const QMetaObject::Connection quitJunk = connect(this, &MainWindow::pdfRenderSettled, &waitJunk, [&waitJunk](bool, const QString &) { waitJunk.quit(); });
            waitJunk.exec();
            disconnect(quitJunk);
        }
        disconnect(renderFailConn);
        check(junkStarted && !renderSettled && renderCount == 1 && renderError.contains(QStringLiteral("Not a PDF")) && !pdfRenderSucceeded() && pdfRenderError() == renderError && !m_opening && !m_host.rpc().isBusy()
                  && QApplication::overrideCursor() == nullptr && centralWidget()->isEnabled() && m_printPdfAct->isEnabled() && !QFileInfo::exists(QDir(junkDir).filePath(QStringLiteral("page-0001.png"))),
              QStringLiteral("pdf print: a failed rendering reports why, unlocks the window and writes no pictures (%1)").arg(renderError));

        // printing pages never converts anything: the PDF is byte-for-byte the same, no EPUB appears, the open book stays
        check(fileBytes(pdfSource) == pdfBefore && m_bookPath == bookBefore && previewPageCount() == bookPagesBefore
                  && QDir(tempDir).entryList({QStringLiteral("*.epub")}, QDir::Files, QDir::Name) == epubsBefore,
              QStringLiteral("pdf print: printing leaves the PDF as it was, switches no book and creates no EPUB"));
        QDir(renderDir).removeRecursively();
        QDir(asyncDir).removeRecursively();
        QDir(junkDir).removeRecursively();
    }

    const bool ok = failures.isEmpty();
    const QString line = ok ? QStringLiteral("SMOKE_OK %1 checks").arg(passed)
                            : QStringLiteral("SMOKE_FAIL %1 passed, %2 failed: %3").arg(passed).arg(failures.size()).arg(failures.join(QStringLiteral("; ")));
    QTextStream(stdout) << line << "\n";
    if (!m_smoke) log(line);
    return ok;
}
