#include "link/cyclelink.h"

#include "core/cycling.h"
#include "core/neware.h"

#include <cmath>

namespace lm {

bool measureCycling(const QString &path, Measurement *out, QString *error) {
    echem::CyclingInput in;
    if (!echem::readNeware(path, &in.data, error)) return false;
    echem::CyclingDetail d;
    const echem::Result r = echem::cycling(in, &d);
    Measurement m;
    m.file = path;
    m.technique = Technique::Cycling;
    if (in.data.started.isValid()) m.date = in.data.started.date().toString(Qt::ISODate);
    QStringList care;
    m.weight = Weight::Full;
    for (const echem::Finding &f : r.findings) {
        if (f.level == echem::Finding::Stop) {
            m.weight = Weight::NotReportable;
            m.weightReason = f.text;
            break;
        }
        if (f.level == echem::Finding::Warning) m.weight = Weight::WithCare, care << f.text;
    }
    if (m.weight == Weight::WithCare) m.weightReason = care.join(QLatin1Char(' '));
    QVector<const echem::CycleRow *> done;
    for (const echem::CycleRow &c : d.rows) if (c.complete) done << &c;
    if (!done.isEmpty() && m.weight != Weight::NotReportable) {
        // the capacity that comes back out in each cycle (the second half), as LibreCycler counts it
        auto cap = [&](const echem::CycleRow *c) {
            const double q = d.chargeFirst ? c->qDischarge : c->qCharge;   // one direction throughout
            return d.massG > 0 ? QStringLiteral("%1 mAh/g").arg(q * 1000 / d.massG, 0, 'f', 0) : QStringLiteral("%1 mAh").arg(q * 1000, 0, 'g', 3);
        };
        QStringList s{QStringLiteral("%1 cycle%2").arg(done.size()).arg(done.size() == 1 ? "" : "s")};
        s << QStringLiteral("%1 capacity %2").arg(d.chargeFirst ? QStringLiteral("discharge") : QStringLiteral("charge"), cap(done.first())) + (done.size() > 1 ? QStringLiteral(" → %1").arg(cap(done.last())) : QString());
        if (done.size() > 1 && std::isfinite(done.last()->ce)) s << QStringLiteral("coulombic efficiency %1 %").arg(done.last()->ce * 100, 0, 'f', 1);
        m.summary = s.join(QStringLiteral(", "));
        if (!d.rateLevels.isEmpty() && d.rateLevels.size() > 1) m.conditions << Field{QStringLiteral("rate test"), QStringLiteral("%1 currents").arg(d.rateLevels.size())};
        if (d.massG > 0) m.conditions << Field{QStringLiteral("active mass"), QStringLiteral("%1 mg").arg(d.massG * 1000, 0, 'g', 4)};
        else m.conditions << Field{QStringLiteral("active mass"), kNotStated};
        double lo = INFINITY, hi = -INFINITY;
        for (double v : in.data.v) if (std::isfinite(v)) lo = std::min(lo, v), hi = std::max(hi, v);
        if (hi > lo) m.conditions << Field{QStringLiteral("voltage"), QStringLiteral("%1–%2 V").arg(lo, 0, 'f', 2).arg(hi, 0, 'f', 2)};
    }
    *out = m;
    return true;
}

}  // namespace lm
