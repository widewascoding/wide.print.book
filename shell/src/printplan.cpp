#include "printplan.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>

bool parsePageList(const QString &text, int pageCount, QVector<int> *pages, QString *error) {
    if (pages) pages->clear();
    auto fail = [&](const QString &message) {
        if (error) *error = message;
        return false;
    };
    QString s = text.trimmed();
    if (s.isEmpty()) return true;
    // Tolerate en/em dashes, semicolons and blanks around the dash ("1 - 3" == "1-3").
    s.replace(QChar(0x2013), QLatin1Char('-'));
    s.replace(QChar(0x2014), QLatin1Char('-'));
    s.replace(QLatin1Char(';'), QLatin1Char(','));
    s.replace(QRegularExpression(QStringLiteral("\\s*-\\s*")), QStringLiteral("-"));
    const QStringList items = s.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts);
    static const QRegularExpression token(QStringLiteral("^(\\d+)(?:-(\\d*))?$"));
    QSet<int> seen;
    for (const QString &item : items) {
        const QRegularExpressionMatch m = token.match(item);
        if (!m.hasMatch()) return fail(QStringLiteral("“%1” is not a page number or a range like 1-3").arg(item));
        bool ok = false;
        const int start = m.captured(1).toInt(&ok);
        if (!ok || start < 1) return fail(QStringLiteral("page numbers start at 1 (got “%1”)").arg(item));
        const bool isRange = m.captured(2).length() > 0 || item.endsWith(QLatin1Char('-'));
        int end = start;
        if (isRange) {
            const QString endText = m.captured(2);
            if (endText.isEmpty()) {
                end = pageCount;
            } else {
                end = endText.toInt(&ok);
                if (!ok || end < 1) return fail(QStringLiteral("page numbers start at 1 (got “%1”)").arg(item));
                if (end < start) return fail(QStringLiteral("range %1 runs backwards").arg(item));
            }
        }
        if (pageCount <= 0 || start > pageCount || end > pageCount) {
            const QString what = isRange ? QStringLiteral("range “%1”").arg(item) : QStringLiteral("page %1").arg(start);
            return fail(pageCount <= 0 ? QStringLiteral("%1: this book has no pages").arg(what)
                                       : QStringLiteral("%1 is outside this book (1-%2)").arg(what).arg(pageCount));
        }
        for (int p = start; p <= end; ++p) seen.insert(p);
    }
    if (pages) {
        pages->reserve(seen.size());
        for (int p : seen) pages->append(p);
        std::sort(pages->begin(), pages->end());
    }
    return true;
}

QString formatPageList(const QVector<int> &pages) {
    if (pages.isEmpty()) return QString();
    QVector<int> sorted = pages;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    QStringList parts;
    auto flush = [&](int a, int b) {
        parts << (b > a ? QStringLiteral("%1-%2").arg(a).arg(b) : QString::number(a));
    };
    int start = sorted.first();
    int prev = start;
    for (int i = 1; i < sorted.size(); ++i) {
        if (sorted.at(i) == prev + 1) {
            prev = sorted.at(i);
            continue;
        }
        flush(start, prev);
        start = prev = sorted.at(i);
    }
    flush(start, prev);
    return parts.join(QStringLiteral(", "));
}

QVector<int> selectPrintPages(int pageCount, PageParity parity, const QVector<int> &only, const QVector<int> &excluded) {
    QVector<int> out;
    for (int p = 1; p <= pageCount; ++p) {
        if (!only.isEmpty() && !only.contains(p)) continue;
        if (parity == PageParity::Odd && p % 2 == 0) continue;
        if (parity == PageParity::Even && p % 2 == 1) continue;
        if (excluded.contains(p)) continue;
        out.append(p);
    }
    return out;
}

DuplexSplit splitForDuplex(const QVector<int> &pages) {
    DuplexSplit split;
    for (int i = 0; i < pages.size(); ++i) {
        if (i % 2 == 0) split.front.append(pages.at(i));
        else split.back.append(pages.at(i));
    }
    return split;
}

QString parityKey(PageParity parity) {
    switch (parity) {
    case PageParity::Odd: return QStringLiteral("odd");
    case PageParity::Even: return QStringLiteral("even");
    case PageParity::All: break;
    }
    return QStringLiteral("all");
}

PageParity parityFromKey(const QString &key) {
    if (key == QLatin1String("odd")) return PageParity::Odd;
    if (key == QLatin1String("even")) return PageParity::Even;
    return PageParity::All;
}

QString parityLabel(PageParity parity) {
    switch (parity) {
    case PageParity::Odd: return QStringLiteral("odd pages only");
    case PageParity::Even: return QStringLiteral("even pages only");
    case PageParity::All: break;
    }
    return QStringLiteral("all pages");
}

QString describePrintRun(const QVector<int> &pages, PageParity parity) {
    if (pages.isEmpty()) return QStringLiteral("No pages selected.");
    return QStringLiteral("%1 page(s) selected (%2): %3").arg(pages.size()).arg(parityLabel(parity), formatPageList(pages));
}

QRectF pictureRectOnPaper(const QSizeF &imageSize, const QRectF &paper, bool fillSheet) {
    if (imageSize.isEmpty() || paper.isEmpty()) return QRectF();
    const QSizeF sized = imageSize.scaled(paper.size(), fillSheet ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio);
    return QRectF(paper.x() + (paper.width() - sized.width()) / 2.0, paper.y() + (paper.height() - sized.height()) / 2.0, sized.width(), sized.height());
}

QRectF a5AreaOnPaper(const QRectF &paper, qreal mm) {
    if (paper.isEmpty() || mm <= 0.0) return QRectF();
    QSizeF a5(148.0 * mm, 210.0 * mm);
    if (paper.width() > paper.height()) a5.transpose(); // a landscape sheet gets a landscape A5 area
    // Top-centre: centred left to right, flush with the top edge of the sheet. Whatever is left
    // of the sheet stays blank below the A5 area (and at the sides on wide sheets).
    const QRectF area(paper.x() + (paper.width() - a5.width()) / 2.0, paper.y(), a5.width(), a5.height());
    return area.intersected(paper);
}
