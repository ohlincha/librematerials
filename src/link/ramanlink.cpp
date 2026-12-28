#include "link/ramanlink.h"

#include "core/bands.h"
#include "core/carbon.h"
#include "core/errors.h"
#include "core/fileio.h"
#include "core/peaks.h"
#include "core/processing.h"

#include <QFileInfo>
#include <algorithm>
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
        // every spectrum of a series or map is looked at; a compound counts where any spectrum shows it, and how many do is said
        constexpr size_t kMost = 500;   // a large map: the first 500, said plainly
        const size_t n = std::min(all.size(), kMost);
        QVector<Evidence> merged;
        QVector<int> times;   // per merged entry: spectra with this verdict
        int used = 0;
        double lo = NAN, hi = NAN;
        QString idig;
        for (size_t k = 0; k < n; ++k) {
            lr::fileio::DataSpectrum &s = all[k].sorted();
            if (s.x.size() < 32) continue;
            ++used;
            if (!std::isfinite(lo)) lo = s.x.front(), hi = s.x.back();
            const lr::Vec base = lr::processing::baseline(s.x, s.y, QStringLiteral("als"), 5.0);
            lr::Vec y(s.y.size());
            for (size_t i = 0; i < y.size(); ++i) y[i] = s.y[i] - base[i];
            QVector<double> at;
            for (const lr::peaks::Peak &p : lr::peaks::pick(s.x, y, 5.0)) at << p.position;
            for (const Evidence &e : bandEvidence(Technique::Raman, at, s.x.front(), s.x.back())) {
                int q = -1;
                for (int r = 0; r < merged.size(); ++r) if (merged[r].compound == e.compound) q = r;
                if (q < 0) merged << e, times << 1;
                else if (int(e.seen) < int(merged[q].seen)) merged[q] = e, times[q] = 1;   // the stronger finding
                else if (e.seen == merged[q].seen) ++times[q];
                if (e.compound == QLatin1String("C") && e.seen == Seen::Present && idig.isEmpty()) {
                    try {   // D/G fit on the baseline-corrected spectrum, the first that shows carbon
                        const lr::carbon::Result c = lr::carbon::analyse(s.x, y);
                        if (std::isfinite(c.idigArea) && c.idigArea > 0)
                            idig = QStringLiteral("%1 ± %2").arg(c.idigArea, 0, 'f', 2).arg(c.idigAreaErr, 0, 'f', 2) + (n > 1 ? QStringLiteral(" (spectrum %1)").arg(k + 1) : QString());
                    } catch (const lr::Error &) {   // no fit: the bands still count
                    }
                }
            }
        }
        if (used == 0) {
            if (error) *error = QStringLiteral("too few points for a spectrum");
            return false;
        }
        if (used > 1)
            for (int r = 0; r < merged.size(); ++r) merged[r].detail += QStringLiteral(" (in %1 of %2 spectra)").arg(times[r]).arg(used);

        Measurement m;
        m.file = path;
        m.technique = Technique::Raman;
        m.weight = Weight::NotChecked;
        if (file != path) m.conditions << Field{QStringLiteral("read from"), QFileInfo(file).fileName()};
        if (all.size() > 1)
            m.conditions << Field{QStringLiteral("spectra"), all.size() > n ? QStringLiteral("%1 of %2 used: the first %1; the rest are left out").arg(n).arg(all.size())
                                                                            : QStringLiteral("%1, all used").arg(used)};
        m.conditions << Field{QStringLiteral("range (cm⁻¹)"), QStringLiteral("%1–%2").arg(lo, 0, 'f', 0).arg(hi, 0, 'f', 0)};
        if (!idig.isEmpty()) m.conditions << Field{QStringLiteral("I_D/I_G (area)"), idig};
        m.evidence = merged;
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
