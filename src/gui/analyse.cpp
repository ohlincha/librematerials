#include "gui/analyse.h"

#include "core/filing.h"
#include "link/codlink.h"
#include "link/cyclelink.h"
#include "link/edslink.h"
#include "link/irlink.h"
#include "link/ramanlink.h"
#include "link/thermallink.h"
#include "link/xpslink.h"
#include "link/xrdlink.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>

using namespace lm;

QString xrdReferenceFolder() { return QSettings().value(QStringLiteral("xrd/references")).toString(); }

static QStringList g_structures;
void setSampleStructures(const QStringList &files) { g_structures = files; }

QStringList xrdReferences() {
    const QString d = xrdReferenceFolder();
    QStringList l = g_structures + fetchedStructures();
    if (!d.isEmpty())
        for (const QFileInfo &f : QDir(d).entryInfoList({"*.cif", "*.dif", "*.txt", "*.csv"}, QDir::Files, QDir::Name)) l << f.absoluteFilePath();
    return l.mid(0, 500);
}

QVector<Measurement> analyseXps(const QStringList &files, const QHash<QString, QStringList> &sidecars) {
    QStringList errs, left = files;
    QVector<Measurement> out;
    for (Measurement m : measureXps(files, &errs)) {
        // the sample's file is the workbook's name, or the regions' common beginning
        const QString name = QFileInfo(m.file).fileName();
        QStringList mine;
        for (const QString &f : left) if (QFileInfo(f).fileName() == name) mine << f;
        if (mine.isEmpty())
            for (const QString &f : left) if (!name.isEmpty() && QFileInfo(f).fileName().startsWith(name + QLatin1Char('_'))) mine << f;
        for (const QString &f : mine) left.removeAll(f);
        m.technique = Technique::XPS;
        m.part = name;
        m.file = mine.isEmpty() ? m.file : mine.takeFirst();
        m.sidecars = mine;
        out << m;
    }
    for (const QString &f : left) {   // a table, a survey on its own, a picture
        Measurement m;
        m.technique = Technique::XPS;
        m.file = f;
        for (const QString &e : errs) if (e.contains(QFileInfo(f).fileName())) m.weightReason = QStringLiteral("Not read: ") + e.section(QStringLiteral(": "), 1);
        out << m;
    }
    for (Measurement &m : out) {
        QStringList more = sidecars.value(m.file);
        for (const QString &f : m.sidecars) more << sidecars.value(f);
        for (const QString &f : more) if (!m.sidecars.contains(f)) m.sidecars << f;
    }
    return out;
}

const Measurement *sameSample(const QVector<Measurement> &got, const Measurement &old) {
    const Measurement *mine = nullptr;
    for (const Measurement &g : got) if (g.part == old.part && (!mine || g.file == old.file)) mine = &g;
    // an unnamed result is replaced only by an unnamed one, unless it had nothing yet: a name now may be another sample
    const bool had = hasResult(old);
    if (!mine && got.size() == 1 && old.part.isEmpty() && (!had || got.first().part.isEmpty())) mine = &got.first();
    return mine;
}

QVector<Measurement> analyseFile(const QString &path, Technique technique, const QStringList &sidecars, const QString &gas) {
    if (technique != Technique::EDS && path.endsWith(QLatin1String(".txt"), Qt::CaseInsensitive) && isEmsaFile(path)) technique = Technique::EDS;
    QVector<Measurement> got;
    QString err;
    Measurement x;
    if (technique == Technique::XPS) {
        got = analyseXps({path}, {{path, sidecars}});
    } else if (technique == Technique::EDS) {
        got = measureEds(path, &err);
    } else if (technique == Technique::XRD     ? measureXrd(path, xrdReferences(), &x, &err)
               : technique == Technique::IR    ? measureIr(path, &x, &err)
               : technique == Technique::Raman ? measureRaman(path, sidecars, &x, &err)
               : technique == Technique::TGA   ? measureTga(path, &x, &err, gas)
               : technique == Technique::Cycling ? measureCycling(path, &x, &err)
                                               : false) {
        got << x;
    }
    // a .dta that no reader took: said plainly when it is not a Gamry file (a missing or unreadable file keeps its own reason)
    if (got.isEmpty() && QFileInfo(path).suffix().compare(QLatin1String("dta"), Qt::CaseInsensitive) == 0 && QFileInfo(path).isReadable()
        && !isGamryDta(path)) {
        x = Measurement();
        x.weightReason = QStringLiteral("Not read: ") + QString::fromUtf8(kNotGamry);
        got = {x};
    }
    if (got.isEmpty()) {
        x = Measurement();
        static const QStringList pictures{"tif", "tiff", "png", "jpg", "jpeg", "bmp", "gif"};
        if (pictures.contains(QFileInfo(path).suffix().toLower())) x.weightReason = QStringLiteral("Picture");
        else if (!err.isEmpty()) x.weightReason = QStringLiteral("Not read: ") + err;
        got << x;
    }
    for (Measurement &m : got) {
        m.technique = technique;
        m.file = path;
        if (technique != Technique::XPS) m.sidecars = sidecars;
    }
    return got;
}
