#include "core/importer.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <algorithm>

namespace lm {

bool naturalLess(const QString &a, const QString &b) {   // QCollator's numeric mode depends on the platform
    int i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].isDigit() && b[j].isDigit()) {
            while (i < a.size() && a[i] == QLatin1Char('0')) ++i;
            while (j < b.size() && b[j] == QLatin1Char('0')) ++j;
            int m = i, n = j;
            while (m < a.size() && a[m].isDigit()) ++m;
            while (n < b.size() && b[n].isDigit()) ++n;
            if (m - i != n - j) return m - i < n - j;
            if (const int c = a.mid(i, m - i).compare(b.mid(j, n - j)); c != 0) return c < 0;
            i = m, j = n;
        } else {
            const QChar x = a[i].toLower(), y = b[j].toLower();
            if (x != y) return x < y;
            ++i, ++j;
        }
    }
    const int left = int(a.size()) - i, right = int(b.size()) - j;
    return left != right ? left < right : a < b;   // "a 01" and "a 1": still a strict order
}

QString folderSampleName(const QString &folder) {
    const QDir d(QDir(folder).absolutePath());
    QString p = d.absolutePath();
    while (namesOnlyTechnique(QFileInfo(p).fileName()) && !QFileInfo(QFileInfo(p).path()).fileName().isEmpty()) p = QFileInfo(p).path();
    return QFileInfo(p).fileName().isEmpty() ? QStringLiteral("sample") : QFileInfo(p).fileName();
}

namespace {
// Each row's sample from its folder. Two folders of one name ("A/cycled", "B/cycled") are two samples: they get the
// folder above in front.
void nameSamples(QVector<ImportRow> &rows, const QString &top) {
    auto above = [](const QString &rel) { return rel.contains(QLatin1Char('/')) ? rel.section(QLatin1Char('/'), 0, -2) : QString(); };
    auto isNote = [](const ImportRow &r) {   // a file of unknown method (.xy, .txt ...) counts as a measurement
        static const QSet<QString> notes{"doc", "docx", "odt", "rtf", "pdf", "ppt", "pptx", "md", "htm", "html", "jpg", "jpeg", "png", "bmp", "gif", "log", "ini"};
        return r.technique == Technique::Other && notes.contains(QFileInfo(r.relative).suffix().toLower());
    };
    QStringList folder;   // of each row, below the chosen one; "": the chosen one
    QSet<QString> measured;
    for (const ImportRow &r : rows) {
        QString d = above(r.relative);
        const QString fn = QFileInfo(r.relative).fileName();
        if (r.technique == Technique::NMR && (fn == QLatin1String("fid") || fn == QLatin1String("ser"))) d = above(d);   // the experiment's own folder ("10")
        while (!d.isEmpty() && namesOnlyTechnique(d.section(QLatin1Char('/'), -1))) d = above(d);
        folder << d;
        if (!isNote(r)) measured << d;
    }
    for (int i = 0; i < rows.size(); ++i) {   // notes and the like go with the measurements next to them or above
        if (!isNote(rows[i])) continue;
        for (QString d = folder[i]; !d.isEmpty(); d = above(d))   // not into the chosen folder: that is no one's sample
            if (measured.contains(d)) { folder[i] = d; break; }
    }
    QHash<QString, QString> name;   // folder -> sample
    for (const QString &d : folder) name.insert(d, d.isEmpty() ? folderSampleName(top) : d.section(QLatin1Char('/'), -1));
    for (int depth = 2;; ++depth) {
        QHash<QString, int> count;
        for (const QString &n : name) ++count[n.toLower()];
        bool changed = false;
        for (auto it = name.begin(); it != name.end(); ++it) {
            if (count[it.value().toLower()] < 2 || it.key().count(QLatin1Char('/')) + 1 < depth) continue;
            it.value() = it.key().section(QLatin1Char('/'), -depth).replace(QLatin1String("/"), QLatin1String(", "));
            changed = true;
        }
        if (!changed) break;
    }
    for (int i = 0; i < rows.size(); ++i) rows[i].stage = name[folder[i]];
}
}  // namespace

QVector<ImportRow> scanFolder(const QString &folder, int maxFiles, bool *truncated) {
    QVector<ImportRow> rows;
    const QDir root(QDir(folder).absolutePath());   // no trailing slash, not relative
    const QString top = root.absolutePath();
    QDirIterator it(top, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    if (truncated) *truncated = false;
    while (it.hasNext()) {
        const QString p = it.next();
        const QString rel = root.relativeFilePath(p);
        if (rel.startsWith(QLatin1Char('.')) || rel.contains(QLatin1String("/."))) continue;
        const QString fn = QFileInfo(rel).fileName();
        if (fn.endsWith(QLatin1String(".lmproj"), Qt::CaseInsensitive) || fn.endsWith(QLatin1String(".lmsample"), Qt::CaseInsensitive) || fn.startsWith(QLatin1String("~$"))
            || fn.compare(QLatin1String("Thumbs.db"), Qt::CaseInsensitive) == 0 || fn.compare(QLatin1String("desktop.ini"), Qt::CaseInsensitive) == 0) continue;
        if (rows.size() >= maxFiles) {
            if (truncated) *truncated = true;
            break;
        }
        ImportRow r;
        r.path = p;
        r.relative = rel;
        r.suggestion = suggestFilingFor(p, rel);
        r.technique = r.suggestion.technique;
        rows << r;
    }
    std::sort(rows.begin(), rows.end(), [](const ImportRow &a, const ImportRow &b) { return naturalLess(a.relative, b.relative); });
    {   // an NMR experiment is a folder (fid or ser, acqus, pdata/...), an AZtec project a file with a data folder: one row, the rest goes with it
        QHash<QString, int> exp;   // experiment folder -> its row in rows
        for (int i = 0; i < rows.size(); ++i) {
            const QFileInfo f(rows[i].path);
            if (f.suffix().compare(QLatin1String("oip"), Qt::CaseInsensitive) == 0 && QFileInfo(f.absolutePath() + QStringLiteral("/data")).isDir()) exp.insert(f.absolutePath() + QStringLiteral("/data"), i);   // AZtec: images and maps in data/
            if ((f.fileName() == QLatin1String("fid") || f.fileName() == QLatin1String("ser")) && QFileInfo::exists(f.absolutePath() + QStringLiteral("/acqus")) && !exp.contains(f.absolutePath()))
                exp.insert(f.absolutePath(), i);
        }
        if (!exp.isEmpty()) {
            QVector<bool> drop(rows.size(), false);
            for (int i = 0; i < rows.size(); ++i)
                for (QString d = QFileInfo(rows[i].path).absolutePath(); d.size() >= top.size(); d = QFileInfo(d).path()) {
                    const auto e = exp.constFind(d);
                    if (e != exp.constEnd()) {
                        if (*e != i) rows[*e].sidecars << rows[i].path, drop[i] = true;
                        else rows[i].technique = rows[i].suggestion.technique = QFileInfo(rows[i].path).suffix().compare(QLatin1String("oip"), Qt::CaseInsensitive) == 0 ? Technique::EDS : Technique::NMR;
                        break;
                    }
                    if (d == QFileInfo(d).path()) break;
                }
            QVector<ImportRow> keep;
            for (int i = 0; i < rows.size(); ++i) if (!drop[i]) keep << rows[i];
            rows = keep;
        }
    }
    {   // the same scan exported in several formats (name.brml, .raw, .xy ...): one row, the richest format first
        static const QStringList order{"brml", "xrdml", "raw", "ras", "xy", "mdi", "uxd", "csv", "txt"};
        QHash<QString, int> best;
        QVector<bool> drop(rows.size(), false);
        auto rank = [&](int i) { return int(order.indexOf(QFileInfo(rows[i].path).suffix().toLower())); };
        for (int i = 0; i < rows.size(); ++i) {
            if (rows[i].technique != Technique::XRD || rank(i) < 0) continue;
            const QFileInfo f(rows[i].path);
            const QString k = (f.absolutePath() + QLatin1Char('/') + f.completeBaseName()).toLower();
            const auto b = best.constFind(k);
            if (b == best.constEnd()) { best.insert(k, i); continue; }
            const int keep = rank(i) < rank(*b) ? i : *b, other = keep == i ? *b : i;
            rows[keep].sidecars << rows[other].path << rows[other].sidecars;
            rows[other].sidecars.clear();
            drop[other] = true;
            best[k] = keep;
        }
        QVector<ImportRow> left;
        for (int i = 0; i < rows.size(); ++i) if (!drop[i]) left << rows[i];
        rows = left;
    }
    // sidecars: a picture or text file with the same name as a data file in the same folder
    static const QStringList sideExt{"txt", "jpg", "jpeg", "png", "bmp", "tif", "tiff", "log", "ini"};
    QHash<QString, int> mainOf;   // folder/stem -> row: a data file, or else a text file with pictures of the same name
    auto stemOf = [&](int i) { const QFileInfo f(rows[i].relative); return QString(f.path() + QLatin1Char('/') + f.completeBaseName().toLower()); };
    for (int i = 0; i < rows.size(); ++i)
        if (!sideExt.contains(QFileInfo(rows[i].relative).suffix().toLower())) mainOf.insert(stemOf(i), i);
    for (int i = 0; i < rows.size(); ++i)
        if (QFileInfo(rows[i].relative).suffix().toLower() == QLatin1String("txt") && !mainOf.contains(stemOf(i))) mainOf.insert(stemOf(i), i);
    // a text file whose content shows another method (an EMSA EDS export beside an XRD scan) is a measurement of its own
    auto ownMeasurement = [&](int i, int m) { return rows[i].suggestion.techniqueFromContent && rows[i].technique != Technique::Other && rows[i].technique != rows[m].technique; };
    QVector<ImportRow> out;
    QVector<int> index(rows.size(), -1);
    for (int i = 0; i < rows.size(); ++i) {
        const QFileInfo f(rows[i].relative);
        if (sideExt.contains(f.suffix().toLower())) {
            const int m = mainOf.value(f.path() + QLatin1Char('/') + f.completeBaseName().toLower(), -1);
            if (m >= 0 && m != i && !ownMeasurement(i, m)) continue;   // attached below
        }
        index[i] = out.size();
        out << rows[i];
    }
    for (int i = 0; i < rows.size(); ++i) {
        const QFileInfo f(rows[i].relative);
        if (!sideExt.contains(f.suffix().toLower())) continue;
        const int m = mainOf.value(f.path() + QLatin1Char('/') + f.completeBaseName().toLower(), -1);
        if (m >= 0 && m != i && index[m] >= 0 && !ownMeasurement(i, m)) out[index[m]].sidecars << rows[i].path;
    }
    nameSamples(out, top);
    return out;
}

QStringList importStages(const QVector<ImportRow> &rows) {
    QStringList out;
    for (const ImportRow &r : rows)
        if (const QString s = r.stage.trimmed(); !s.isEmpty() && !out.contains(s)) out << s;
    std::sort(out.begin(), out.end(), naturalLess);
    return out;
}

}  // namespace lm
