#pragma once

#include <QColor>
#include <QJsonObject>
#include <QSizeF>
#include <QString>
#include <QTextDocument>
#include <QVector>

#include <functional>
#include <memory>

class QPainter;
class QPixmap;
class QPrinter;
class QTextBlock;

/// Print decorations that sit on top of the page layout: running header and folios.
struct PrintSettings {
    QString headerMode = QStringLiteral("none"); // none | title | author | both | custom
    QString headerCustom;
    QString pageNumbers = QStringLiteral("none"); // none | number | outside | of
    int firstPageNumber = 1;

    QString resolvedHeader(const QString &bookTitle, const QString &bookAuthor) const;
};

/// Resolved page geometry and typography in millimetres / points (from the host's layout.resolve).
struct PageSpec {
    QString sizeName = QStringLiteral("A5");
    double w = 148.0;
    double h = 210.0;
    double bleed = 0.0;
    double inside = 18.0;
    double outside = 15.0;
    double top = 18.0;
    double bottom = 20.0;
    double fontPt = 11.0;
    double lineHeight = 1.5;
    QString font; // CSS font-family list
    bool justify = true;
    bool indent = true;
    // No builder flag here: the 5% zoom is print-time-only. BookPages::printTo() takes it per job
    // (Print assistant option) and keeps the factor in the Built it paints; the preview and Save
    // PDF… never zoom.
    QString chapters = QStringLiteral("h1");

    static PageSpec fromSpecJson(const QJsonObject &spec);

    double pageWmm() const { return w + 2.0 * bleed; }
    double pageHmm() const { return h + 2.0 * bleed; }
};

/// Where one chapter (spine document) starts in the paginated preview.
struct ChapterStart {
    QString path;
    QString title;
    int block = 0; // first block of the chapter in the QTextDocument
    int page = 0;  // 0-based page index where the chapter starts
};

/// One match of a find-in-book query.
struct SearchHit {
    int page = 0; // 0-based page index
    QString snippet;
};

/// Paginates the book's text with a PageSpec into a QTextDocument, renders page images for the
/// Preview tab and prints / writes vector PDF through Qt's print engine.
///
/// One document serves every output: it is laid out in 96-dpi CSS pixels ("units"). Printing and
/// PDF export scale that same document onto the printer page, so paper output paginates exactly
/// like the preview and text stays vector-sharp. Images referenced as `wpb-img:///img/<n>` in the
/// content are decoded from the `assets` array (raster formats via QImage, SVG via QSvgRenderer).
class BookPages {
public:
    BookPages();

    void setContent(const QJsonObject &content);
    /// Paginate the content with `spec`. `tick` (optional) is called between work chunks — e.g. to
    /// pump the event loop so a long pagination keeps the window responsive.
    void setSpec(const PageSpec &spec, const PrintSettings &ps, const std::function<void()> &tick = {});
    bool hasContent() const;
    bool hasPages() const { return m_pageCount > 0; }
    int pageCount() const { return m_pageCount; }
    const PageSpec &spec() const { return m_spec; }
    QString headerText() const { return m_headerText; }
    QString bookTitle() const { return m_content.value(QStringLiteral("title")).toString(); }
    /// Size of one page in preview units (96-dpi pixels).
    QSizeF pageSizeUnits() const;
    /// CSS-like summary used in labels: "A5 · 148 × 210 mm".
    QString sizeLabel() const;
    /// Chapters in spine order with the page each one starts on (after setSpec).
    QVector<ChapterStart> chapterStarts() const { return m_preview ? m_preview->chapters : QVector<ChapterStart>(); }
    /// Case-insensitive find-in-book over the laid-out text; up to 200 hits in reading order.
    QVector<SearchHit> search(const QString &query) const;
    /// Number of image assets that were decoded and placed in the document.
    int imageCount() const { return m_preview ? m_preview->imageCount : 0; }

    QPixmap renderPage(int page, qreal pxPerUnit, qreal dpr, const QColor &paper) const;
    /// Print every page, honouring a 1-based first..last page range picked in the printer dialog.
    bool printTo(QPrinter *printer, QString *error) const;
    /// Print exactly these pages, in this order (0-based page indexes, as often as listed).
    /// With `a5Area` the page is scaled into an A5 area at the top-centre of the sheet instead of the
    /// whole paper (see a5AreaOnPaper), so the sheet can be cut down to a borderless A5 page.
    /// `pictureZoom` enlarges picture-only pages by 5% for this job (Print assistant option).
    bool printTo(QPrinter *printer, const QVector<int> &pages, QString *error, bool a5Area = false, bool pictureZoom = false) const;
    /// 0-based page indexes for the 1-based inclusive range `first..last`, clamped to the book.
    QVector<int> pagesMatchingRange(int first, int last) const;
    bool savePdf(const QString &path, QString *error) const;

    static QString resolveFontFamily(const QString &cssList);

private:
    struct Built {
        QTextDocument doc;
        qreal pageW = 0; // in 96-dpi units
        qreal pageH = 0;
        int pageCount = 0;
        int imageCount = 0;
        QString headerText;
        QVector<ChapterStart> chapters;
        // Vertical offset per page for picture-only books: the pictures are centred between the
        // bands instead of being pinned to the top (see BookPages::build).
        QVector<qreal> pageShift;
        // True when the book has no readable text at all (comics, scans): only then may the print
        // job zoom its pages by 5% (see printTo). The factor is not stored here — the layout the
        // preview shows must never depend on a print option.
        bool picturesOnly = false;
    };

    static void build(Built &out, const QJsonObject &content, const PageSpec &spec, const PrintSettings &ps, const std::function<void()> &tick);
    void paintPage(QPainter &p, const Built &b, int page, const PageSpec &spec, qreal pictureZoom = 1.0) const;
    int pageForBlock(const QTextBlock &blk) const;

    QJsonObject m_content;
    PageSpec m_spec;
    PrintSettings m_ps;
    QString m_headerText;
    int m_pageCount = 0;
    std::unique_ptr<Built> m_preview;
};
