#pragma once

#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVector>

/// Pure page-selection logic for the print assistant: no widgets, no printing. Page numbers
/// here are always 1-based physical page numbers (the folio numbers shown in the preview).

/// "All pages", "Odd pages only" or "Even pages only" — the physical page parity filter.
enum class PageParity { All, Odd, Even };

/// Parse a page list like "1-3, 5, 8-" (commas, semicolons or spaces between items; a trailing
/// dash means "through the last page"). `pages` comes back sorted, without duplicates.
/// An empty or blank text is valid and yields an empty list. Returns false and fills `error`
/// on bad syntax, backwards ranges or page numbers outside 1..pageCount.
bool parsePageList(const QString &text, int pageCount, QVector<int> *pages, QString *error);

/// Compact form of a page list: runs of three or more consecutive numbers become "a-b"
/// ("1, 2, 4, 5, 6, 8" -> "1-2, 4-6, 8"). Sorts and de-duplicates first. Empty list -> "".
QString formatPageList(const QVector<int> &pages);

/// The pages that end up being printed: start from `only` (or every page 1..pageCount when
/// `only` is empty), keep only pages of the requested parity, drop everything in `excluded`.
QVector<int> selectPrintPages(int pageCount, PageParity parity, const QVector<int> &only, const QVector<int> &excluded);

/// A print run split into the sheets a duplex job needs: `front` gets the 1st, 3rd, 5th…
/// pages of the run and `back` gets the 2nd, 4th, 6th… (consecutive pages share a sheet).
struct DuplexSplit {
    QVector<int> front;
    QVector<int> back;
};
DuplexSplit splitForDuplex(const QVector<int> &pages);

QString parityKey(PageParity parity);
PageParity parityFromKey(const QString &key);
QString parityLabel(PageParity parity);

/// One-line description of a finished selection, e.g. "4 page(s) selected (all pages): 1-4".
QString describePrintRun(const QVector<int> &pages, PageParity parity);

/// Where a page picture goes on the sheet (same units as `paper`, the full paper rect): fitted
/// whole, aspect kept, centred — or, with `fillSheet` (borderless printing), scaled up until it
/// covers the whole sheet, so the parts past the paper edge are cropped. The result can be
/// larger than `paper` when filling; clip to `paper` when drawing.
QRectF pictureRectOnPaper(const QSizeF &imageSize, const QRectF &paper, bool fillSheet);

/// The A5 area of a larger sheet: 148 × 210 mm (210 × 148 mm when `paper` is landscape), placed
/// top-centre on `paper` — centred left to right, flush with the top edge — in the units of
/// `paper` (`mm` = how many of those units make one millimetre, e.g. dpi / 25.4 for printer
/// pixels). The result never sticks out of `paper`, so on a sheet that is already A5 size or
/// smaller it is the whole paper. Printing the page in this area leaves the rest of the sheet
/// blank (below the area, plus the side bands on a wider sheet) — the page can then be cut out as
/// a borderless A5 page even when the printer only prints borderless on the bigger sheet (A4).
QRectF a5AreaOnPaper(const QRectF &paper, qreal mm);
