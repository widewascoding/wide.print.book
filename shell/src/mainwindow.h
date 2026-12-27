#pragma once

#include "bookpages.h"
#include "hostprocess.h"
#include "printassistant.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QMainWindow>
#include <QPair>
#include <QStringList>
#include <QVector>

#include <functional>

/// Result of a print job run by the print assistant (see MainWindow::runPrintJob).
enum class PrintOutcome { Done, Cancelled, Failed };

class QAction;
class QCheckBox;
class QCloseEvent;
class QJsonArray;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPixmap;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QTabWidget;
class QTableWidget;
class QTimer;
class QToolButton;

/// Main window of the wide.print.book shell. All heavy work (EPUB parsing, spelling,
/// reformatting, print HTML/PDF) is done by the Rust host (`wide.print.book.cli serve`) over JSON-RPC.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    void setHostPath(const QString &path) { m_hostPath = path; }
    void setSmokeMode(bool smoke) { m_smoke = smoke; }
    void setSmokeTabs(bool on) { m_smokeTabs = on; }
    void setThemeDark(bool dark);

    /// Open an EPUB, start the host if needed, fill every panel. Blocks (running a nested event
    /// loop, so the window keeps painting) until the book is loaded; interactive paths use the
    /// non-blocking openBookAsync() instead.
    bool openBook(const QString &path, QString *error = nullptr);

    /// Headless `--smoke` check: drives the UI programmatically, writes a screenshot,
    /// prints SMOKE_OK / SMOKE_FAIL and returns true on success.
    bool runSmoke(const QString &screenshotPath);

    // Programmatic entry points (also used by the smoke test and toolbar buttons).
    bool reformatTo(const QString &output, QString *error = nullptr);
    bool buildPrintHtmlTo(const QString &outputDir, QString *error = nullptr);
    QJsonObject exportPdfTo(const QString &output);

    // Preview tab / built-in printing.
    /// Resolve the layout controls through the Rust host (`layout.resolve`) and re-paginate.
    bool syncPages();
    /// Export the current pagination to a PDF with Qt's built-in print engine (no browser needed).
    bool savePdfTo(const QString &output, QString *error = nullptr);
    int previewPageCount() const { return m_pages.pageCount(); }
    int previewPage() const;
    bool setPreviewPage(int page);
    PrintSettings printSettings() const;
    QString previewHeaderText() const { return m_pages.headerText(); }
    QString previewSizeLabel() const { return m_pages.sizeLabel(); }
    QPixmap previewPixmap() const;
    QSize previewPaperPixels() const;
    int previewImageCount() const { return m_pages.imageCount(); }

    // Layout presets and remembered settings.
    static QStringList layoutPresetKeys();
    bool applyLayoutPreset(const QString &key);
    QString currentLayoutPreset() const { return m_presetKey; }
    void saveSettings();
    void loadSettings();

    // Preview navigation, find-in-book and view modes.
    QVector<ChapterStart> chapterStarts() const { return m_pages.chapterStarts(); }
    bool jumpToChapter(int index);
    int findInBook(const QString &query);
    int findHitCount() const { return m_hits.size(); }
    int findHitIndex() const { return m_hitIndex; }
    bool findNext();
    bool findPrev();
    QString viewMode() const { return m_viewModeKey; }
    bool setViewMode(const QString &mode);

    // Spell-check quick fix (saves a corrected copy, never the open book).
    bool addSpellFix(const QString &from, const QString &to);
    int pendingFixCount() const { return m_fixes.size(); }
    void clearSpellFixes();
    bool saveCorrectedCopyTo(const QString &output, QString *error = nullptr);

    // Metadata editor and table-of-contents rebuild (both save a copy).
    bool saveMetadataCopyTo(const QString &output, QString *error = nullptr);
    bool rebuildTocTo(const QString &output, int maxLevel = 3, QString *error = nullptr);

    // PDF import: convert a PDF into a new EPUB copy (never over the PDF or the open book).
    // `importPdf` is the blocking form; the "Convert PDF to EPUB…" action uses the async path
    // that converts in the background and then opens the copy in the reader. Nothing converts
    // unless the reader asks for it.
    bool importPdf(const QString &input, const QString &output, QString *error = nullptr);

    // Direct PDF printing: the PDF is printed as it is — the host reports its pages and renders
    // the chosen ones to PNG pictures which go straight to the printer. No EPUB is created and
    // the PDF file is only read.
    bool pdfPageInfo(const QString &input, int *pages, QString *title = nullptr, QString *error = nullptr);
    bool renderPdfPages(const QString &input, const QVector<int> &pages, const QString &outDir, QJsonObject *result = nullptr, QString *error = nullptr);
    /// Background page rendering (busy state like an open); emits pdfRenderSettled when done.
    bool beginRenderPdfPages(const QString &input, const QVector<int> &pages, const QString &outDir);
    bool pdfRenderSucceeded() const { return m_pdfRenderOk; }
    QString pdfRenderError() const { return m_pdfRenderError; }
    /// Print rendered page pictures (`renderDir/page-NNNN.png`, 1-based `pages`) on `printer`,
    /// each scaled to fit the paper and centred — or, with `fillSheet`, scaled to cover the whole
    /// sheet with the edges past the paper cropped (borderless printing). With `a5Area` the
    /// pictures only use an A5 area at the top-centre of the sheet (see a5AreaOnPaper) and `fillSheet`
    /// then fills that area. Returns false and fills `error` when a picture is missing.
    static bool printPdfImagesTo(QPrinter *printer, const QString &renderDir, const QVector<int> &pages, QString *error = nullptr, bool fillSheet = false, bool a5Area = false);

    // Recently opened books (most recent first, at most 8).
    QStringList recentBooks() const { return m_recent; }

    // Print assistant: the page selection and side mode are remembered in QSettings
    // (group "print") and reused the next time Print… is chosen.
    PrintSideMode printSideMode() const { return m_printSide; }
    bool printAllPages() const { return m_printAll; }
    QString printPagesText() const { return m_printPages; }
    PageParity printParity() const { return m_printParity; }
    QString printExcludedText() const { return m_printExclude; }
    /// PDF printing: fill the whole sheet (crop the page edges) instead of fitting and centring.
    bool printPdfFillSheet() const { return m_printPdfFill; }
    /// Books and PDFs: print only in an A5 area at the top-centre of the sheet (cut it out) on the
    /// printer's own paper — borderless A5 on a printer that only prints borderless on A4.
    bool printA5Area() const { return m_printA5Area; }
    /// Books only: print picture-only pages (comics, scans) 5% larger, trimming the outer edges.
    /// A print-time option of the assistant; the preview and Save PDF… are never zoomed.
    bool printPictureZoom() const { return m_printPictureZoom; }
    void setPrintDefaults(PrintSideMode mode, bool allPages, const QString &pages, PageParity parity, const QString &excluded, bool pdfFill = false, bool a5Area = false, bool pictureZoom = false);

signals:
    /// Emitted when an open started by openBook()/openBookAsync() has finished (ok or failed).
    void openSettled(bool ok, const QString &error);
    /// Emitted when the background PDF page rendering (beginRenderPdfPages) has finished.
    void pdfRenderSettled(bool ok, const QString &error);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void chooseBook();
    void chooseImportPdf();
    void choosePrintPdf();
    void runSpellcheck();
    void ignoreSelected();
    void clearIgnored();
    void exportSpellReport();
    void chooseReformat();
    void choosePrintHtml();
    void choosePdf();
    void choosePrint();
    void chooseSavePdf();
    void previewPageChanged(int value);
    void refreshPreviewNow();
    void toggleTheme(bool dark);
    void updateLayoutPreview();
    void chapterChosen(int index);
    void findTextChanged(const QString &text);
    void chooseSaveCorrectedCopy();
    void chooseSaveMetadataCopy();
    void chooseRebuildToc();

private:
    QWidget *buildLeftPanel();
    QWidget *buildOverviewTab();
    QWidget *buildPreviewTab();
    QWidget *buildSpellTab();
    QWidget *buildValidateTab();
    QWidget *buildLayoutTab();
    QJsonObject layoutParams() const;
    QJsonObject settingsValues() const;
    void applySettingsValues(const QJsonObject &v);
    bool loadBookSettings(const QString &path);
    void markPresetCustom();
    void schedulePreviewRefresh();
    void renderPreviewPage();
    void renderScrollPages(qreal px, qreal dpr, const QColor &paper);
    void updatePageButtons();
    void updateFindLabel();
    void fillChapterCombo();
    void syncChapterComboToPage();
    void fillMetaForm();
    void fillRecentList();
    void addRecentBook(const QString &path);
    void updateFixLabel(const QString &message = QString());
    bool ensureHost(QString *error);
    // Non-blocking book open: book.open -> fill panels -> book.content -> paginate, all delivered
    // from the event loop. The window shows a busy state between beginOpen() and finishOpen().
    bool beginOpen(const QString &path);
    void openBookAsync(const QString &path);
    void onBookOpened(const QString &absPath, const RpcReply &reply);
    void onBookContent(const QString &absPath, const RpcReply &reply);
    void finishOpen(bool ok, const QString &error);
    // PDF import (background): validate paths -> pdf.import -> open the EPUB copy.
    bool importPathsOk(const QString &input, const QString &output, QString *error) const;
    bool beginImportPdf(const QString &input, const QString &output);
    void importPdfAsync(const QString &input, const QString &output);
    void onPdfImported(const QString &input, const QString &output, const RpcReply &reply);
    void logImportSummary(const QString &input, const QString &output, const QJsonObject &summary);
    // Direct PDF printing: dropping a PDF asks what to do (never converts on its own).
    enum class PdfAction { None, Print, Convert };
    PdfAction askPdfAction(const QString &path);
    void startPrintPdf(const QString &input);
    bool beginPdfRender(const QString &input, const QVector<int> &pages, const QString &outDir, const std::function<void(const RpcReply &)> &done);
    void finishPrintPdf(const QString &input, int pageCount, const QVector<int> &pages, const QString &printerName, PrintSideMode mode, bool fillSheet, bool a5Area,
                        const QPageLayout &pageLayout, const QString &outDir, const RpcReply &reply);
    /// Clear the busy state set by beginOpen()/beginImportPdf()/beginPdfRender() (no signal).
    void clearBusy();
    void log(const QString &line);
    void setBookLoaded(bool loaded);
    void fillReport(const QJsonObject &report);
    void fillValidation(const QJsonObject &validation);
    void fillWarnings(const QJsonArray &warnings);
    void fillSpellTable(const QJsonObject &spellResult);
    bool spellTableHas(const QString &word) const;
    bool selectSpellWord(const QString &word);
    QString currentSizeTag() const;
    static void setLabelState(QLabel *label, const QString &state);
    static QString bookSettingsKey(const QString &path);
    /// Send pages (1-based) to a printer with the chosen single / auto-duplex / manual-duplex flow.
    /// `pageLayout` is the paper chosen in the assistant's Properties… (an invalid layout = the
    /// printer's own defaults); with `a5Area` the paper is the printer's own and the page only
    /// takes an A5 area at the top-centre of the sheet.
    PrintOutcome runPrintJob(const QString &printerName, const QVector<int> &pages, PrintSideMode mode, const QPageLayout &pageLayout, bool a5Area, bool pictureZoom, QString *error);
    /// The shared job runner: `printPages` prints one pass of 1-based pages on a prepared printer.
    PrintOutcome runPrintJobEx(const QString &docName, int pageCount, const QString &printerName, const QVector<int> &pages, PrintSideMode mode, const QPageLayout &pageLayout, bool a5Area,
                               const std::function<bool(QPrinter *, const QVector<int> &, QString *)> &printPages, QString *error);
    PrintOutcome runPdfPrintJob(const QString &input, int pageCount, const QString &printerName, const QVector<int> &pages, PrintSideMode mode, const QString &renderDir, bool fillSheet, bool a5Area,
                                const QPageLayout &pageLayout, QString *error);
    static QVector<int> zeroBased(const QVector<int> &pages);

    HostProcess m_host;
    QString m_hostPath;
    QString m_bookPath;
    QStringList m_ignore; // words the reader chose to ignore (kept in QSettings)
    QJsonObject m_report;
    QJsonObject m_lastValidation;
    bool m_smoke = false;
    bool m_smokeTabs = false;
    bool m_opening = false; // an open is in flight (UI shows a busy state)
    bool m_paging = false;  // BookPages::setSpec is running and pumping events
    bool m_openOk = false;
    QString m_openError;
    QElapsedTimer m_openTimer;
    bool m_pdfRenderOk = false; // result of the last background PDF page rendering
    QString m_pdfRenderError;

    // Left panel
    QLabel *m_titleLabel = nullptr;
    QLabel *m_authorLabel = nullptr;
    QLabel *m_pathLabel = nullptr;
    QToolButton *m_detailsToggle = nullptr; // "Book details" in the left panel: shows/hides the details + warnings
    QWidget *m_detailsBox = nullptr;
    QLabel *m_vLang = nullptr;
    QLabel *m_vVersion = nullptr;
    QLabel *m_vSize = nullptr;
    QLabel *m_vSpine = nullptr;
    QLabel *m_vWords = nullptr;
    QLabel *m_vImages = nullptr;
    QLabel *m_vToc = nullptr;
    QLabel *m_vMime = nullptr;
    QListWidget *m_warnList = nullptr;
    QListWidget *m_recentList = nullptr;
    QStringList m_recent;

    // Print assistant (remembered between sessions in QSettings under "print/")
    PrintSideMode m_printSide = PrintSideMode::SingleSide;
    bool m_printAll = true;
    QString m_printPages;
    QString m_printExclude;
    PageParity m_printParity = PageParity::All;
    bool m_printPdfFill = false; // PDF print: fill the sheet (crop) instead of fit-and-centre
    bool m_printA5Area = false;  // books and PDFs: print only in an A5 area at the top-centre of the sheet
    bool m_printPictureZoom = false; // books: print picture-only pages 5% larger (edges trimmed)

    // Preview tab (paged book view + print settings)
    BookPages m_pages;
    PageSpec m_resolvedSpec;
    QTimer *m_refreshTimer = nullptr;
    QWidget *m_previewPage = nullptr;
    QScrollArea *m_previewScroll = nullptr;
    QLabel *m_pageLabel = nullptr;
    QPushButton *m_prevBtn = nullptr;
    QPushButton *m_nextBtn = nullptr;
    QSpinBox *m_pageSpin = nullptr;
    QLabel *m_pageOfLabel = nullptr;
    QLabel *m_pageInfo = nullptr;
    QComboBox *m_zoomCombo = nullptr;
    QComboBox *m_viewCombo = nullptr;
    QComboBox *m_chapterCombo = nullptr;
    QLineEdit *m_findEdit = nullptr;
    QLabel *m_findLabel = nullptr;
    QPushButton *m_findPrevBtn = nullptr;
    QPushButton *m_findNextBtn = nullptr;
    QComboBox *m_headerMode = nullptr;
    QLineEdit *m_headerCustom = nullptr;
    QComboBox *m_pageNumbers = nullptr;
    QSpinBox *m_firstPageNo = nullptr;
    QCheckBox *m_indentCheck = nullptr;
    QPushButton *m_printBtn = nullptr;
    QPushButton *m_savePdfBtn = nullptr;
    QString m_viewModeKey = QStringLiteral("single"); // single | spread | scroll
    QVector<SearchHit> m_hits;
    int m_hitIndex = -1;
    QString m_findQuery;
    qreal m_scrollPagePitch = 0.0; // scroll view: logical px from one sheet's top to the next
    qreal m_scrollTopPad = 0.0;

    // Tabs
    QTabWidget *m_tabs = nullptr;
    QPlainTextEdit *m_overview = nullptr;
    QTableWidget *m_spellTable = nullptr;
    QLabel *m_spellSummary = nullptr;
    QPushButton *m_spellRunBtn = nullptr;
    QPushButton *m_spellIgnoreBtn = nullptr;
    QPushButton *m_spellClearBtn = nullptr;
    QPushButton *m_spellExportBtn = nullptr;
    QLineEdit *m_fixWord = nullptr;
    QLineEdit *m_fixWith = nullptr;
    QPushButton *m_fixAddBtn = nullptr;
    QPushButton *m_fixClearBtn = nullptr;
    QPushButton *m_spellSaveCopyBtn = nullptr;
    QLabel *m_fixLabel = nullptr;
    QVector<QPair<QString, QString>> m_fixes;
    QStringList m_correctedWords; // words already corrected in a saved copy of the open book
    QTableWidget *m_valTable = nullptr;
    QLabel *m_valSummary = nullptr;

    // Overview tab: metadata editor + TOC rebuild
    QLineEdit *m_metaTitle = nullptr;
    QLineEdit *m_metaCreator = nullptr;
    QLineEdit *m_metaLanguage = nullptr;
    QLineEdit *m_metaPublisher = nullptr;
    QLineEdit *m_metaDescription = nullptr;
    QLineEdit *m_metaRights = nullptr;
    QPushButton *m_metaSaveBtn = nullptr;
    QSpinBox *m_tocLevel = nullptr;
    QPushButton *m_tocRebuildBtn = nullptr;

    // Layout tab
    QComboBox *m_presetCombo = nullptr;
    QComboBox *m_sizeCombo = nullptr;
    QDoubleSpinBox *m_customW = nullptr;
    QDoubleSpinBox *m_customH = nullptr;
    QDoubleSpinBox *m_inside = nullptr;
    QDoubleSpinBox *m_outside = nullptr;
    QDoubleSpinBox *m_top = nullptr;
    QDoubleSpinBox *m_bottom = nullptr;
    QDoubleSpinBox *m_bleed = nullptr;
    QDoubleSpinBox *m_fontSize = nullptr;
    QDoubleSpinBox *m_lineHeight = nullptr;
    QComboBox *m_alignCombo = nullptr;
    QComboBox *m_fontCombo = nullptr;
    QLineEdit *m_chapters = nullptr;
    QLabel *m_layoutPreview = nullptr;
    QLabel *m_layoutResult = nullptr;
    QPushButton *m_reformatBtn = nullptr;
    QPushButton *m_htmlBtn = nullptr;
    QPushButton *m_pdfBtn = nullptr;
    QString m_presetKey = QStringLiteral("a5-paperback");
    bool m_presetGuard = false;

    // Activity log (stays hidden until the "Activity" button in the toolbar is switched on)
    QWidget *m_logPane = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QAction *m_activityAct = nullptr;

    QAction *m_openAct = nullptr;
    QAction *m_importPdfAct = nullptr;
    QAction *m_printPdfAct = nullptr;
    QAction *m_spellAct = nullptr;
    QAction *m_themeAct = nullptr;
    QAction *m_printAct = nullptr;
    QAction *m_savePdfAct = nullptr;
    QAction *m_findAct = nullptr;
    QVector<QAction *> m_tabActs;
};
