#include "link/xrdlink.h"
#include "core/formula.h"

#include "core/noise.h"
#include "core/peaks.h"
#include "core/phase.h"
#include "core/report.h"
#include "core/scan.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

static void initPrivatePhases() { Q_INIT_RESOURCE(lmphases); }   // a static library: register its resources

namespace lm {

namespace {
// LibreXRD's standards, the battery materials of this program (resources/references/phases), then the user's own of LibreXRD.
// The user's folder may hold the same files: each only once.
const QVector<xrd::Phase> &references() {
    static const QVector<xrd::Phase> all = [] {
        initPrivatePhases();
        const QVector<xrd::Phase> own = xrd::builtInPhases();   // first: the call registers :/phases
        QVector<xrd::Phase> v = xrd::phasesIn(QStringLiteral(":/phases")) + xrd::phasesIn(QStringLiteral(":/lm-phases"));
        for (const xrd::Phase &p : own)
            if (std::none_of(v.cbegin(), v.cend(), [&](const xrd::Phase &q) { return q.name == p.name && q.formula == p.formula; })) v << p;
        return v;
    }();
    return all;
}

QString compoundKey(const xrd::Phase &p) {
    QString f = p.formula;
    f.remove(QLatin1Char(' '));
    return f.isEmpty() ? p.name : f;
}

// A phase that is there beyond doubt: at least 8 lines on 8 peaks, none of its strong ones missing, and the refined cell that
// of the reference within 1 % on every axis. A solid solution (LiₓFePO₄) does not count: its cell is not known beforehand.
bool isClear(const xrd::Result &r, int i, const QVector<xrd::Phase> &refs, double *off) {   // off: the largest difference of an axis
    if (i >= r.cells.size()) return false;
    const xrd::Match &x = r.matches[i];
    const xrd::CellFit &c = r.cells[i];
    if (x.phase < 0 || x.phase >= refs.size() || x.verdict != xrd::Match::Present || !x.twinOf.isEmpty() || !c.ok) return false;
    const xrd::Phase &p = refs[x.phase];
    if (!p.ends.isEmpty() || p.airSensitive) return false;
    if (x.found < 8 || x.peaksHit < 8 || !x.missingStrong.isEmpty() || x.chance * r.matches.size() > 1e-3) return false;
    *off = 0;
    for (const auto &[v, s, ref] : {std::array{c.a, c.sa, p.a}, std::array{c.b, c.sb, p.b}, std::array{c.c, c.sc, p.c}}) {
        if (!(ref > 0 && std::isfinite(v) && s < 0.005 * ref)) return false;
        *off = std::max(*off, std::abs(v / ref - 1));
    }
    for (const auto &[v, ref] : {std::array{c.alpha, p.alpha}, std::array{c.beta, p.beta}, std::array{c.gamma, p.gamma}})
        if (!(std::abs(v - ref) < 1)) return false;
    return *off <= 0.01;
}

// LibreXRD assumed Cu Kα because the file names no wavelength. A clear phase supports that: another tube would scale the whole cell (Co 14 % smaller, Mo 2.2 times larger). Only for a phase with three axes of its own
// (orthorhombic or lower): there the proportions of the cell are measured too. A cubic pattern (Al) has the same sequence of
// lines at every wavelength, and hexagonal ones have near doubles (Mg with Co Kα looks like Re).
QString supportsWavelength(const xrd::Result &r, const QVector<xrd::Phase> &refs) {   // in words; empty when nothing does
    for (int i = 0; i < r.matches.size(); ++i) {
        double off = 0;
        if (!isClear(r, i, refs, &off)) continue;
        const xrd::Phase &p = refs[r.matches[i].phase];
        if (!QStringList{"orthorhombic", "monoclinic", "triclinic"}.contains(p.system)) continue;
        return QStringLiteral("%1 lines of %2 and its cell (within %3 % of the reference) agree with it").arg(r.matches[i].found).arg(prettyFormula(compoundKey(p))).arg(std::max(0.1, 100 * off), 0, 'f', 1);
    }
    return {};
}

Measurement fromResult(const xrd::Scan &scan, const QVector<xrd::Phase> &refs) {
    const xrd::Result r = xrd::analyseScan(scan, refs);
    Measurement m;
    m.file = scan.path;
    m.technique = Technique::XRD;
    m.verdict = r.verdict();
    m.weight = weightFromVerdict(m.verdict);
    auto wavelength = [](const xrd::Finding &f) { return f.where == QLatin1String("wavelength"); };
    const bool assumed = std::any_of(r.findings.cbegin(), r.findings.cend(), wavelength);
    const bool otherAnode = !scan.anode.isEmpty() && !scan.anode.startsWith(QLatin1String("Cu"));   // the file names a tube, and it is not the one assumed
    const QString support = assumed && !otherAnode ? supportsWavelength(r, refs) : QString();
    if (!support.isEmpty() && m.weight == Weight::WithCare && m.verdict == QLatin1String("Usable, with care")   // the wavelength was its only fault
        && std::none_of(r.findings.cbegin(), r.findings.cend(), [&](const xrd::Finding &f) { return f.level != xrd::Finding::Note && !wavelength(f); })) {
        m.weight = Weight::Full, m.verdict = weightName(m.weight);
        m.weightReason = QStringLiteral("The file gives no wavelength; Cu Kα assumed, and %1.").arg(support);
    }
    const xrd::Finding *why = nullptr;   // a scan whose phases are not (all) identified: that reason before any other
    const bool open = m.verdict.startsWith(QLatin1String("Phases "));
    for (const xrd::Finding &f : r.findings)
        if (!support.isEmpty() && wavelength(f)) continue;
        else if (f.level == xrd::Finding::Stop || (m.weight == Weight::WithCare && f.level == xrd::Finding::Warning)) {
            const bool phases = open && f.where == QLatin1String("phases");
            if (!why || phases) why = &f;
            if (phases) break;
        }
    if (why) m.weightReason = why->what, m.todo = why->todo;
    auto num = [](double v, int d) { return std::isfinite(v) ? QString::number(v, 'f', d) : kNotStated; };
    m.conditions << Field{QStringLiteral("anode"), scan.anode.isEmpty() ? kNotStated : scan.anode}
                 << Field{QStringLiteral("Kα1 (Å)"), assumed ? QStringLiteral("not stated, Cu Kα assumed") : num(scan.lambda1, 6)}
                 << Field{QStringLiteral("step (°)"), num(scan.step(), 4)}
                 << Field{QStringLiteral("time per step (s)"), num(scan.timePerStep, 2)};
    const xrd::Match *between = nullptr;   // LiₓFePO₄ found: neither end member is there as itself, nor ruled out as a compound
    for (const xrd::Match &x : r.matches)
        if (x.phase >= 0 && x.phase < refs.size() && !refs[x.phase].ends.isEmpty() && x.verdict == xrd::Match::Present) between = &x;
    auto answers = [&](const QString &phase) {   // what LibreXRD says about the phase itself: Li content, not stable in air
        QString t;
        for (const xrd::Finding &f : r.findings) if (f.answer && f.where == phase) t += QStringLiteral(". ") + f.what;
        while (t.endsWith(QLatin1Char('.'))) t.chop(1);
        return t;
    };
    // needs care only because of peaks that belong to something else, or of another phase's offset (a foil at its own height): that does not weaken a phase that is clear on its own
    const bool elsewhere = m.verdict == QLatin1String("Usable, with care") && (!assumed || !support.isEmpty())
        && std::none_of(r.findings.cbegin(), r.findings.cend(), [&](const xrd::Finding &f) { return f.level != xrd::Finding::Note && !wavelength(f) && f.where != QLatin1String("phases") && f.where != QLatin1String("positions"); });
    // "nearly the same lines": one of the two is there, and XRD does not say which
    auto either = [&](int match) {
        for (const xrd::PhaseAmount &p : r.amounts.phases) if (p.match == match) return p.orElse;
        return QStringList();
    };
    for (int i = 0; i < r.matches.size(); ++i) {
        const xrd::Match &x = r.matches[i];
        if (x.phase < 0 || x.phase >= refs.size()) continue;
        Evidence e;
        e.compound = compoundKey(refs[x.phase]);
        e.detail = x.why;
        bool hidden = false;
        for (const QString &h : r.hidden)
            if (h.startsWith(x.cell.name + QStringLiteral(" under "))) hidden = true;
        e.seen = hidden ? Seen::Hidden
                 : x.verdict == xrd::Match::Present  ? Seen::Present
                 : x.verdict == xrd::Match::Possible ? Seen::Possible
                                                     : Seen::Absent;   // crystalline, above the scan's detection limit
        const xrd::Phase &p = refs[x.phase];
        if (x.verdict == xrd::Match::Present) e.detail += answers(p.name);
        if (const QStringList or_ = either(i); e.seen == Seen::Present && !or_.isEmpty())
            e.seen = Seen::Possible, e.detail += QStringLiteral(". Or %1: nearly the same lines").arg(or_.join(QStringLiteral(", ")));
        if (double off; elsewhere && std::abs(x.shift) <= 0.1 && e.seen == Seen::Present && isClear(r, i, refs, &off))   // 0.1°: from there LibreXRD calls it an offset
            e.clear = true, e.detail += QStringLiteral(". Clear on its own: what needs care in this scan does not concern it");
        // its lines belong to a phase found and a strong one is missing: LibreXRD does not need it and does not name it
        if (x.verdict == xrd::Match::Possible && !x.twinOf.isEmpty() && !x.missingStrong.isEmpty()) continue;
        if (!p.ends.isEmpty() && x.ruledOut) continue;   // an end member itself was found: the answer is about that one
        if (x.ruledOut) {   // an end member, set aside for the composition between: never a measured absence
            if (!between || !refs[between->phase].endNames.contains(p.name)) continue;
            e.seen = Seen::Possible;   // partly delithiated LiFePO4 is neither "no LiFePO4" nor "no FePO4"
            e.detail += answers(refs[between->phase].name);
        }
        if (p.airSensitive && x.verdict == xrd::Match::Present) e.seen = Seen::Possible;   // right only without air contact: XRD alone does not settle it
        if (p.airSensitive && x.verdict == xrd::Match::Absent && x.why.contains(QLatin1String("not named on weak evidence"))) continue;   // some lines fit: no measured absence
        m.evidence << e;
    }
    // how much: LibreXRD's own numbers, words and limits
    const xrd::Amounts &am = r.amounts;
    m.amountWeight = am.verdict == xrd::Amounts::Report ? Weight::Full : am.verdict == xrd::Amounts::Check ? Weight::WithCare : Weight::NotReportable;
    m.amountVerdict = am.verdictText();
    if (!am.reasons.isEmpty()) m.amountReason = am.reasons.first().what, m.amountTodo = am.reasons.first().todo;
    if (am.shown()) {
        for (const xrd::PhaseAmount &p : am.phases)
            if (p.match >= 0 && std::isfinite(p.wt))
                m.shares << PhaseShare{compoundKey(refs[r.matches[p.match].phase]), p.wt, p.sWt, p.mol, p.sMol, NAN,
                                       p.orElse.isEmpty() ? QString() : QStringLiteral("or ") + p.orElse.join(QStringLiteral(", ")), p.mark().remove(QLatin1Char('(')).remove(QLatin1Char(')')).trimmed()};
        for (const xrd::PhaseLimit &p : am.limits)
            if (p.match >= 0 && std::isfinite(p.wt)) m.shares << PhaseShare{compoundKey(refs[r.matches[p.match].phase]), NAN, NAN, NAN, NAN, p.wt, {}, {}};
        for (const xrd::ElementAmount &a : am.elements) m.amounts << Amount{a.element, {}, a.at, m.amountWeight, {}, false, a.sAt};
    }
    return m;
}
}  // namespace

bool measureXrd(const QString &path, const QStringList &referenceFiles, Measurement *out, QString *error) {
    xrd::Scan scan;
    if (!xrd::readScan(path, &scan, error)) return false;
    QVector<xrd::Phase> refs = references();
    for (const QString &f : referenceFiles) {
        QString e;
        if (!xrd::readReference(f, &refs, &e) && error) *error += e + QLatin1Char('\n');
    }
    *out = fromResult(scan, refs);
    return true;
}

// An invented scan of a cathode sheet: LiFePO4 80, flake graphite 12, Al 8 % by weight of the crystalline part;
// its carbon black is amorphous: XRD does not show it. The heights follow from
// the calculated absolute intensities, so the amounts the analysis reports can be compared with these (tests/test_xrdlink.cpp). cycled: 8 % of the LiFePO4 is FePO4.
Measurement measureXrdExample(bool cycled) {
    xrd::Scan s;
    s.path = s.name = QStringLiteral("Example: LFP electrode");
    s.format = QStringLiteral("example");
    s.lambda1 = 1.540598, s.lambda2 = 1.544426, s.ratio = 0.5, s.anode = QStringLiteral("Cu"), s.timePerStep = 1;
    struct Part { QString start; double wt, size, shift; };   // crystallite size in nm, offset in °2θ
    const QVector<Part> parts = {{QStringLiteral("LiFePO"), cycled ? 72.0 : 80.0, 60, 0}, {QStringLiteral("FePO"), cycled ? 8.0 : 0.0, 60, 0}, {QStringLiteral("Graphite"), 12, 60, 0}, {QStringLiteral("Al"), 8, 80, -0.04}};
    struct Line { double tth, height, fw; };
    QVector<Line> lines;
    double top = 0;
    for (const Part &p : parts)
        for (const xrd::Phase &ph : references()) {
            if (!(p.wt > 0)) break;
            if (!(p.start == QLatin1String("Al") ? ph.name == p.start : ph.name.startsWith(p.start))) continue;
            const double perWeight = ph.volume() / xrd::cellContent(ph).mass;
            for (const xrd::Reflection &r : xrd::absolutePattern(ph, s.lambda1, 82, 8)) {
                const double t = r.tth + p.shift, rad = 3.14159265358979 / 180;
                const double fw = 0.9 * s.lambda1 / (p.size * 10 * std::cos(t / 2 * rad)) / rad / 1.3 + 0.06;
                lines.push_back({t, p.wt * r.intensity * perWeight / fw, fw});
                top = std::max(top, lines.last().height);
            }
        }
    std::mt19937 rng(cycled ? 20261226 : 20261219);
    for (double t = 10; t <= 80.0001; t += 0.02) {
        double y = 180 + 900 * std::exp(-(t - 10) / 9) + 160 * std::exp(-0.5 * std::pow((t - 23) / 4.5, 2));
        for (const Line &l : lines) {
            const double h = 9000 * l.height / top;
            y += h * xrd::pseudoVoigt(t, l.tth, l.fw, 0.5) + 0.5 * h * xrd::pseudoVoigt(t, xrd::kAlpha2Position(l.tth, s.lambda1, s.lambda2), l.fw, 0.5);
        }
        s.tth << t;
        s.counts << xrd::countsOf(y, rng);
    }
    return fromResult(s, references());
}

}  // namespace lm
