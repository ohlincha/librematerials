#include "link/thermallink.h"

#include "core/analysis.h"
#include "core/checks.h"
#include "core/runfile.h"
#include "core/simulate.h"
#include "core/tga.h"
#include "core/tgarules.h"

#include <QFileInfo>
#include <cmath>
#include <random>

namespace lm {
namespace {

TgaAtmosphere atmosphereOf(thermal::Atmosphere a) {
    switch (a) {
    case thermal::Atmosphere::Air: return TgaAtmosphere::Air;
    case thermal::Atmosphere::Inert: return TgaAtmosphere::Inert;
    case thermal::Atmosphere::Unknown: break;
    }
    return TgaAtmosphere::Unknown;
}

QString deg(double t) { return QStringLiteral("%1 °C").arg(t, 0, 'f', 0); }

Measurement fromRun(const thermal::Run &run, const thermal::TgaSettings &st) {
    Measurement m;
    m.file = run.path;
    m.technique = Technique::TGA;
    const thermal::TgaResult r = thermal::analyseTga(run, st);
    thermal::Findings f = thermal::checkRun(run, st.minSampleMg);
    f += thermal::checkTga(run, r, st);   // TGA only: a DSC finding in a combined run is not this evidence's concern

    TgaData d;
    if (r.ok && r.segment >= 0 && r.segment < run.segments.size()) {
        const thermal::Segment &g = run.segments[r.segment];
        d.atmosphere = atmosphereOf(g.atmosphere);
        d.fromT = g.tStart, d.toT = g.tEnd;
        // the amounts count in shares of the specimen as weighed: a run file may give % of the mass at a temperature (dry
        // mass); the evidence and the mass changes use the weighed basis, the conditions below show LibreThermal's numbers
        double kw = run.mass.isEmpty() ? NAN : r.refMass / run.mass.first();
        if (!(std::isfinite(kw) && kw > 0)) kw = 1;
        d.residuePct = kw * r.residuePct;
        for (const thermal::Step &s : r.steps) d.steps << TgaStepData{s.onset, s.peakT, s.endset, kw * s.lossPct};
        // the largest rise above the lowest mass before it (LibreThermal reports loss steps only)
        int lo = g.begin, from = -1, to = -1;
        double best = 0;
        for (int i = g.begin; i < g.end && i < r.massPct.size(); ++i) {
            if (r.massPct[i] < r.massPct[lo]) lo = i;
            if (r.massPct[i] - r.massPct[lo] > best) best = r.massPct[i] - r.massPct[lo], from = lo, to = i;
        }
        if (from >= 0 && kw * best >= kMinGainPct) {
            d.gainPct = kw * best;
            // where the rise reaches 5 %, half and 95 % of itself (the lowest and highest points lie in the noise)
            auto at = [&](double share) {
                for (int j = from; j <= to; ++j)
                    if (r.massPct[j] >= r.massPct[from] + share * best) return run.temp[j];
                return run.temp[to];
            };
            d.gainFromT = at(0.05), d.gainMidT = at(0.5), d.gainToT = at(0.95);
        }
        MassChanges &c = m.mass;
        c.atmosphere = d.atmosphere == TgaAtmosphere::Air ? QStringLiteral("air") : d.atmosphere == TgaAtmosphere::Inert ? QStringLiteral("inert") : QString();
        c.toT = d.toT, c.gain = d.gainPct, c.gainMidT = d.gainMidT, c.loss = 0;
        for (const TgaStepData &s : d.steps) (s.peak < 150 ? c.water : c.loss) += s.peak < 150 || (s.peak >= 200 && s.peak <= 650) ? s.lossPct : 0;
        c.net = d.residuePct - 100 + c.water;
        m.conditions << Field{QStringLiteral("atmosphere"), tgaAtmosphereName(d.atmosphere)}
                     << Field{QStringLiteral("heating"), std::isfinite(g.rate)
                                                             ? QStringLiteral("%1–%2 at %3 K/min").arg(deg(g.tStart), deg(g.tEnd)).arg(g.rate, 0, 'f', 1)
                                                             : QStringLiteral("%1–%2").arg(deg(g.tStart), deg(g.tEnd))};
        if (run.sampleMass > 0) m.conditions << Field{QStringLiteral("sample mass"), QStringLiteral("%1 mg").arg(run.sampleMass, 0, 'g', 3)};
        for (int k = 0; k < r.steps.size(); ++k) {
            const thermal::Step &s = r.steps[k];
            m.conditions << Field{QStringLiteral("step %1").arg(k + 1),
                                  QStringLiteral("onset %1, DTG peak %2, −%3 %").arg(deg(s.onset), deg(s.peakT)).arg(s.lossPct, 0, 'f', 1)};
        }
        if (d.gainPct > 0)
            m.conditions << Field{QStringLiteral("mass gain"), QStringLiteral("+%1 % (%2–%3)").arg(d.gainPct / kw, 0, 'f', 1).arg(deg(d.gainFromT), deg(d.gainToT))};
        m.conditions << Field{QStringLiteral("residue"), QStringLiteral("%1 % at %2").arg(r.residuePct, 0, 'f', 1).arg(deg(g.tEnd))};
    }
    QStringList stops, warnings;
    for (const thermal::Finding &x : f) {
        if (x.level == thermal::Finding::Stop) stops << x.text + QLatin1Char(' ') + x.advice;
        else if (x.level == thermal::Finding::Warning) warnings << x.text;
    }
    if (!stops.isEmpty()) {   // LibreThermal shows no number while a Stop stands: no evidence either
        m.weight = Weight::NotReportable;
        m.weightReason = stops.join(QLatin1Char(' '));
        m.redo = Redo::Remeasure;
        return m;
    }
    m.weight = warnings.isEmpty() ? Weight::Full : Weight::WithCare;
    m.weightReason = warnings.join(QLatin1Char(' '));
    m.evidence = tgaEvidence(d);
    return m;
}

double logistic(double T, double c, double w) { return 1 / (1 + std::exp(-(T - c) / w)); }

}  // namespace

bool measureTga(const QString &path, Measurement *out, QString *error, const QString &gas) {
    thermal::Run run;
    thermal::Settings s;
    if (thermal::isRunFile(path)) {
        if (!thermal::readRunFile(path, &run, &s, error)) return false;
    } else if (!thermal::readText(path, &run, error)) {
        return false;
    }
    if (!run.hasMass()) {
        if (error) *error = QStringLiteral("no mass column: a DSC run only. DSC adds no amounts yet; a TGA run does.");
        return false;
    }
    if (run.path.isEmpty()) run.path = path;
    if (!gas.isEmpty()) for (thermal::Segment &g : run.segments) g.atmosphere = gas == QLatin1String("air") ? thermal::Atmosphere::Air : thermal::Atmosphere::Inert;
    *out = fromRun(run, s.tga);
    out->mass.typed = !gas.isEmpty();
    if (out->mass.typed) for (Field &f : out->conditions) if (f.name == QLatin1String("atmosphere")) f.value += QStringLiteral(" (set by the user)");
    out->file = path;
    return true;
}

namespace {
struct Change { double centre, pct, width; };   // °C, % of the initial mass (> 0: loss, < 0: gain), K
// An invented run: 5 min at 30 °C, 10 K/min to 800 °C, 10 mg, 1 point/s, blank subtracted; not literature values
Measurement example(const QString &name, const QVector<Change> &changes, thermal::Atmosphere atmosphere, unsigned seed, double end = 800) {
    thermal::Run run;
    run.name = name;
    run.format = QStringLiteral("simulated");
    run.sampleMass = 10.0;
    run.blankCorrected = thermal::Stated::Yes;
    std::mt19937 rng(seed);
    std::normal_distribution<double> mNoise(0, 0.0015), tNoise(0, 0.02);
    const double hold = 300, rate = 10.0 / 60, T0 = 30, T1 = end;
    for (double t = 0; t <= hold + (T1 - T0) / rate + 1e-9; t += 1) {
        const double T = t < hold ? T0 : T0 + (t - hold) * rate;
        double frac = 1;
        for (const Change &c : changes) frac -= c.pct / 100 * logistic(T, c.centre, c.width);
        run.time << t;
        run.temp << T + tNoise(rng);
        run.mass << run.sampleMass * frac + mNoise(rng);
    }
    thermal::detectSegments(&run);
    for (thermal::Segment &g : run.segments) g.atmosphere = atmosphere;
    Measurement m = fromRun(run, {});
    m.conditions.prepend(Field{QStringLiteral("source"), QStringLiteral("example (synthetic run, illustrative)")});
    return m;
}
}  // namespace

Measurement measureTgaExampleInert() {
    return example(QStringLiteral("Example: electrode in N₂"), {{100, 1.5, 8}, {465, 4.0, 10}}, thermal::Atmosphere::Inert, 1);
}

// of the example's electrode, to 900 °C: water 1.5; the gain of the LiFePO₄; binder and carbon black, then graphite burn
Measurement measureTgaExampleAir() {
    return example(QStringLiteral("Example: electrode in air"), {{100, 1.5, 8}, {330, -3.9, 12}, {500, 10.5, 14}, {740, 7.0, 16}}, thermal::Atmosphere::Air, 4, 900);
}

Measurement measureTgaExampleCycled() {
    return example(QStringLiteral("Example: electrode after 100 cycles in N₂"), {{100, 1.2, 8}, {465, 4.1, 10}}, thermal::Atmosphere::Inert, 3);
}

}  // namespace lm
