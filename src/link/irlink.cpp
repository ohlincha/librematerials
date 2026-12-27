#include "link/irlink.h"

#include "core/bands.h"
#include "core/processing.h"
#include "core/spectrum.h"

#include <QFileInfo>
#include <cmath>

namespace lm {

bool measureIr(const QString &path, Measurement *out, QString *error) {
    ir::Spectrum s;
    const QString ext = QFileInfo(path).suffix().toLower();
    bool ok = false;
    if (ext == QLatin1String("jdx") || ext == QLatin1String("dx") || ext == QLatin1String("jcamp")) ok = ir::readJcamp(path, &s, error);
    else if (ext == QLatin1String("csv") || ext == QLatin1String("txt") || ext == QLatin1String("dpt")) ok = ir::readCsv(path, &s, error);
    else ok = ir::readSpecFileSpectrum(path, &s, error);
    if (!ok) return false;
    if (s.ordinate == ir::kSingleChannel) {
        if (error) *error = QStringLiteral("a single channel, not a spectrum of the sample");
        return false;
    }
    ir::Processing pr;
    pr.peaks = true;
    QVector<ir::Peak> peaks;
    ir::process(s, pr, &peaks);
    QVector<double> at;
    for (const ir::Peak &p : peaks) at << p.x;
    double lo = INFINITY, hi = -INFINITY;
    for (double x : s.x) lo = std::min(lo, x), hi = std::max(hi, x);
    Measurement m;
    m.file = path;
    m.technique = Technique::IR;
    m.weight = Weight::NotChecked;
    m.conditions << Field{QStringLiteral("ordinate"), s.ordinate}
                 << Field{QStringLiteral("range (cm⁻¹)"), std::isfinite(lo) ? QStringLiteral("%1–%2").arg(lo, 0, 'f', 0).arg(hi, 0, 'f', 0) : kNotStated}
                 << Field{QStringLiteral("bands found"), QString::number(at.size())};
    m.evidence = bandEvidence(Technique::IR, at, lo, hi);
    *out = m;
    return true;
}

}  // namespace lm
