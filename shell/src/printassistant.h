#pragma once

#include <QDialog>
#include <QImage>
#include <QPageLayout>
#include <QPrinter>
#include <QString>
#include <QStringList>
#include <QVector>

#include "printplan.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPrinterInfo;
class QPushButton;
class QRadioButton;
class QTableWidget;

/// How the paper is turned over. SingleSide puts every printed page on its own sheet;
/// AutoDuplex lets the printer put the back side on by itself; the two Manual modes print the
/// fronts first, ask you to flip the printed stack, then print the backs.
enum class PrintSideMode { SingleSide, AutoDuplex, ManualDuplexLong, ManualDuplexShort };

QString sideModeKey(PrintSideMode mode);
PrintSideMode sideModeFromKey(const QString &key, bool *ok = nullptr);
QString sideModeLabel(PrintSideMode mode);
QString sideModeHelp(PrintSideMode mode);
bool sideModeIsManual(PrintSideMode mode);
/// The duplex mode requested from the printer for a side mode. Automatic double-sided printing
/// asks for long-edge duplex; single-sided and the manual modes ask for no printer duplex because
/// the two separate passes do the pairing. Drivers that cannot honour duplex print single-sided.
QPrinter::DuplexMode printerDuplexForMode(PrintSideMode mode);
/// Configure the printer for the mode (see printerDuplexForMode).
void applySideMode(QPrinter *printer, PrintSideMode mode);
/// Prepare a printer for a job: the paper chosen in the assistant's Properties… (when `layout` is
/// valid; an empty layout leaves the printer's own paper alone) and the side mode. Size and
/// orientation are applied separately, so a driver that refuses the margins still gets the new paper.
void applyPageLayoutAndSide(QPrinter *printer, const QPageLayout &layout, PrintSideMode mode);
/// The paper a job applies: the layout chosen in Properties…, or the printer's own paper when
/// nothing was chosen — and always the printer's own paper when only an A5 area of the sheet is
/// printed (`a5Area`), because then the sheet must stay the bigger paper (e.g. A4 borderless).
QPageLayout jobPageLayout(const QPageLayout &chosen, bool a5Area);

/// Modal prompt shown between the front pass and the back pass of a manual duplex job; returns
/// false when the reader cancels. `printed` / `upNext` describe the two passes ("pages 1, 3, 5").
bool promptForFlip(QWidget *parent, PrintSideMode mode, const QString &printed, const QString &upNext, const QString &printerName);

/// The built-in print test sheet: side A (front) and side B (back) with an arrow marking the
/// top edge, corner tags on both sides and plain-language instructions for checking the
/// duplex setting and the flip direction. It is drawn in a 600 × 848 unit coordinate system
/// and is independent of the open book.
namespace PrintTest {
constexpr int Front = 0;
constexpr int Back = 1;
QImage renderSide(int side, const QSize &size);
void paintSide(QPainter &p, int side);
/// Print the listed sides (Front / Back) as full sheets in one job.
bool printSides(QPrinter *printer, const QVector<int> &sides, QString *error);
}

/// Dialog behind "Print…": pick a printer, single-sided or assisted double-sided printing
/// (automatic or manual with a flip prompt), all / specific pages, odd / even pages only and
/// pages to leave out. A sheet table shows how pages pair up on the paper, and "Test print"
/// sends the built-in test sheet to check the printer before committing the book.
class PrintAssistantDialog : public QDialog {
public:
    /// `pageCount` pages can be printed; `title` (book title or PDF name) is shown in the window
    /// title and used as the printer document name. The dialog knows nothing about books, so the
    /// same assistant plans the pages of an imported PDF for direct printing.
    PrintAssistantDialog(int pageCount, const QString &title, QWidget *parent = nullptr);

    // ---- page selection (1-based physical page numbers) ----
    void setSideMode(PrintSideMode mode);
    PrintSideMode sideMode() const;
    void setAllPages(bool all);
    bool allPages() const;
    void setPagesText(const QString &text);
    QString pagesText() const;
    void setParity(PageParity parity);
    PageParity parity() const;
    void setExcludedText(const QString &text);
    QString excludedText() const;

    int pageCount() const { return m_pageCount; }
    bool selectionValid() const { return m_valid; }
    QVector<int> selectedPages() const { return m_selected; } // 1-based, ascending
    DuplexSplit duplexSplit() const { return m_split; }
    /// Plain-language plan ("6 of 12 pages · double-sided (automatic): 3 sheets (2 pages each)").
    QString summaryText() const { return m_summary; }
    /// Why nothing can be printed right now, or the plan when printing is possible.
    QString statusText() const;
    int sheetRowCount() const;
    /// Sheet table: column 0 = "Sheet 1", column 1 = front page(s), column 2 = back page(s).
    QString sheetCellText(int row, int column) const;
    bool printEnabled() const;
    bool testPrintEnabled() const;
    QImage testPreview(int side, const QSize &size) const;

    QStringList printerNames() const;
    QString printerName() const;
    void setPrinterName(const QString &name);

    /// Paper size / orientation chosen in Properties…. When hasPageLayout() is false the printer's
    /// own defaults are used. The job runner applies this to the printer that really prints.
    bool hasPageLayout() const { return m_hasLayout; }
    QPageLayout pageLayout() const { return m_pageLayout; }

    /// "Fill the whole sheet (crop the page edges)" — offered for PDF printing only.
    /// Off: the whole page is fitted and centred on the sheet. On: the page is scaled to cover
    /// the sheet so nothing is left blank at the edges (for borderless printing).
    void setFillSheetAvailable(bool available);
    void setFillSheet(bool fill);
    bool fillSheet() const;
    bool fillSheetAvailable() const { return m_pdfMode; }

    /// "Print only in an A5 area of the sheet (cut it out)" — offered for books and PDFs. On: each
    /// page is printed at A5 size (148 × 210 mm) at the top-centre of the sheet, on the printer's own
    /// paper (e.g. A4 borderless, high quality); the rest of the sheet stays blank, so cutting the
    /// A5 area out gives a borderless A5 page. Off: the page is scaled to the paper as usual.
    void setA5Area(bool on);
    bool a5Area() const;

    /// "Zoom picture-only pages by 5%" — offered for books only. On: picture-only books (comics,
    /// photo books, scans with no readable text) are printed 5% larger around the centre of the
    /// page, trimming the outer edges evenly; text books are not changed. The preview and Save
    /// PDF… do not zoom — this option affects the pages printed in this job only.
    void setPictureZoom(bool on);
    bool pictureZoom() const;
    QString printerInfoText() const;

    /// One-line plan used by the dialog's summary and MainWindow's activity log.
    static QString planSummary(int pageCount, const QVector<int> &pages, PrintSideMode mode);

    /// "Print…": closes the dialog with Accepted only when the selection is valid and a printer is chosen.
    void accept() override;

private:
    void buildUi();
    void fillPrinters();
    void updateState();
    void updatePrinterInfo();
    void onProperties();
    void onTestPrint();
    void setStatus(const QString &text, bool error);
    QPrinterInfo printerInfo() const;

    QString m_title;
    int m_pageCount = 0;
    bool m_valid = false;
    bool m_updating = false;
    QVector<int> m_selected;
    DuplexSplit m_split;
    QString m_summary;
    QString m_pagesError;
    QString m_excludedError;
    QString m_lastError;
    QPageLayout m_pageLayout; // paper size / orientation chosen in Properties… (if m_hasLayout)
    bool m_hasLayout = false;
    bool m_pdfMode = false; // true when planning a PDF: shows the fill-the-sheet option

    QCheckBox *m_fillSheetCheck = nullptr;
    QCheckBox *m_a5AreaCheck = nullptr;
    QCheckBox *m_pictureZoomCheck = nullptr;
    QComboBox *m_printerCombo = nullptr;
    QComboBox *m_sideCombo = nullptr;
    QComboBox *m_parityCombo = nullptr;
    QLabel *m_printerInfo = nullptr;
    QLabel *m_sideHelp = nullptr;
    QLabel *m_status = nullptr;
    QRadioButton *m_allRadio = nullptr;
    QRadioButton *m_onlyRadio = nullptr;
    QLineEdit *m_pagesEdit = nullptr;
    QLineEdit *m_excludeEdit = nullptr;
    QTableWidget *m_sheetTable = nullptr;
    QLabel *m_testA = nullptr;
    QLabel *m_testB = nullptr;
    QLabel *m_testHint = nullptr;
    QPushButton *m_propsBtn = nullptr;
    QPushButton *m_testBtn = nullptr;
    QPushButton *m_cancelBtn = nullptr;
    QPushButton *m_printBtn = nullptr;
};
