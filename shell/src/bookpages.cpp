#include "bookpages.h"

#include <QAbstractTextDocumentLayout>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonValue>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPrinter>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextFrame>
#include <QTextFrameFormat>
#include <QTextLayout>
#include <QUrl>

#include <cmath>

#include "printplan.h"

namespace {

const QColor kPageInk(0x1a, 0x1a, 0x1a);
const QColor kPageMuted(0x58, 0x58, 0x58);

// Zero-value margins only: anything in px would not scale with the printing resolution.
const char *kDefaultStyle =
    "p { margin-top: 0px; margin-bottom: 0px; }\n"
    "li { margin-top: 0px; margin-bottom: 0px; }\n"
    "blockquote { margin-top: 0px; margin-bottom: 0px; }\n";

bool selectorMayMatch(const QString &selector, const QString &html) {
    const QString sel = selector.trimmed();
    if (sel.isEmpty()) return false;
    static const QRegularExpression plain(QStringLiteral("^[A-Za-z][A-Za-z0-9]*$"));
    if (!plain.match(sel).hasMatch()) return true; // complex selector: assume it matches
    const QRegularExpression re(QStringLiteral("<%1\\b").arg(QRegularExpression::escape(sel)), QRegularExpression::CaseInsensitiveOption);
    return re.match(html).hasMatch();
}

/// Marker character put at the start of paragraphs that follow another paragraph (CSS `p + p`).
/// Qt's rich-text CSS subset does not apply `text-indent`, so the block pass removes the marker
/// again and sets QTextBlockFormat::setTextIndent directly.
const QChar kIndentMarker(0xE000);
const char *kIndentMarkerEntity = "&#xE000;";

/// Inserts the indent marker after the opening tag of every <p> that directly follows another </p>.
QString markIndentedParagraphs(const QString &html) {
    static const QRegularExpression pOpen(QStringLiteral("<p\\b[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression lastClose(QStringLiteral("</([A-Za-z][A-Za-z0-9]*)\\s*>\\s*$"));
    QString out;
    out.reserve(html.size() + 64);
    int last = 0;
    int prevEnd = -1;
    QRegularExpressionMatchIterator it = pOpen.globalMatch(html);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        bool followsParagraph = false;
        if (prevEnd >= 0) {
            const QString between = html.mid(prevEnd, m.capturedStart() - prevEnd);
            const QRegularExpressionMatch close = lastClose.match(between);
            followsParagraph = close.hasMatch() && close.captured(1).compare(QStringLiteral("p"), Qt::CaseInsensitive) == 0;
        }
        out += html.mid(last, m.capturedEnd() - last);
        if (followsParagraph) out += QLatin1String(kIndentMarkerEntity);
        last = m.capturedEnd();
        prevEnd = m.capturedEnd();
    }
    out += html.mid(last);
    return out;
}

/// A decoded preview image: `image` holds the pixels (SVG is rasterised at up to 3x for crisp
/// print output), `natural` is the size it should occupy in 96-dpi page units at 100 %.
struct Asset {
    QImage image;
    QSizeF natural;
    bool svg = false;
};

/// Decode the `assets` array of the book.content reply, keyed by the resource URL used in the HTML.
QHash<QString, Asset> decodeAssets(const QJsonObject &content, const std::function<void()> &tick) {
    QHash<QString, Asset> out;
    const QJsonArray assets = content.value(QStringLiteral("assets")).toArray();
    for (int i = 0; i < assets.size(); ++i) {
        if (tick) tick(); // one big image can take a moment to decode
        const QJsonObject a = assets.at(i).toObject();
        const QByteArray bytes = QByteArray::fromBase64(a.value(QStringLiteral("data")).toString().toLatin1());
        const QString mime = a.value(QStringLiteral("mime")).toString();
        Asset asset;
        asset.svg = mime.contains(QLatin1String("svg"), Qt::CaseInsensitive);
        if (asset.svg) {
            QSvgRenderer renderer(bytes);
            if (!renderer.isValid()) continue;
            QSizeF nat = renderer.defaultSize();
            if (nat.width() <= 0.0 || nat.height() <= 0.0) nat = renderer.viewBoxF().size();
            if (nat.width() <= 0.0 || nat.height() <= 0.0) nat = QSizeF(300.0, 300.0);
            const qreal scale = qBound<qreal>(1.0, 1600.0 / qMax(nat.width(), nat.height()), 3.0);
            const QSize target(qMax(1, qRound(nat.width() * scale)), qMax(1, qRound(nat.height() * scale)));
            QImage img(target, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            renderer.render(&p, QRectF(QPointF(0, 0), QSizeF(target)));
            p.end();
            asset.image = img;
            asset.natural = nat;
        } else {
            QImage img;
            if (!img.loadFromData(bytes) || img.isNull()) continue;
            asset.image = img;
            asset.natural = QSizeF(img.size());
        }
        out.insert(QStringLiteral("wpb-img:///img/%1").arg(i), asset);
    }
    return out;
}

/// Where a block really sits in the laid-out document (y in document units). `blockBoundingRect`
/// keeps the top a block had before Qt moved it onto a new page — a tall picture line is moved
/// that way — while the block's first text line carries the position it is actually drawn at.
qreal blockTop(const QTextDocument &doc, const QTextBlock &blk) {
    if (const QTextLayout *lay = blk.layout()) {
        if (lay->lineCount() > 0) return lay->position().y() + lay->lineAt(0).y();
    }
    return doc.documentLayout()->blockBoundingRect(blk).top();
}

/// True when the simplified chapter HTML still shows words (in any script) next to its pictures.
/// Tags, comments and non-breaking spaces are ignored; `[ image ]` placeholders count as text.
bool hasReadableText(const QString &html) {
    static const QRegularExpression commentRe(QStringLiteral("<!--.*?-->"), QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression nbspRe(QStringLiteral("^&(?:nbsp|#160|#x0*a0);"), QRegularExpression::CaseInsensitiveOption);
    QString s = html;
    s.remove(commentRe);
    for (int i = 0; i < s.size();) {
        const QChar c = s.at(i);
        if (c == QLatin1Char('<')) {
            const int end = s.indexOf(QLatin1Char('>'), i + 1);
            i = end < 0 ? s.size() : end + 1;
        } else if (c.isSpace()) {
            ++i;
        } else if (c == QLatin1Char('&')) {
            const QRegularExpressionMatch m = nbspRe.match(s, i);
            if (!m.hasMatch()) return true;
            i += m.capturedLength();
        } else {
            return true;
        }
    }
    return false;
}

/// Rewrites every `<img>` of the chapter HTML: images with a decoded asset get an explicit
/// width/height that fits the type area (Qt's rich text has no max-width) and their pixels are
/// registered as document resources so the preview, printing and the built-in PDF all show them.
/// With `fillPage` (a picture-only book) the box is the sheet itself and small bitmaps are enlarged
/// to fill it. Images that cannot be resolved become a text placeholder.
QString placeImages(const QString &html, QTextDocument &doc, const QHash<QString, Asset> &assets, qreal contentW, qreal contentH, bool fillPage) {
    static const QRegularExpression imgRe(QStringLiteral("<img\\b[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression srcRe(QStringLiteral("\\bsrc\\s*=\\s*\"(wpb-img:///img/\\d+)\""), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression altRe(QStringLiteral("\\balt\\s*=\\s*\"([^\"]*)\""));
    const qreal maxW = qMax<qreal>(1.0, contentW);
    // A text page keeps a safety band under its pictures; a picture page only a hair, so the
    // rounded image never spills onto a blank page.
    const qreal maxH = qMax<qreal>(1.0, fillPage ? contentH - 2.0 : contentH * 0.92);
    QString out;
    out.reserve(html.size() + 128);
    int last = 0;
    QRegularExpressionMatchIterator it = imgRe.globalMatch(html);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString tag = m.captured(0);
        const QRegularExpressionMatch sm = srcRe.match(tag);
        const auto found = sm.hasMatch() ? assets.constFind(sm.captured(1)) : assets.constEnd();
        out += html.mid(last, m.capturedStart() - last);
        if (found != assets.constEnd()) {
            const Asset &a = *found;
            qreal s = maxW / qMax<qreal>(1.0, a.natural.width());
            if (a.natural.height() * s > maxH) s = maxH / qMax<qreal>(1.0, a.natural.height());
            if (!a.svg && !fillPage) s = qMin<qreal>(s, 1.0); // inline pictures in a text book are never enlarged
            s = qMin<qreal>(s, 4.0);
            const QSize sz(qMax(1, qRound(a.natural.width() * s)), qMax(1, qRound(a.natural.height() * s)));
            const QString url = sm.captured(1);
            doc.addResource(QTextDocument::ImageResource, QUrl(url), QVariant(a.image));
            const QRegularExpressionMatch am = altRe.match(tag);
            const QString alt = am.hasMatch() ? QStringLiteral(" alt=\"%1\"").arg(am.captured(1)) : QString();
            out += QStringLiteral("<img src=\"%1\" width=\"%2\" height=\"%3\"%4/>").arg(url).arg(sz.width()).arg(sz.height()).arg(alt);
        } else {
            const QRegularExpressionMatch am = altRe.match(tag);
            const QString alt = am.hasMatch() ? am.captured(1).trimmed() : QString();
            out += alt.isEmpty() ? QStringLiteral("<span style=\"color:#8f8f8f\">[ image ]</span>")
                                 : QStringLiteral("<span style=\"color:#8f8f8f\">[ image: %1 ]</span>").arg(alt);
        }
        last = m.capturedEnd();
    }
    out += html.mid(last);
    return out;
}

} // namespace

// ---- PrintSettings / PageSpec -------------------------------------------------

QString PrintSettings::resolvedHeader(const QString &bookTitle, const QString &bookAuthor) const {
    if (headerMode == QLatin1String("title")) return bookTitle.trimmed();
    if (headerMode == QLatin1String("author")) return bookAuthor.trimmed();
    if (headerMode == QLatin1String("both")) {
        const QStringList parts = QStringList{bookTitle.trimmed(), bookAuthor.trimmed()};
        QStringList nonEmpty;
        for (const QString &p : parts) if (!p.isEmpty()) nonEmpty << p;
        return nonEmpty.join(QStringLiteral("  ·  "));
    }
    if (headerMode == QLatin1String("custom")) return headerCustom.trimmed();
    return QString();
}

PageSpec PageSpec::fromSpecJson(const QJsonObject &s) {
    PageSpec p;
    p.sizeName = s.value(QStringLiteral("size_name")).toString(p.sizeName);
    p.w = s.value(QStringLiteral("w")).toDouble(p.w);
    p.h = s.value(QStringLiteral("h")).toDouble(p.h);
    p.bleed = s.value(QStringLiteral("bleed")).toDouble(p.bleed);
    p.inside = s.value(QStringLiteral("inside")).toDouble(p.inside);
    p.outside = s.value(QStringLiteral("outside")).toDouble(p.outside);
    p.top = s.value(QStringLiteral("top")).toDouble(p.top);
    p.bottom = s.value(QStringLiteral("bottom")).toDouble(p.bottom);
    p.fontPt = s.value(QStringLiteral("font_size")).toDouble(p.fontPt);
    p.lineHeight = s.value(QStringLiteral("line_height")).toDouble(p.lineHeight);
    p.font = s.value(QStringLiteral("font")).toString();
    p.justify = s.value(QStringLiteral("align")).toString(QStringLiteral("justify")) != QLatin1String("left");
    p.indent = s.value(QStringLiteral("indent")).toBool(true);
    p.chapters = s.value(QStringLiteral("chapters")).toString();
    return p;
}

// ---- BookPages ----------------------------------------------------------------

BookPages::BookPages() = default;

void BookPages::setContent(const QJsonObject &content) {
    m_content = content;
    m_preview.reset();
    m_pageCount = 0;
    m_headerText.clear();
}

void BookPages::setSpec(const PageSpec &spec, const PrintSettings &ps, const std::function<void()> &tick) {
    m_spec = spec;
    m_ps = ps;
    m_preview = std::make_unique<Built>();
    build(*m_preview, m_content, m_spec, m_ps, tick);
    m_pageCount = m_preview->pageCount;
    m_headerText = m_preview->headerText;
}

bool BookPages::hasContent() const {
    return !m_content.value(QStringLiteral("chapters")).toArray().isEmpty();
}

QSizeF BookPages::pageSizeUnits() const {
    if (m_preview) return QSizeF(m_preview->pageW, m_preview->pageH);
    return QSizeF(m_spec.pageWmm() * 96.0 / 25.4, m_spec.pageHmm() * 96.0 / 25.4);
}

QString BookPages::sizeLabel() const {
    auto trim = [](double v) {
        const double r = qRound(v * 100.0) / 100.0;
        return qFuzzyCompare(r, qRound(r)) ? QString::number(qRound(r)) : QString::number(r);
    };
    QString s = QStringLiteral("%1 · %2 × %3 mm").arg(m_spec.sizeName, trim(m_spec.w), trim(m_spec.h));
    if (m_spec.bleed > 0.0) s += QStringLiteral(" + %1 mm bleed").arg(trim(m_spec.bleed));
    return s;
}

QString BookPages::resolveFontFamily(const QString &cssList) {
    static const QStringList available = QFontDatabase::families();
    auto has = [](const QString &name) { return available.contains(name, Qt::CaseInsensitive); };
    auto generic = [&](const QString &g) -> QString {
        const char *serif[] = {"Georgia", "Times New Roman", "Cambria", "Book Antiqua", "Palatino Linotype"};
        const char *sans[] = {"Segoe UI", "Arial", "Verdana", "Tahoma"};
        const char *mono[] = {"Cascadia Mono", "Consolas", "Courier New"};
        auto pick = [&](const char *const *list, size_t n) -> QString {
            for (size_t i = 0; i < n; ++i) if (has(QString::fromLatin1(list[i]))) return QString::fromLatin1(list[i]);
            return QString();
        };
        if (g == QLatin1String("serif")) return pick(serif, 5);
        if (g == QLatin1String("sans-serif")) return pick(sans, 4);
        if (g == QLatin1String("monospace")) return pick(mono, 3);
        return QString();
    };
    QString fallback;
    for (QString part : cssList.split(QLatin1Char(','))) {
        part = part.trimmed();
        if (part.startsWith(QLatin1Char('"')) || part.startsWith(QLatin1Char('\''))) part = part.mid(1);
        if (part.endsWith(QLatin1Char('"')) || part.endsWith(QLatin1Char('\''))) part.chop(1);
        part = part.trimmed();
        const QString lower = part.toLower();
        if (lower == QLatin1String("serif") || lower == QLatin1String("sans-serif") || lower == QLatin1String("monospace") || lower == QLatin1String("cursive") || lower == QLatin1String("fantasy")) {
            if (fallback.isEmpty()) fallback = generic(lower);
            continue;
        }
        if (!part.isEmpty() && has(part)) return part;
    }
    if (!fallback.isEmpty()) return fallback;
    return has(QStringLiteral("Georgia")) ? QStringLiteral("Georgia") : QStringLiteral("Times New Roman");
}

void BookPages::build(Built &out, const QJsonObject &content, const PageSpec &spec, const PrintSettings &ps, const std::function<void()> &tick) {
    const qreal unitsPerMm = 96.0 / 25.4; // CSS pixels; printing scales this document to the paper
    QTextDocument &doc = out.doc;
    doc.setDocumentMargin(0);

    QFont body(resolveFontFamily(spec.font));
    body.setPointSizeF(qMax(1.0, spec.fontPt));
    doc.setDefaultFont(body);
    doc.setDefaultStyleSheet(QString::fromLatin1(kDefaultStyle));

    out.pageW = spec.pageWmm() * unitsPerMm;
    out.pageH = spec.pageHmm() * unitsPerMm;
    doc.setPageSize(QSizeF(out.pageW, out.pageH));

    out.headerText = ps.resolvedHeader(content.value(QStringLiteral("title")).toString(), content.value(QStringLiteral("author")).toString());

    // A book with no words at all (comics, photo books, scanned pages) is all pictures, so the
    // text margins are dropped and the pictures fill the sheet instead of sitting small in the
    // middle of it. Only the running-header and page-number bands stay when those are switched on.
    bool picturesOnly = true;
    for (const QJsonValue &v : content.value(QStringLiteral("chapters")).toArray()) {
        if (hasReadableText(v.toObject().value(QStringLiteral("html")).toString())) {
            picturesOnly = false;
            break;
        }
    }
    // Picture-only books are the ones the Print assistant may zoom by 5%; the factor itself is
    // chosen per print job in printTo() (see paintPage), so the layout here stays untouched.
    out.picturesOnly = picturesOnly;
    const qreal leftBand = picturesOnly ? 0.0 : spec.inside + spec.bleed;
    const qreal rightBand = picturesOnly ? 0.0 : spec.outside + spec.bleed;
    const qreal topBand = picturesOnly ? (out.headerText.isEmpty() ? 0.0 : spec.top + spec.bleed) : spec.top + spec.bleed;
    const qreal bottomBand = picturesOnly ? (ps.pageNumbers == QLatin1String("none") ? 0.0 : spec.bottom + spec.bleed) : spec.bottom + spec.bleed;
    QTextFrameFormat ff = doc.rootFrame()->frameFormat();
    ff.setLeftMargin(leftBand * unitsPerMm);
    ff.setRightMargin(rightBand * unitsPerMm);
    ff.setTopMargin(topBand * unitsPerMm);
    ff.setBottomMargin(bottomBand * unitsPerMm);
    doc.rootFrame()->setFrameFormat(ff);

    // Images referenced by the chapters (decoded once per build), and the width of the type area.
    const QHash<QString, Asset> assets = decodeAssets(content, tick);
    out.imageCount = assets.size();
    const qreal contentW = qMax<qreal>(1.0, out.pageW - (leftBand + rightBand) * unitsPerMm);
    const qreal contentH = qMax<qreal>(1.0, out.pageH - (topBand + bottomBand) * unitsPerMm);

    const bool indentOn = spec.justify && spec.indent;
    QTextCursor cursor(&doc);
    int sections = 0;
    QVector<ChapterStart> chapters;
    for (const QJsonValue &v : content.value(QStringLiteral("chapters")).toArray()) {
        if (tick) tick(); // between chapters
        const QJsonObject ch = v.toObject();
        const QString html = ch.value(QStringLiteral("html")).toString();
        if (html.trimmed().isEmpty()) continue;
        int start = 0;
        if (sections > 0) {
            cursor.movePosition(QTextCursor::End);
            cursor.insertBlock();
            start = cursor.position();
            if (!spec.chapters.trimmed().isEmpty() && selectorMayMatch(spec.chapters, html)) {
                const QTextBlock block = doc.findBlock(start);
                QTextBlockFormat bf = block.blockFormat();
                bf.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
                QTextCursor(block).setBlockFormat(bf);
            }
        }
        // Remember where the chapter begins (block numbers survive the indent-marker pass below).
        ChapterStart cs;
        cs.path = ch.value(QStringLiteral("path")).toString();
        cs.title = ch.value(QStringLiteral("title")).toString();
        cs.block = doc.findBlock(start).blockNumber();
        chapters.append(cs);
        const QString prepared = placeImages(html, doc, assets, contentW, contentH, picturesOnly);
        cursor.insertHtml(indentOn ? markIndentedParagraphs(prepared) : prepared);
        cursor.movePosition(QTextCursor::End);
        ++sections;
    }
    if (sections == 0) {
        out.pageCount = 0;
        return;
    }

    // Typography that the rich-text CSS subset cannot express reliably: line height, alignment,
    // heading spacing and indents (in document units so they scale with the resolution).
    const qreal em = spec.fontPt * unitsPerMm * 25.4 / 72.0;
    const int linePct = qBound(100, qRound(spec.lineHeight * 100.0), 400);
    int blockIndex = 0;
    for (QTextBlock blk = doc.begin(); blk.isValid(); blk = blk.next()) {
        if (tick && (++blockIndex % 256) == 0) tick(); // every few hundred blocks
        QTextBlockFormat bf = blk.blockFormat();
        const int level = bf.headingLevel();
        // A block holding a picture (object replacement character) is as tall as the picture.
        // Qt's proportional line height multiplies the whole line, picture included, so the
        // picture would claim e.g. 150 % of its own height and push whatever follows onto a fresh
        // page (a comic or picture book came out with a blank page after every picture). Picture
        // lines therefore keep the single line height; text blocks scale as before.
        const bool hasPicture = blk.text().contains(QChar::ObjectReplacementCharacter);
        // First-line indent for paragraphs that directly follow a paragraph: drop the marker and
        // indent by 1.25 em (the CSS `p + p { text-indent: 1.25em; }` rule).
        if (level == 0 && !blk.text().isEmpty() && blk.text().at(0) == kIndentMarker) {
            QTextCursor mc(blk);
            mc.movePosition(QTextCursor::StartOfBlock);
            mc.deleteChar();
            bf.setTextIndent(1.25 * em);
        }
        if (level > 0) {
            if (hasPicture) bf.setLineHeight(0, QTextBlockFormat::SingleHeight);
            else bf.setLineHeight(125, QTextBlockFormat::ProportionalHeight);
            bf.setAlignment(level == 1 ? Qt::AlignHCenter : Qt::AlignLeft);
            bf.setTextIndent(0);
            if (level == 1) {
                bf.setTopMargin(0);
                bf.setBottomMargin(1.4 * em);
            } else if (level == 2) {
                bf.setTopMargin(1.4 * em);
                bf.setBottomMargin(0.6 * em);
            } else if (level == 3) {
                bf.setTopMargin(1.1 * em);
                bf.setBottomMargin(0.4 * em);
            } else {
                bf.setTopMargin(0.9 * em);
                bf.setBottomMargin(0.3 * em);
            }
        } else {
            if (hasPicture) bf.setLineHeight(0, QTextBlockFormat::SingleHeight);
            else bf.setLineHeight(linePct, QTextBlockFormat::ProportionalHeight);
            bf.setTopMargin(0);
            bf.setBottomMargin(0);
            const Qt::Alignment cur = bf.alignment();
            const bool explicitAlign = cur.testFlag(Qt::AlignHCenter) || cur.testFlag(Qt::AlignRight);
            if (!explicitAlign) bf.setAlignment(spec.justify ? Qt::AlignJustify : Qt::AlignLeft);
        }
        QTextCursor(blk).setBlockFormat(bf);
    }
    out.pageCount = qMax(1, doc.pageCount()); // lays out the whole document
    if (tick) tick();

    // Which page does each chapter start on? Skip leading empty blocks (e.g. a blank block the
    // insertion may leave before a heading) and read the laid-out top of the first real block.
    for (ChapterStart &cs : chapters) {
        QTextBlock blk = doc.findBlockByNumber(qBound(0, cs.block, qMax(0, doc.blockCount() - 1)));
        while (blk.isValid() && blk.text().isEmpty()) blk = blk.next();
        if (!blk.isValid()) continue;
        const int page = int(std::floor((blockTop(doc, blk) + 0.5) / out.pageH));
        cs.page = qBound(0, page, out.pageCount - 1);
    }
    out.chapters = chapters;

    // Picture-only pages: centre the picture(s) of each page vertically between the bands, so the
    // strip an image cannot fill (its proportions rarely match the sheet exactly) is split evenly
    // above and below instead of lying at the bottom only. The document itself is not moved, so
    // pagination, chapter starts and find hits stay exactly where they were laid out.
    out.pageShift = QVector<qreal>(out.pageCount, 0.0);
    if (picturesOnly) {
        const qreal bandTop = topBand * unitsPerMm;
        QVector<qreal> first(out.pageCount, -1.0), last(out.pageCount, -1.0);
        for (QTextBlock blk = doc.begin(); blk.isValid(); blk = blk.next()) {
            if (!blk.text().contains(QChar::ObjectReplacementCharacter)) continue;
            const QTextLayout *lay = blk.layout();
            if (!lay || lay->lineCount() <= 0) continue;
            const qreal top = blockTop(doc, blk);
            const qreal bottom = lay->position().y() + lay->lineAt(lay->lineCount() - 1).y() + lay->lineAt(lay->lineCount() - 1).height();
            const int pg = qBound(0, int(std::floor((top + 0.5) / out.pageH)), out.pageCount - 1);
            if (first.at(pg) < 0.0 || top < first.at(pg)) first[pg] = top;
            if (bottom > last.at(pg)) last[pg] = bottom;
        }
        for (int pg = 0; pg < out.pageCount; ++pg) {
            if (first.at(pg) < 0.0) continue;
            const qreal span = last.at(pg) - first.at(pg);
            const qreal wantedTop = bandTop + qMax<qreal>(0.0, contentH - span) / 2.0;
            out.pageShift[pg] = wantedTop - (first.at(pg) - pg * out.pageH);
        }
    }
    if (tick) tick();
}

int BookPages::pageForBlock(const QTextBlock &blk) const {
    if (!m_preview || !blk.isValid() || m_preview->pageH <= 0.0) return 0;
    const int page = int(std::floor((blockTop(m_preview->doc, blk) + 0.5) / m_preview->pageH));
    return qBound(0, page, qMax(0, m_preview->pageCount - 1));
}

QVector<SearchHit> BookPages::search(const QString &query) const {
    QVector<SearchHit> hits;
    const QString q = query.trimmed();
    if (!m_preview || m_preview->pageCount <= 0 || q.isEmpty()) return hits;
    QTextDocument &doc = const_cast<QTextDocument &>(m_preview->doc);
    for (QTextBlock blk = doc.begin(); blk.isValid() && hits.size() < 200; blk = blk.next()) {
        const QString text = blk.text();
        if (text.isEmpty()) continue;
        int from = 0;
        while (hits.size() < 200) {
            const int at = text.indexOf(q, from, Qt::CaseInsensitive);
            if (at < 0) break;
            const int a = qMax(0, at - 38);
            const int b = qMin(text.size(), at + q.size() + 42);
            QString snippet = text.mid(a, b - a).simplified();
            if (a > 0) snippet.prepend(QStringLiteral("… "));
            if (b < text.size()) snippet.append(QStringLiteral(" …"));
            hits.append(SearchHit{pageForBlock(blk), snippet});
            from = at + qMax(1, q.size());
        }
    }
    return hits;
}

void BookPages::paintPage(QPainter &p, const Built &b, int page, const PageSpec &spec, qreal pictureZoom) const {
    if (page < 0 || page >= b.pageCount) return;
    const qreal u = (spec.pageWmm() > 0.0) ? b.pageW / spec.pageWmm() : 96.0 / 25.4;

    // body text (ink colour comes from the paint context so the app's dark theme cannot leak in).
    // PaintContext::clip is in document coordinates: page p is the band [p·pageH, (p+1)·pageH).
    // The painter is shifted up by the same amount, so that band lands on the sheet.
    p.save();
    p.setClipRect(QRectF(0, 0, b.pageW, b.pageH));
    // "Zoom picture-only pages 5 %": scale the page about its centre before drawing. The clip
    // above is already the sheet, so the few millimetres that grow past the edge are trimmed
    // evenly on every side; the header and folio painted after restore() are not zoomed. The
    // factor comes from the print job (`pictureZoom`), never from the layout.
    if (pictureZoom > 1.0) {
        p.translate(b.pageW / 2.0, b.pageH / 2.0);
        p.scale(pictureZoom, pictureZoom);
        p.translate(-b.pageW / 2.0, -b.pageH / 2.0);
    }
    QAbstractTextDocumentLayout::PaintContext ctx;
    ctx.palette.setColor(QPalette::Text, kPageInk);
    // Picture-only pages carry a small vertical offset so their picture is centred on the sheet;
    // the clip stays the page's own band, so nothing from the neighbouring pages can show.
    const qreal shiftY = page < b.pageShift.size() ? b.pageShift.at(page) : 0.0;
    p.translate(0, -page * b.pageH + shiftY);
    ctx.clip = QRectF(0, page * b.pageH, b.pageW, b.pageH);
    const_cast<QTextDocument &>(b.doc).documentLayout()->draw(&p, ctx);
    p.restore();

    const QString header = b.headerText;
    const bool wantNumbers = m_ps.pageNumbers != QLatin1String("none");
    if ((header.isEmpty() && !wantNumbers)) return;

    const qreal left = (spec.inside + spec.bleed) * u;
    const qreal right = b.pageW - (spec.outside + spec.bleed) * u;
    const qreal contentW = qMax<qreal>(1.0, right - left);
    const bool rightHand = (page % 2 == 0); // page 1 is a right-hand page
    const qreal topBand = spec.top * u;
    const qreal bottomBand = spec.bottom * u;

    // Header and folio are sized in document units (not points) so they come out the same size
    // relative to the text whether painted to a pixmap or scaled onto a printer page.
    const qreal unitsPerPt = u * 25.4 / 72.0;

    if (!header.isEmpty() && topBand > 0.0) {
        QFont f = b.doc.defaultFont();
        f.setPixelSize(qMax(7, qRound(qMax(6.0, spec.fontPt - 2.5) * unitsPerPt)));
        const QFontMetricsF fm(f);
        const qreal gap = qMin(topBand * 0.36, 9.0 * u);
        const qreal baseline = spec.bleed * u + gap + fm.ascent();
        const qreal maxWidth = contentW;
        QString text = header;
        if (fm.horizontalAdvance(text) > maxWidth) {
            text = fm.elidedText(text, Qt::ElideRight, maxWidth);
        }
        p.save();
        p.setFont(f);
        p.setPen(kPageMuted);
        p.drawText(QPointF(left + (contentW - fm.horizontalAdvance(text)) / 2.0, baseline), text);
        p.restore();
    }

    if (wantNumbers && bottomBand > 0.0) {
        QFont f = b.doc.defaultFont();
        f.setPixelSize(qMax(7, qRound(qMax(6.5, spec.fontPt - 1.5) * unitsPerPt)));
        const QFontMetricsF fm(f);
        const qreal gap = qMin(bottomBand * 0.32, 10.0 * u);
        const qreal baseline = b.pageH - spec.bleed * u - gap - fm.descent();
        const int pageNo = m_ps.firstPageNumber + page;
        const int lastNo = m_ps.firstPageNumber + b.pageCount - 1;
        QString text;
        qreal x = left;
        if (m_ps.pageNumbers == QLatin1String("of")) {
            text = QStringLiteral("%1 / %2").arg(pageNo).arg(lastNo);
            x = left + (contentW - fm.horizontalAdvance(text)) / 2.0;
        } else if (m_ps.pageNumbers == QLatin1String("outside")) {
            text = QString::number(pageNo);
            x = rightHand ? right - fm.horizontalAdvance(text) : left;
        } else {
            text = QString::number(pageNo);
            x = left + (contentW - fm.horizontalAdvance(text)) / 2.0;
        }
        p.save();
        p.setFont(f);
        p.setPen(kPageMuted);
        p.drawText(QPointF(x, baseline), text);
        p.restore();
    }
}

QPixmap BookPages::renderPage(int page, qreal pxPerUnit, qreal dpr, const QColor &paper) const {
    if (!m_preview || page < 0 || page >= m_preview->pageCount) return QPixmap();
    const Built &b = *m_preview;
    if (dpr <= 0.0) dpr = 1.0;
    if (pxPerUnit <= 0.0) pxPerUnit = 1.0;
    QPixmap pm(qMax(1, qRound(b.pageW * pxPerUnit * dpr)), qMax(1, qRound(b.pageH * pxPerUnit * dpr)));
    pm.setDevicePixelRatio(dpr);
    pm.fill(paper);
    QPainter p(&pm);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    p.scale(pxPerUnit, pxPerUnit);
    paintPage(p, b, page, m_spec);
    return pm;
}

bool BookPages::printTo(QPrinter *printer, const QVector<int> &pages, QString *error, bool a5Area, bool pictureZoom) const {
    if (!printer) {
        if (error) *error = QStringLiteral("no printer");
        return false;
    }
    if (!m_preview || m_preview->pageCount <= 0) {
        if (error) *error = QStringLiteral("nothing to print");
        return false;
    }
    if (pages.isEmpty()) {
        if (error) *error = QStringLiteral("no pages selected");
        return false;
    }
    // Print the very document shown in the preview, scaled to the printer page: pagination on
    // paper is identical to the preview and glyphs are emitted as vector text. `pages` holds
    // 0-based page indexes in print order, so a duplex pass can lay out fronts and backs
    // independently of the 1-based page range settings of the printer.
    const Built &b = *m_preview;
    // Print-time 5% zoom of picture-only books: the scale factor is fixed for this job and the
    // preview document it paints from is shared — text books are never zoomed.
    const qreal zoom = (pictureZoom && b.picturesOnly) ? 1.05 : 1.0;
    // The page is laid out on the full paper rect below, so the painter must cover the full page
    // too (otherwise it starts at the printable-area corner and clips the right and bottom edges).
    printer->setFullPage(true);
    QPainter p;
    if (!p.begin(printer)) {
        if (error) *error = QStringLiteral("could not start the print job");
        return false;
    }
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    QRectF paper = printer->pageLayout().fullRectPixels(printer->resolution());
    if (paper.width() <= 0.0 || paper.height() <= 0.0) {
        p.end();
        if (error) *error = QStringLiteral("the printer reported an empty page");
        return false;
    }
    // "Only an A5 area": the page is scaled into an A5 rectangle at the top-centre of the sheet (an A5
    // book page therefore prints at its exact size), leaving the rest of the sheet blank.
    if (a5Area) paper = a5AreaOnPaper(paper, printer->resolution() / 25.4);
    const qreal scale = qMin(paper.width() / b.pageW, paper.height() / b.pageH);
    const qreal offX = paper.left() + (paper.width() - b.pageW * scale) / 2.0;
    const qreal offY = paper.top() + (paper.height() - b.pageH * scale) / 2.0;
    int written = 0;
    for (int page : pages) {
        if (page < 0 || page >= b.pageCount) continue;
        if (written > 0 && !printer->newPage()) {
            p.end();
            if (error) *error = QStringLiteral("the printer stopped before page %1").arg(page + 1);
            return false;
        }
        p.save();
        p.translate(offX, offY);
        p.scale(scale, scale);
        paintPage(p, b, page, m_spec, zoom);
        p.restore();
        ++written;
    }
    p.end();
    if (written == 0) {
        if (error) *error = QStringLiteral("none of the selected pages exist in this book");
        return false;
    }
    return true;
}

QVector<int> BookPages::pagesMatchingRange(int first, int last) const {
    QVector<int> pages;
    if (!m_preview || m_preview->pageCount <= 0) return pages;
    const int a = qBound(0, qMin(first, last) - 1, m_preview->pageCount - 1);
    const int b = qBound(a, qMax(first, last) - 1, m_preview->pageCount - 1);
    for (int i = a; i <= b; ++i) pages.append(i);
    return pages;
}

bool BookPages::printTo(QPrinter *printer, QString *error) const {
    if (!printer) {
        if (error) *error = QStringLiteral("no printer");
        return false;
    }
    if (!m_preview || m_preview->pageCount <= 0) {
        if (error) *error = QStringLiteral("nothing to print");
        return false;
    }
    // Respect a page range picked in the print dialog; folio numbers keep their physical values.
    int first = 1;
    int last = m_preview->pageCount;
    if (printer->printRange() == QPrinter::PageRange) {
        first = qBound(1, printer->fromPage(), m_preview->pageCount);
        last = qBound(first, printer->toPage(), m_preview->pageCount);
    }
    return printTo(printer, pagesMatchingRange(first, last), error);
}

bool BookPages::savePdf(const QString &path, QString *error) const {
    if (!hasPages()) {
        if (error) *error = QStringLiteral("nothing to export");
        return false;
    }
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(path);
    printer.setResolution(600);
    printer.setPageSize(QPageSize(QSizeF(m_spec.pageWmm(), m_spec.pageHmm()), QPageSize::Millimeter));
    printer.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
    printer.setCreator(QStringLiteral("wide.print.book"));
    if (!printTo(&printer, error)) return false;
    const QFileInfo fi(path);
    if (!fi.exists() || fi.size() < 100) {
        if (error) *error = QStringLiteral("the PDF file was not written");
        return false;
    }
    return true;
}
