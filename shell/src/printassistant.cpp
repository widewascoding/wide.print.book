#include "printassistant.h"
#include "theme.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QBrush>
#include <QCheckBox>
#include <QComboBox>
#include <QFontMetricsF>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPageSize>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPrintDialog>
#include <QPrinter>
#include <QPrinterInfo>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyle>
#include <QTableWidget>
#include <QTextDocument>
#include <QVBoxLayout>

#include <memory>

// ---- side modes -------------------------------------------------------------------

QString sideModeKey(PrintSideMode mode) {
    switch (mode) {
    case PrintSideMode::AutoDuplex: return QStringLiteral("auto");
    case PrintSideMode::ManualDuplexLong: return QStringLiteral("manualLong");
    case PrintSideMode::ManualDuplexShort: return QStringLiteral("manualShort");
    case PrintSideMode::SingleSide: break;
    }
    return QStringLiteral("single");
}

PrintSideMode sideModeFromKey(const QString &key, bool *ok) {
    if (ok) *ok = true;
    if (key == QLatin1String("auto")) return PrintSideMode::AutoDuplex;
    if (key == QLatin1String("manualLong")) return PrintSideMode::ManualDuplexLong;
    if (key == QLatin1String("manualShort")) return PrintSideMode::ManualDuplexShort;
    if (key == QLatin1String("single")) return PrintSideMode::SingleSide;
    if (ok) *ok = false;
    return PrintSideMode::SingleSide;
}

QString sideModeLabel(PrintSideMode mode) {
    switch (mode) {
    case PrintSideMode::AutoDuplex: return QStringLiteral("Double-sided — automatic (the printer turns the paper)");
    case PrintSideMode::ManualDuplexLong: return QStringLiteral("Double-sided — manual, flip on the long edge (like a book)");
    case PrintSideMode::ManualDuplexShort: return QStringLiteral("Double-sided — manual, flip on the short edge (like a notepad)");
    case PrintSideMode::SingleSide: break;
    }
    return QStringLiteral("Single-sided — one page per sheet");
}

QString sideModeHelp(PrintSideMode mode) {
    switch (mode) {
    case PrintSideMode::AutoDuplex:
        return QStringLiteral("The printer puts the back side on by itself. Use this if your printer supports automatic double-sided printing; "
                              "the printer driver pairs consecutive pages (1 with 2, 3 with 4, …) on one sheet.");
    case PrintSideMode::ManualDuplexLong:
        return QStringLiteral("Two passes: the front sides print first, then you take the stack out, flip it left-to-right like turning a "
                              "book page, put it back the same way and the back sides print. Use Test print if you are not sure which way that is.");
    case PrintSideMode::ManualDuplexShort:
        return QStringLiteral("Two passes: the front sides print first, then you take the stack out, flip it bottom-to-top like a notepad, "
                              "put it back the same way and the back sides print. Use Test print if you are not sure which way that is.");
    case PrintSideMode::SingleSide: break;
    }
    return QStringLiteral("Every printed page goes on its own sheet. Nothing to flip.");
}

bool sideModeIsManual(PrintSideMode mode) {
    return mode == PrintSideMode::ManualDuplexLong || mode == PrintSideMode::ManualDuplexShort;
}

QPrinter::DuplexMode printerDuplexForMode(PrintSideMode mode) {
    return mode == PrintSideMode::AutoDuplex ? QPrinter::DuplexLongSide : QPrinter::DuplexNone;
}

void applySideMode(QPrinter *printer, PrintSideMode mode) {
    if (!printer) return;
    const QPrinter::DuplexMode want = printerDuplexForMode(mode);
    if (printer->duplex() != want) printer->setDuplex(want);
}

void applyPageLayoutAndSide(QPrinter *printer, const QPageLayout &layout, PrintSideMode mode) {
    if (!printer) return;
    if (layout.isValid()) {
        // One part at a time: QPrinter::setPageLayout() stops at the first part the driver refuses
        // (often the margins, e.g. zero margins on a printer with fixed ones), which would keep
        // the old paper and orientation. The page is painted over the full paper rect, so the
        // driver's own margins never trim the job.
        printer->setPageSize(layout.pageSize());
        printer->setPageOrientation(layout.orientation());
        printer->setPageMargins(layout.margins(), layout.units());
    }
    applySideMode(printer, mode);
}

QPageLayout jobPageLayout(const QPageLayout &chosen, bool a5Area) {
    return a5Area ? QPageLayout() : chosen;
}

bool promptForFlip(QWidget *parent, PrintSideMode mode, const QString &printed, const QString &upNext, const QString &printerName) {
    const bool shortEdge = mode == PrintSideMode::ManualDuplexShort;
    const QString how = shortEdge
        ? QStringLiteral("take the stack out of the output tray, flip it bottom-to-top (like a notepad), put it back the same way")
        : QStringLiteral("take the stack out of the output tray, flip it left-to-right (like turning a book page), put it back the same way");
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(QStringLiteral("Flip the paper"));
    box.setText(QStringLiteral("The first pass of your double-sided job is printed."));
    box.setInformativeText(QStringLiteral("Printed just now to “%1”: %2.\n\nNext: %3.\n\nThen press Continue to print %4.").arg(printerName, printed, how, upNext));
    QPushButton *go = box.addButton(QStringLiteral("Continue"), QMessageBox::AcceptRole);
    QPushButton *stop = box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    box.setDefaultButton(go);
    box.setEscapeButton(stop);
    box.exec();
    return box.clickedButton() == go;
}

// ---- the print test sheet -----------------------------------------------------------

namespace {

constexpr qreal kSheetW = 600.0;
constexpr qreal kSheetH = 848.0;
const QColor kInk(0x11, 0x11, 0x11);
const QColor kSoftInk(0x50, 0x50, 0x50);

QFont sheetFont(qreal px, bool bold = false, qreal spacing = 0.0) {
    QFont f(QStringLiteral("Segoe UI"));
    f.setPixelSize(qMax(1, qRound(px)));
    f.setBold(bold);
    if (spacing > 0.0) f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    return f;
}

void drawCornerTag(QPainter &p, int side, int corner) {
    static const char *names[] = {"top left", "top right", "bottom left", "bottom right"};
    const QString text = QStringLiteral("%1 · %2").arg(side == PrintTest::Front ? QLatin1Char('A') : QLatin1Char('B')).arg(QString::fromLatin1(names[corner]));
    const QFont f = sheetFont(13, true);
    const QFontMetricsF fm(f);
    const qreal w = fm.horizontalAdvance(text) + 20.0;
    const qreal h = 24.0;
    const qreal x = (corner == 0 || corner == 2) ? 46.0 : kSheetW - 46.0 - w;
    const qreal y = (corner == 0 || corner == 1) ? 44.0 : kSheetH - 44.0 - h;
    p.save();
    p.setPen(QPen(kInk, 1.5));
    p.setBrush(Qt::white);
    p.drawRoundedRect(QRectF(x, y, w, h), 4.0, 4.0);
    p.setFont(f);
    p.setPen(kInk);
    p.drawText(QRectF(x, y, w, h), Qt::AlignCenter, text);
    p.restore();
}

void drawRichText(QPainter &p, const QRectF &rect, const QString &html) {
    QTextDocument doc;
    doc.setDocumentMargin(0);
    doc.setTextWidth(rect.width());
    doc.setDefaultStyleSheet(QStringLiteral(
        "p{color:#111111; font-family:'Segoe UI',Arial,sans-serif; font-size:15px; margin-top:0px; margin-bottom:11px;}"));
    doc.setHtml(html);
    p.save();
    p.translate(rect.topLeft());
    p.setClipRect(QRectF(0, 0, rect.width(), rect.height()));
    QAbstractTextDocumentLayout::PaintContext ctx;
    ctx.palette.setColor(QPalette::Text, kInk);
    doc.documentLayout()->draw(&p, ctx);
    p.restore();
}

} // namespace

void PrintTest::paintSide(QPainter &p, int side) {
    const bool front = side == PrintTest::Front;
    p.save();
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    // Frame
    p.setPen(QPen(kInk, 2.5));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(28.0, 28.0, kSheetW - 56.0, kSheetH - 56.0));
    // Arrow at the top edge ("this edge went in first") + caption
    p.setPen(Qt::NoPen);
    p.setBrush(kInk);
    QPolygonF head;
    head << QPointF(300.0, 46.0) << QPointF(319.0, 76.0) << QPointF(281.0, 76.0);
    p.drawPolygon(head);
    p.drawRect(QRectF(295.5, 70.0, 9.0, 14.0));
    p.setFont(sheetFont(13, true, 2.2));
    p.setPen(kInk);
    p.drawText(QRectF(150.0, 90.0, 300.0, 22.0), Qt::AlignCenter, QStringLiteral("TOP OF THE SHEET"));
    // Heading
    p.setFont(sheetFont(48, true, 1.5));
    p.setPen(kInk);
    p.drawText(QRectF(36.0, 132.0, kSheetW - 72.0, 64.0), Qt::AlignCenter,
               front ? QStringLiteral("FRONT · SIDE A") : QStringLiteral("BACK · SIDE B"));
    p.setFont(sheetFont(15));
    p.setPen(kSoftInk);
    p.drawText(QRectF(36.0, 198.0, kSheetW - 72.0, 24.0), Qt::AlignCenter,
               front ? QStringLiteral("wide.print.book print test sheet — front side")
                     : QStringLiteral("wide.print.book print test sheet — back side"));
    p.setPen(QPen(kInk, 1.5));
    p.drawLine(QPointF(58.0, 230.0), QPointF(kSheetW - 58.0, 230.0));
    // Corner tags on this side
    for (int corner = 0; corner < 4; ++corner) drawCornerTag(p, side, corner);

    const QRectF body(62.0, 250.0, kSheetW - 124.0, 516.0);
    if (front) {
        drawRichText(p, body, QStringLiteral(
            "<p style=\"font-size:19px; font-weight:600; margin-bottom:9px;\">What this sheet checks</p>"
            "<p>This is the <b>front side (A)</b>. The arrow above marks the edge of the paper that went into the printer first; "
            "the four boxed tags name the corners of this side.</p>"
            "<p><b>Automatic double-sided:</b> the printer puts side B on the back by itself. Turn the sheet like a book page — side B "
            "must read upright and its “top left” tag must sit on the back of this side's “top right” corner.</p>"
            "<p><b>Manual, long edge (book):</b> take the stack out, flip it left-to-right like turning a book page, put it back the "
            "same way and print the backs. Check the result the same way as above.</p>"
            "<p><b>Manual, short edge (notepad):</b> flip the stack bottom-to-top like a notepad instead. Then “B · top left” sits on "
            "the back of “A · bottom left”, and the top edge of this side becomes the bottom edge of side B.</p>"
            "<p>If the test sheet comes out right, the same choices will print your book correctly.</p>"));
    } else {
        drawRichText(p, body, QStringLiteral(
            "<p style=\"font-size:19px; font-weight:600; margin-bottom:9px;\">If you can read this the right way up, the flip was right</p>"
            "<p>This is the <b>back side (B)</b>. When the sheet has been turned the way the print mode says, everything on this side "
            "reads normally: left to right, upright, not mirrored.</p>"
            "<p><b>If this text is upside down:</b> the stack was flipped along the other edge. Choose the other manual flip option "
            "(long edge ↔ short edge) and print this test sheet again.</p>"
            "<p><b>Long edge (book):</b> “B · top left” is on the back of “A · top right”. Turning the sheet like a book page keeps the "
            "top edge of both sides on the same physical edge of the paper.</p>"
            "<p><b>Short edge (notepad):</b> “B · top left” is on the back of “A · bottom left”. The top edge of side A becomes the bottom "
            "edge of side B.</p>"
            "<p>Mirrored or clipped text, or a blank back side, points at the printer driver rather than the flip: check the paper size "
            "under Properties… and try a single-sided test first.</p>"));
    }
    p.restore();
}

QImage PrintTest::renderSide(int side, const QSize &size) {
    QImage img(qMax(1, size.width()), qMax(1, size.height()), QImage::Format_RGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    p.scale(img.width() / kSheetW, img.height() / kSheetH);
    paintSide(p, side);
    return img;
}

bool PrintTest::printSides(QPrinter *printer, const QVector<int> &sides, QString *error) {
    if (!printer) {
        if (error) *error = QStringLiteral("no printer");
        return false;
    }
    if (sides.isEmpty()) {
        if (error) *error = QStringLiteral("no test sheet side selected");
        return false;
    }
    // The sheet is laid out on the full paper rect below, so the painter must use the full page
    // too (otherwise it starts at the printable-area corner and clips the right and bottom edges).
    printer->setFullPage(true);
    QPainter p;
    if (!p.begin(printer)) {
        if (error) *error = QStringLiteral("could not start the print job");
        return false;
    }
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    const QRectF paper = printer->pageLayout().fullRectPixels(printer->resolution());
    if (paper.width() <= 0.0 || paper.height() <= 0.0) {
        p.end();
        if (error) *error = QStringLiteral("the printer reported an empty page");
        return false;
    }
    // Fit the whole test sheet on the paper (aspect preserved and centred), whatever the paper size.
    const qreal scale = qMin(paper.width() / kSheetW, paper.height() / kSheetH);
    const qreal offX = paper.left() + (paper.width() - kSheetW * scale) / 2.0;
    const qreal offY = paper.top() + (paper.height() - kSheetH * scale) / 2.0;
    int written = 0;
    for (int side : sides) {
        if (side != PrintTest::Front && side != PrintTest::Back) continue;
        if (written > 0 && !printer->newPage()) {
            p.end();
            if (error) *error = QStringLiteral("the printer could not start the back side");
            return false;
        }
        p.save();
        p.translate(offX, offY);
        p.scale(scale, scale);
        paintSide(p, side);
        p.restore();
        ++written;
    }
    p.end();
    if (written == 0) {
        if (error) *error = QStringLiteral("nothing was drawn on the test sheet");
        return false;
    }
    return true;
}

// ---- the dialog -----------------------------------------------------------------------

QString PrintAssistantDialog::planSummary(int pageCount, const QVector<int> &pages, PrintSideMode mode) {
    if (pages.isEmpty()) return QStringLiteral("No pages selected.");
    const int n = pages.size();
    const QString from = QStringLiteral("%1 of %2 pages").arg(n).arg(pageCount);
    if (mode == PrintSideMode::SingleSide) {
        return QStringLiteral("%1 · single-sided: %2 sheet%3 · %4").arg(from).arg(n).arg(n == 1 ? QString() : QStringLiteral("s"), formatPageList(pages));
    }
    const DuplexSplit split = splitForDuplex(pages);
    const int sheets = split.front.size();
    const QString sheetText = QStringLiteral("%1 sheet%2").arg(sheets).arg(sheets == 1 ? QString() : QStringLiteral("s"));
    const QString edge = mode == PrintSideMode::ManualDuplexShort ? QStringLiteral("short edge, like a notepad") : QStringLiteral("long edge, like a book page");
    const QString kind = mode == PrintSideMode::AutoDuplex ? QStringLiteral("double-sided automatic") : QStringLiteral("double-sided manual, %1").arg(edge);
    QString out = QStringLiteral("%1 · %2: %3 · fronts %4 · backs %5").arg(from, kind, sheetText, formatPageList(split.front), formatPageList(split.back));
    if (split.back.size() < split.front.size()) out += QStringLiteral(" (1 back side stays blank)");
    return out;
}

PrintAssistantDialog::PrintAssistantDialog(int pageCount, const QString &title, QWidget *parent)
    : QDialog(parent), m_title(title), m_pageCount(pageCount) {
    setWindowTitle(title.isEmpty() ? QStringLiteral("Print assistant") : QStringLiteral("Print - %1").arg(title));
    setSizeGripEnabled(true);
    buildUi();
    fillPrinters();
    updatePrinterInfo(); // show the default printer's line right away (fillPrinters() blocks its signals)
    updateState();
    // Open at a comfortable size, but never taller than the screen allows: on a short screen (or
    // with Windows display scaling above 100 %) the controls inside scroll while Test print /
    // Cancel / Print… stay pinned at the bottom of the dialog.
    QSize want(880, 780);
    if (const QScreen *scr = screen()) want = want.boundedTo(scr->availableGeometry().size() - QSize(48, 96));
    resize(want.expandedTo(minimumSizeHint()));
}

void PrintAssistantDialog::buildUi() {
    // The outer layout holds the scrolling body and, below it, the button row — so the buttons
    // can never be pushed off a small screen by the options above them.
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(16, 16, 16, 16);
    outer->setSpacing(12);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // the dialog is never narrower than the controls
    scroll->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget, QScrollArea > QWidget > QWidget { background: transparent; border: none; }"));
    auto *content = new QWidget;
    auto *root = new QVBoxLayout(content);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);

    // Printer + Properties…
    auto *printerRow = new QHBoxLayout;
    printerRow->addWidget(new QLabel(QStringLiteral("Printer")));
    m_printerCombo = new QComboBox;
    m_printerCombo->setMinimumWidth(280);
    m_printerCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_propsBtn = new QPushButton(QStringLiteral("Properties…"));
    m_propsBtn->setToolTip(QStringLiteral("Paper size, orientation, tray and other printer options. The page range is chosen here, not in the printer dialog."));
    printerRow->addWidget(m_printerCombo, 1);
    printerRow->addWidget(m_propsBtn);
    root->addLayout(printerRow);
    m_printerInfo = new QLabel;
    m_printerInfo->setObjectName(QStringLiteral("hint"));
    m_printerInfo->setWordWrap(true);
    root->addWidget(m_printerInfo);
    // PDF printing only: fit the whole page on the sheet, or fill it (edges cropped) for borderless printing.
    m_fillSheetCheck = new QCheckBox(QStringLiteral("Fill the whole sheet (crop the page edges)"));
    m_fillSheetCheck->setToolTip(QStringLiteral("On: each PDF page is scaled until it covers the whole sheet and anything past the paper edge is cropped — choose this for borderless printing (the printer and its paper must support it). Off: the whole page is shown, fitted and centred on the sheet."));
    m_fillSheetCheck->setVisible(false);
    root->addWidget(m_fillSheetCheck);
    // Books and PDFs: print only in an A5 area at the top-centre of the sheet (for borderless A5
    // on a printer whose borderless paper is bigger, e.g. A4): the rest of the sheet stays blank.
    m_a5AreaCheck = new QCheckBox(QStringLiteral("Print only in an A5 area of the sheet (cut it out)"));
    m_a5AreaCheck->setToolTip(QStringLiteral("On: each page is printed at A5 size (148 × 210 mm) at the top of the sheet, centred left to right, and the rest of the sheet below it stays blank. The job uses the printer's own paper (leave the printer at A4 borderless in Windows Printing preferences): a printer that prints borderless on A4 then gives you a borderless A5 page once you cut the A5 area out.\nOff: the page is scaled to the paper as usual."));
    root->addWidget(m_a5AreaCheck);
    // Books only: zoom picture-only pages (comics, photo books, scans) by 5% at print time, so the
    // pictures cover a little more of the sheet and the outer edges are trimmed evenly. Shown only
    // for books (hidden for PDFs, like the fill-sheet option above).
    m_pictureZoomCheck = new QCheckBox(QStringLiteral("Zoom picture-only pages by 5% (trims the outer edges slightly)"));
    m_pictureZoomCheck->setToolTip(QStringLiteral("For books with no readable text (comics, photo books, scans): each page is printed 5% larger around the centre of the sheet, so a little more of the sheet is filled and the outer few millimetres are trimmed evenly on all sides. Text books are not changed. Only printed pages are zoomed — the preview and Save PDF… stay as they are."));
    root->addWidget(m_pictureZoomCheck);

    // Double-sided printing
    auto *sideGroup = new QGroupBox(QStringLiteral("Double-sided printing"));
    auto *sideLay = new QVBoxLayout(sideGroup);
    sideLay->setSpacing(8);
    m_sideCombo = new QComboBox;
    for (PrintSideMode mode : {PrintSideMode::SingleSide, PrintSideMode::AutoDuplex, PrintSideMode::ManualDuplexLong, PrintSideMode::ManualDuplexShort}) {
        m_sideCombo->addItem(sideModeLabel(mode), sideModeKey(mode));
    }
    sideLay->addWidget(m_sideCombo);
    m_sideHelp = new QLabel;
    m_sideHelp->setObjectName(QStringLiteral("hint"));
    m_sideHelp->setWordWrap(true);
    sideLay->addWidget(m_sideHelp);
    root->addWidget(sideGroup);

    // Pages to print
    auto *pagesGroup = new QGroupBox(QStringLiteral("Pages to print"));
    auto *grid = new QGridLayout(pagesGroup);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);
    m_allRadio = new QRadioButton(QStringLiteral("All pages (1-%1)").arg(m_pageCount));
    m_onlyRadio = new QRadioButton(QStringLiteral("Specific pages:"));
    m_pagesEdit = new QLineEdit;
    m_pagesEdit->setPlaceholderText(QStringLiteral("e.g. 1-3, 5, 8-    (a trailing dash means “to the last page”)"));
    m_pagesEdit->setClearButtonEnabled(true);
    m_pagesEdit->setToolTip(QStringLiteral("Separate pages and ranges with commas or spaces. 1-3 is pages 1 to 3, 8- is page 8 to the end."));
    m_parityCombo = new QComboBox;
    m_parityCombo->addItem(QStringLiteral("All pages"), parityKey(PageParity::All));
    m_parityCombo->addItem(QStringLiteral("Odd pages only (1, 3, 5 …)"), parityKey(PageParity::Odd));
    m_parityCombo->addItem(QStringLiteral("Even pages only (2, 4, 6 …)"), parityKey(PageParity::Even));
    m_parityCombo->setToolTip(QStringLiteral("Counts the preview's own page numbers, counted from 1 (not the printed folio numbers): odd pages are the fronts when page 1 is a front side. Works together with the pages above."));
    auto *parityHint = new QLabel(QStringLiteral("Counts the preview's page numbers (1, 3, 5 … = fronts when page 1 is a front)."));
    parityHint->setObjectName(QStringLiteral("hint"));
    parityHint->setWordWrap(true);
    m_excludeEdit = new QLineEdit;
    m_excludeEdit->setPlaceholderText(QStringLiteral("e.g. 2, 7-9    (these pages are never printed)"));
    m_excludeEdit->setClearButtonEnabled(true);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_status->setMinimumHeight(34);
    grid->addWidget(m_allRadio, 0, 0, 1, 4);
    grid->addWidget(m_onlyRadio, 1, 0);
    grid->addWidget(m_pagesEdit, 1, 1, 1, 3);
    grid->addWidget(new QLabel(QStringLiteral("Only print:")), 2, 0);
    auto *parityRow = new QHBoxLayout;
    parityRow->setSpacing(10);
    parityRow->addWidget(m_parityCombo);
    parityRow->addWidget(parityHint, 1);
    grid->addLayout(parityRow, 2, 1, 1, 3);
    grid->addWidget(new QLabel(QStringLiteral("Exclude pages:")), 3, 0);
    grid->addWidget(m_excludeEdit, 3, 1, 1, 3);
    grid->addWidget(m_status, 4, 0, 1, 4);
    grid->setColumnStretch(1, 1);
    root->addWidget(pagesGroup);

    // Sheet pairing table | test sheet preview
    auto *bottom = new QHBoxLayout;
    bottom->setSpacing(14);
    m_sheetTable = new QTableWidget(0, 3);
    m_sheetTable->setHorizontalHeaderLabels({QStringLiteral("Sheet"), QStringLiteral("Front side"), QStringLiteral("Back side")});
    m_sheetTable->verticalHeader()->setVisible(false);
    m_sheetTable->verticalHeader()->setDefaultSectionSize(22);
    m_sheetTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_sheetTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_sheetTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_sheetTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_sheetTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_sheetTable->setFocusPolicy(Qt::NoFocus);
    m_sheetTable->setMinimumHeight(118);
    bottom->addWidget(m_sheetTable, 3);

    auto *testCol = new QVBoxLayout;
    testCol->setSpacing(6);
    auto *testTitle = new QLabel(QStringLiteral("Test sheet (sent by Test print)"));
    testTitle->setToolTip(QStringLiteral("Not sure about the printer or which way to flip? Print the test sheet first: side B tells you whether it came out right."));
    testCol->addWidget(testTitle);
    auto *thumbs = new QHBoxLayout;
    thumbs->setSpacing(8);
    static const QSize thumbSize(96, 136);
    m_testA = new QLabel;
    m_testA->setFixedSize(thumbSize + QSize(2, 2));
    m_testA->setAlignment(Qt::AlignCenter);
    m_testA->setToolTip(QStringLiteral("Side A — the front of the test sheet"));
    m_testA->setPixmap(QPixmap::fromImage(PrintTest::renderSide(PrintTest::Front, thumbSize)));
    m_testB = new QLabel;
    m_testB->setFixedSize(thumbSize + QSize(2, 2));
    m_testB->setAlignment(Qt::AlignCenter);
    m_testB->setToolTip(QStringLiteral("Side B — the back of the test sheet"));
    m_testB->setPixmap(QPixmap::fromImage(PrintTest::renderSide(PrintTest::Back, thumbSize)));
    thumbs->addWidget(m_testA);
    thumbs->addWidget(m_testB);
    thumbs->addStretch(1);
    testCol->addLayout(thumbs);
    m_testHint = new QLabel(QStringLiteral("Side A (front) and side B (back)"));
    m_testHint->setObjectName(QStringLiteral("hint"));
    m_testHint->setToolTip(QStringLiteral("Not sure about the printer or which way to flip? Print the test sheet first: side B tells you whether it came out right."));
    testCol->addWidget(m_testHint);
    testCol->addStretch(1);
    bottom->addLayout(testCol, 2);
    root->addLayout(bottom, 1);

    // Buttons
    auto *btnRow = new QHBoxLayout;
    m_testBtn = new QPushButton(QStringLiteral("Test print"));
    m_testBtn->setToolTip(QStringLiteral("Print the built-in test sheet with the printer and side mode chosen above"));
    m_cancelBtn = new QPushButton(QStringLiteral("Cancel"));
    m_printBtn = new QPushButton(QStringLiteral("Print…"));
    m_printBtn->setObjectName(QStringLiteral("primaryButton"));
    m_printBtn->setDefault(true);
    m_printBtn->setMinimumWidth(96);
    btnRow->addWidget(m_testBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(m_cancelBtn);
    btnRow->addWidget(m_printBtn);
    outer->addLayout(btnRow);

    // The dialog is never narrower than the controls need (it only ever scrolls up and down).
    scroll->setMinimumWidth(content->minimumSizeHint().width() + style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, scroll));

    // Signals
    connect(m_sideCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updating) return;
        updatePrinterInfo();
        updateState();
    });
    connect(m_printerCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updating) return;
        m_hasLayout = false; // paper settings belong to the printer they were chosen for
        updatePrinterInfo();
        updateState();
    });
    connect(m_parityCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!m_updating) updateState();
    });
    connect(m_fillSheetCheck, &QCheckBox::toggled, this, [this](bool) { updatePrinterInfo(); });
    connect(m_a5AreaCheck, &QCheckBox::toggled, this, [this](bool) { updatePrinterInfo(); });
    connect(m_pictureZoomCheck, &QCheckBox::toggled, this, [this](bool) { updatePrinterInfo(); });
    connect(m_allRadio, &QRadioButton::toggled, this, [this](bool on) {
        if (on && !m_updating) updateState();
    });
    connect(m_onlyRadio, &QRadioButton::toggled, this, [this](bool on) {
        if (on && !m_updating) updateState();
    });
    connect(m_pagesEdit, &QLineEdit::textChanged, this, [this](const QString &) {
        if (!m_updating) updateState();
    });
    connect(m_excludeEdit, &QLineEdit::textChanged, this, [this](const QString &) {
        if (!m_updating) updateState();
    });
    connect(m_propsBtn, &QPushButton::clicked, this, [this] { onProperties(); });
    connect(m_testBtn, &QPushButton::clicked, this, [this] { onTestPrint(); });
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_printBtn, &QPushButton::clicked, this, [this] { accept(); });
}

void PrintAssistantDialog::fillPrinters() {
    const QSignalBlocker block(m_printerCombo);
    m_printerCombo->clear();
    const QList<QPrinterInfo> printers = QPrinterInfo::availablePrinters();
    for (const QPrinterInfo &info : printers) {
        const QString label = info.description().isEmpty() ? info.printerName() : info.description();
        m_printerCombo->addItem(label, info.printerName());
        m_printerCombo->setItemData(m_printerCombo->count() - 1, info.printerName(), Qt::ToolTipRole);
    }
    if (printers.isEmpty()) {
        m_printerCombo->addItem(QStringLiteral("No printer installed"), QString());
        m_printerCombo->setEnabled(false);
        return;
    }
    m_printerCombo->setEnabled(true);
    const int def = m_printerCombo->findData(QPrinterInfo::defaultPrinterName());
    if (def >= 0) m_printerCombo->setCurrentIndex(def);
    else m_printerCombo->setCurrentIndex(0);
}

QString PrintAssistantDialog::printerName() const {
    return m_printerCombo ? m_printerCombo->currentData().toString() : QString();
}

QStringList PrintAssistantDialog::printerNames() const {
    QStringList names;
    if (!m_printerCombo) return names;
    for (int i = 0; i < m_printerCombo->count(); ++i) {
        const QString name = m_printerCombo->itemData(i).toString();
        if (!name.isEmpty()) names << name;
    }
    return names;
}

void PrintAssistantDialog::setPrinterName(const QString &name) {
    if (!m_printerCombo) return;
    const int idx = m_printerCombo->findData(name);
    if (idx >= 0) m_printerCombo->setCurrentIndex(idx);
}

QPrinterInfo PrintAssistantDialog::printerInfo() const {
    const QString name = printerName();
    return name.isEmpty() ? QPrinterInfo() : QPrinterInfo::printerInfo(name);
}

void PrintAssistantDialog::setStatus(const QString &text, bool error) {
    const Theme::Colors &c = Theme::colors();
    m_status->setText(text);
    m_status->setStyleSheet(error ? QStringLiteral("color:%1; font-weight:600;").arg(c.red.name())
                                  : QStringLiteral("color:%1;").arg(c.text.name()));
}

void PrintAssistantDialog::updatePrinterInfo() {
    const QPrinterInfo info = printerInfo();
    if (info.isNull()) {
        m_printerInfo->setText(QStringLiteral("No printer is installed — add one in Windows Settings, then reopen this dialog."));
        return;
    }
    QStringList parts;
    parts << (info.printerName() == QPrinterInfo::defaultPrinterName() ? QStringLiteral("Default printer") : QStringLiteral("Selected printer"));
    if (a5Area()) {
        // The sheet is the printer's own paper (the Properties… paper is not applied to the job).
        parts << QStringLiteral("paper: the printer's own (e.g. A4 borderless)");
        if (m_pdfMode && fillSheet()) parts << QStringLiteral("each page fills an A5 area at the top of the sheet (edges cropped)");
        else if (m_pdfMode) parts << QStringLiteral("each page fits an A5 area at the top of the sheet");
        else parts << QStringLiteral("the book prints at A5 size at the top of the sheet");
    } else {
        if (m_hasLayout) {
            parts << QStringLiteral("paper: %1, %2").arg(m_pageLayout.pageSize().name(),
                                                          m_pageLayout.orientation() == QPageLayout::Landscape ? QStringLiteral("landscape") : QStringLiteral("portrait"));
        }
        if (m_pdfMode) parts << (fillSheet() ? QStringLiteral("each page fills the sheet (edges cropped)") : QStringLiteral("each page is scaled to fit the paper"));
        else if (pictureZoom()) parts << QStringLiteral("the book is scaled to fit the paper, picture-only pages zoomed by 5% (outer edges trimmed)");
        else parts << QStringLiteral("the book is scaled to fit the paper");
    }
    m_printerInfo->setText(parts.join(QStringLiteral(" · ")));
}

void PrintAssistantDialog::setA5Area(bool on) {
    if (m_a5AreaCheck) m_a5AreaCheck->setChecked(on);
}

bool PrintAssistantDialog::a5Area() const {
    return m_a5AreaCheck && m_a5AreaCheck->isChecked();
}

void PrintAssistantDialog::setPictureZoom(bool on) {
    if (m_pictureZoomCheck) m_pictureZoomCheck->setChecked(on);
}

bool PrintAssistantDialog::pictureZoom() const {
    return m_pictureZoomCheck && m_pictureZoomCheck->isChecked();
}

void PrintAssistantDialog::setFillSheetAvailable(bool available) {
    m_pdfMode = available;
    m_fillSheetCheck->setVisible(available);
    m_pictureZoomCheck->setVisible(!available); // the zoom is a book option; PDFs fill/fit the sheet instead
    updatePrinterInfo();
}

void PrintAssistantDialog::setFillSheet(bool fill) {
    m_fillSheetCheck->setChecked(fill);
}

bool PrintAssistantDialog::fillSheet() const {
    return m_fillSheetCheck && m_fillSheetCheck->isChecked();
}

QString PrintAssistantDialog::printerInfoText() const {
    return m_printerInfo ? m_printerInfo->text() : QString();
}

void PrintAssistantDialog::onProperties() {
    const QPrinterInfo info = printerInfo();
    if (info.isNull()) return;
    QPrinter printer(info, QPrinter::HighResolution);
    printer.setDocName(m_title.isEmpty() ? QStringLiteral("wide.print.book") : m_title);
    applySideMode(&printer, sideMode());
    if (m_hasLayout && !a5Area()) printer.setPageLayout(m_pageLayout); // with the A5 area the printer's own paper counts
    QPrintDialog dialog(&printer, this);
    dialog.setWindowTitle(QStringLiteral("Printer setup — %1").arg(info.printerName()));
    // The page range is chosen on the print assistant itself (it supports lists like 1-3, 5, 8-),
    // so the system dialog only edits paper, orientation and the driver's own options. Its page
    // range / selection controls are switched off: they would be silently ignored by the job.
    dialog.setOption(QPrintDialog::PrintPageRange, false);
    dialog.setOption(QPrintDialog::PrintSelection, false);
    if (dialog.exec() != QDialog::Accepted) return;
    m_pageLayout = printer.pageLayout();
    m_hasLayout = true;
    updatePrinterInfo();
    updateState();
}

void PrintAssistantDialog::onTestPrint() {
    const QPrinterInfo info = printerInfo();
    if (info.isNull()) {
        setStatus(QStringLiteral("No printer is installed — add one in Windows Settings, then reopen this dialog."), true);
        return;
    }
    const PrintSideMode mode = sideMode();
    const QString name = info.printerName();
    const QString docName = QStringLiteral("wide.print.book test sheet");
    auto makePrinter = [&]() {
        auto printer = std::make_unique<QPrinter>(info, QPrinter::HighResolution);
        printer->setDocName(docName);
        applySideMode(printer.get(), mode);
        if (m_hasLayout) printer->setPageLayout(m_pageLayout);
        return printer;
    };
    auto send = [&](const QVector<int> &sides) -> bool {
        const std::unique_ptr<QPrinter> printer = makePrinter();
        QString err;
        if (PrintTest::printSides(printer.get(), sides, &err)) return true;
        setStatus(QStringLiteral("Test print failed: %1").arg(err), true);
        return false;
    };
    QApplication::setOverrideCursor(Qt::WaitCursor);
    if (mode == PrintSideMode::SingleSide) {
        QApplication::restoreOverrideCursor();
        if (!send({PrintTest::Front})) return;
        setStatus(QStringLiteral("Test sheet sent to “%1” (single-sided): side A only. It shows what the test sheet looks like; double-sided checks need a double-sided mode.").arg(name), false);
        return;
    }
    if (mode == PrintSideMode::AutoDuplex) {
        QApplication::restoreOverrideCursor();
        if (!send({PrintTest::Front, PrintTest::Back})) return;
        setStatus(QStringLiteral("Test sheet sent to “%1” (double-sided, automatic): 1 sheet, sides A and B. If the printer only produced side A, it did not pair the pages — use a manual mode instead.").arg(name), false);
        return;
    }
    QApplication::restoreOverrideCursor();
    if (!send({PrintTest::Front})) return;
    if (!promptForFlip(this, mode, QStringLiteral("the front side of the test sheet"), QStringLiteral("the back side of the test sheet"), name)) {
        setStatus(QStringLiteral("Test print stopped after the front side. Flip the sheet yourself and print side B with Test print, or choose Single-sided."), false);
        return;
    }
    if (!send({PrintTest::Back})) return;
    setStatus(QStringLiteral("Test sheet sent to “%1” (%2). Side B should read upright; if it is upside down, choose the other manual flip option.").arg(name, mode == PrintSideMode::ManualDuplexShort ? QStringLiteral("manual, short edge") : QStringLiteral("manual, long edge")), false);
}

// ---- selection & state ----------------------------------------------------------------

void PrintAssistantDialog::setSideMode(PrintSideMode mode) {
    if (!m_sideCombo) return;
    const int idx = m_sideCombo->findData(sideModeKey(mode));
    if (idx >= 0 && idx != m_sideCombo->currentIndex()) {
        m_sideCombo->setCurrentIndex(idx);
    } else {
        updatePrinterInfo();
        updateState();
    }
}

PrintSideMode PrintAssistantDialog::sideMode() const {
    if (!m_sideCombo) return PrintSideMode::SingleSide;
    bool ok = false;
    const PrintSideMode mode = sideModeFromKey(m_sideCombo->currentData().toString(), &ok);
    return ok ? mode : PrintSideMode::SingleSide;
}

void PrintAssistantDialog::setAllPages(bool all) {
    if (!m_allRadio || !m_onlyRadio) return;
    const QSignalBlocker b1(m_allRadio);
    const QSignalBlocker b2(m_onlyRadio);
    m_allRadio->setChecked(all);
    m_onlyRadio->setChecked(!all);
    m_pagesEdit->setEnabled(!all);
    updateState();
}

bool PrintAssistantDialog::allPages() const {
    return !m_onlyRadio || !m_onlyRadio->isChecked();
}

void PrintAssistantDialog::setPagesText(const QString &text) {
    if (!m_pagesEdit) return;
    if (m_pagesEdit->text() != text) m_pagesEdit->setText(text); // textChanged refreshes the state
    else updateState();
}

QString PrintAssistantDialog::pagesText() const {
    return m_pagesEdit ? m_pagesEdit->text() : QString();
}

void PrintAssistantDialog::setParity(PageParity parity) {
    if (!m_parityCombo) return;
    const int idx = m_parityCombo->findData(parityKey(parity));
    if (idx >= 0 && idx != m_parityCombo->currentIndex()) m_parityCombo->setCurrentIndex(idx);
    else updateState();
}

PageParity PrintAssistantDialog::parity() const {
    return m_parityCombo ? parityFromKey(m_parityCombo->currentData().toString()) : PageParity::All;
}

void PrintAssistantDialog::setExcludedText(const QString &text) {
    if (!m_excludeEdit) return;
    if (m_excludeEdit->text() != text) m_excludeEdit->setText(text);
    else updateState();
}

QString PrintAssistantDialog::excludedText() const {
    return m_excludeEdit ? m_excludeEdit->text() : QString();
}

QString PrintAssistantDialog::statusText() const {
    return m_status ? m_status->text() : QString();
}

int PrintAssistantDialog::sheetRowCount() const {
    return m_sheetTable ? m_sheetTable->rowCount() : 0;
}

QString PrintAssistantDialog::sheetCellText(int row, int column) const {
    if (!m_sheetTable || row < 0 || row >= m_sheetTable->rowCount() || column < 0 || column >= 3) return QString();
    const QTableWidgetItem *item = m_sheetTable->item(row, column);
    return item ? item->text() : QString();
}

bool PrintAssistantDialog::printEnabled() const {
    return m_printBtn && m_printBtn->isEnabled();
}

bool PrintAssistantDialog::testPrintEnabled() const {
    return m_testBtn && m_testBtn->isEnabled();
}

QImage PrintAssistantDialog::testPreview(int side, const QSize &size) const {
    return PrintTest::renderSide(side == PrintTest::Back ? PrintTest::Back : PrintTest::Front, size);
}

void PrintAssistantDialog::updateState() {
    if (m_updating || !m_sheetTable) return;
    m_updating = true;
    const PrintSideMode mode = sideMode();
    const PageParity par = parity();
    const bool onlyMode = m_onlyRadio->isChecked();
    m_pagesEdit->setEnabled(onlyMode);

    m_pagesError.clear();
    m_excludedError.clear();
    QVector<int> only;
    QVector<int> excluded;
    QString parseError;
    if (onlyMode) {
        if (!parsePageList(m_pagesEdit->text(), m_pageCount, &only, &parseError)) m_pagesError = parseError;
        else if (only.isEmpty()) m_pagesError = QStringLiteral("enter page numbers, or choose “All pages”");
    }
    if (m_excludedError.isEmpty() && !parsePageList(m_excludeEdit->text(), m_pageCount, &excluded, &parseError)) {
        m_excludedError = parseError;
    }

    m_valid = false;
    m_selected.clear();
    m_split = DuplexSplit();
    m_summary.clear();
    m_lastError.clear();
    if (m_pagesError.isEmpty() && m_excludedError.isEmpty()) {
        m_selected = selectPrintPages(m_pageCount, par, only, excluded);
        m_split = splitForDuplex(m_selected);
        if (m_selected.isEmpty()) {
            m_lastError = m_pageCount <= 0 ? QStringLiteral("nothing to print — open a book first")
                                           : QStringLiteral("nothing left to print: every page is filtered out or excluded");
        } else {
            m_valid = true;
            m_summary = planSummary(m_pageCount, m_selected, mode);
        }
    } else if (!m_pagesError.isEmpty()) {
        m_lastError = QStringLiteral("Pages: %1").arg(m_pagesError);
    } else {
        m_lastError = QStringLiteral("Exclude pages: %1").arg(m_excludedError);
    }

    // Side help
    m_sideHelp->setText(sideModeHelp(mode));

    // Sheet pairing table: one row per sheet (single-sided: one row per sheet as well, back = "—").
    const bool single = mode == PrintSideMode::SingleSide;
    const int rows = m_valid ? (single ? m_selected.size() : m_split.front.size()) : 0;
    const Theme::Colors &c = Theme::colors();
    m_sheetTable->setRowCount(rows);
    for (int r = 0; r < rows; ++r) {
        auto *sheetItem = new QTableWidgetItem(single ? QStringLiteral("Sheet %1").arg(r + 1) : QStringLiteral("Sheet %1").arg(r + 1));
        sheetItem->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_sheetTable->setItem(r, 0, sheetItem);
        if (single) {
            auto *frontItem = new QTableWidgetItem(QStringLiteral("Page %1").arg(m_selected.at(r)));
            frontItem->setTextAlignment(Qt::AlignCenter);
            m_sheetTable->setItem(r, 1, frontItem);
            auto *backItem = new QTableWidgetItem(QStringLiteral("—"));
            backItem->setTextAlignment(Qt::AlignCenter);
            backItem->setForeground(QBrush(c.textFaint));
            m_sheetTable->setItem(r, 2, backItem);
            continue;
        }
        const bool hasBack = r < m_split.back.size();
        auto *frontItem = new QTableWidgetItem(QStringLiteral("Page %1").arg(m_split.front.at(r)));
        frontItem->setTextAlignment(Qt::AlignCenter);
        frontItem->setToolTip(QStringLiteral("Front side of sheet %1: page %2").arg(r + 1).arg(m_split.front.at(r)));
        m_sheetTable->setItem(r, 1, frontItem);
        auto *backItem = new QTableWidgetItem(hasBack ? QStringLiteral("Page %1").arg(m_split.back.at(r)) : QStringLiteral("(blank — back left empty)"));
        backItem->setTextAlignment(Qt::AlignCenter);
        if (hasBack) backItem->setToolTip(QStringLiteral("Back side of sheet %1: page %2").arg(r + 1).arg(m_split.back.at(r)));
        else backItem->setForeground(QBrush(c.textDim));
        m_sheetTable->setItem(r, 2, backItem);
    }

    // Buttons and status line
    const bool hasPrinter = !printerInfo().isNull();
    m_propsBtn->setEnabled(hasPrinter);
    m_testBtn->setEnabled(hasPrinter);
    m_printBtn->setEnabled(m_valid && hasPrinter);
    if (!m_valid) setStatus(m_lastError, true);
    else if (!hasPrinter) setStatus(QStringLiteral("No printer is installed — add one in Windows Settings, then reopen this dialog."), true);
    else setStatus(m_summary, false);
    m_updating = false;
}

void PrintAssistantDialog::accept() {
    updateState();
    if (!m_valid || !printEnabled()) return; // never close with nothing (or nothing valid) to print
    QDialog::accept();
}

