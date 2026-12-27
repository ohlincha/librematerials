#include "link/ramanlink.h"

#include "core/bands.h"
#include "core/carbon.h"
#include "core/errors.h"
#include "core/fileio.h"
#include "core/peaks.h"
#include "core/processing.h"

#include <QFileInfo>
#include <cmath>

namespace lm {

bool measureRaman(const QString &path, const QStringList &sidecars, Measurement *out, QString *error) {
    QString file = path;
    if (QFileInfo(path).suffix().compare(QLatin1String("wdf"), Qt::CaseInsensitive) == 0) {
        file.clear();
        for (const QString &s : sidecars)
            if (QFileInfo(s).suffix().compare(QLatin1String("txt"), Qt::CaseInsensitive) == 0) file = s;
        if (file.isEmpty()) {
            if (error) *error = QStringLiteral(".wdf is read through its text export (same name, .txt), and there is none");
            return false;
        }
    }
    try {
        std::vector<lr::fileio::DataSpectrum> all = lr::fileio::read(file);
        if (all.empty()) {
            if (error) *error = QStringLiteral("no spectrum in the file");
            return false;
        }
        lr::fileio::DataSpectrum &s = all.front().sorted();
        if (s.x.size() < 32) {
            if (error) *error = QStringLiteral("too few points for a spectrum");
            return false;
        }
        const double lo = s.x.front(), hi = s.x.back();
        const lr::Vec base = lr::processing::baseline(s.x, s.y, QStringLiteral("als"), 5.0);
        lr::Vec y(s.y.size());
        for (size_t i = 0; i < y.size(); ++i) y[i] = s.y[i] - base[i];
        QVector<double> at;
        for (const lr::peaks::Peak &p : lr::peaks::pick(s.x, y, 5.0)) at << p.position;

        Measurement m;
        m.file = path;
        m.technique = Technique::Raman;
        m.weight = Weight::NotChecked;
        if (file != path) m.conditions << Field{QStringLiteral("read from"), QFileInfo(file).fileName()};
        m.conditions << Field{QStringLiteral("range (cm⁻¹)"), QStringLiteral("%1–%2").arg(lo, 0, 'f', 0).arg(hi, 0, 'f', 0)}
                     << Field{QStringLiteral("bands found"), QString::number(at.size())};
        m.evidence = bandEvidence(Technique::Raman, at, lo, hi);
        for (const Evidence &e : m.evidence)
            if (e.compound == QLatin1String("C") && e.seen == Seen::Present) {
                try {   // D/G fit on the baseline-corrected spectrum
                    const lr::carbon::Result c = lr::carbon::analyse(s.x, y);
                    if (std::isfinite(c.idigArea) && c.idigArea > 0)
                        m.conditions << Field{QStringLiteral("I_D/I_G (area)"), QStringLiteral("%1 ± %2").arg(c.idigArea, 0, 'f', 2).arg(c.idigAreaErr, 0, 'f', 2)};
                } catch (const lr::Error &) {   // no fit: the bands still count
                }
            }
        *out = m;
        return true;
    } catch (const lr::Error &e) {
        if (error) *error = QString::fromStdString(e.what());
        return false;
    } catch (const std::exception &e) {
        if (error) *error = QString::fromStdString(e.what());
        return false;
    }
}

}  // namespace lm
