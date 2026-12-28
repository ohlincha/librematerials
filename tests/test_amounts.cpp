// The one composition from all measurements (docs/combined.md): made-up measurements with known answers, and a study on random
// samples: how often the truth lies within the ±, how often a decided amount is wrong, how often an undecided one is called so.
// Arguments: number of samples (300), seed.
#include "core/amounts.h"

#include <QElapsedTimer>
#include <cmath>
#include <cstdio>
#include <random>

using namespace lm;

static int failures = 0;
static void check(bool ok, const char *what) { if (!ok) ++failures, std::printf("FAILED: %s\n", what); }

static const Unknown LFP{"LiFePO4", "LiFePO4", true, false}, FP{"FePO4", "FePO4", true, false}, HEM{"Fe2O3", "Fe2O3", true, false}, AL{"Al", "Al", true, false},
    LIF{"LiF", "LiF", true, false}, ALOX{"Al2O3", "Al2O3", true, false}, GR{"C", "graphite", true, false}, CB{"C", "amorphous carbon", false, false}, PVDF{"PVDF", "PVDF", false, false};

struct Sample { QVector<Unknown> u; QVector<double> w; double hidden = 0; };   // hidden: a glass no method sees and nobody thinks of

static bool hard = false;   // errors that are not in the solver's model
static double uniform(std::mt19937 &rng, double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); }
static Observation xrdOf(Sample s, std::mt19937 &rng, double rel) {
    if (hard && uniform(rng, 0, 1) < 1 / 3.0) {   // preferred orientation, microabsorption: one phase up to 30 % off, not in its ±
        QVector<int> c;
        for (int i = 0; i < s.u.size(); ++i) if (s.u[i].crystalline && s.w[i] > 0) c << i;
        s.w[c[int(uniform(rng, 0, c.size() - 1e-9))]] *= uniform(rng, 0.7, 1.3);
    }
    std::normal_distribution<double> N;
    Observation o;
    o.kind = Observation::Xrd, o.technique = Technique::XRD;
    double all = 0, sum = 0;
    for (int i = 0; i < s.u.size(); ++i) if (s.u[i].crystalline) all += s.w[i];
    QVector<double> v(s.u.size(), 0.0);
    for (int i = 0; i < s.u.size(); ++i) if (s.u[i].crystalline && s.w[i] / all > 0.02) sum += v[i] = s.w[i] * std::exp(rel * N(rng));
    for (int i = 0; i < s.u.size(); ++i) {
        if (!s.u[i].crystalline) continue;
        if (v[i] <= 0) { o.shares << PhaseShare{s.u[i].compound, NAN, NAN, NAN, NAN, 2.5, {}, {}}; continue; }
        double q = std::pow(1 - v[i] / sum, 2);   // the ± of a share, from that of each factor
        for (int k = 0; k < v.size(); ++k) if (k != i) q += std::pow(v[k] / sum, 2);
        o.shares << PhaseShare{s.u[i].compound, 100 * v[i] / sum, 100 * v[i] / sum * rel * std::sqrt(q), NAN, NAN, NAN, {}, {}};
    }
    return o;
}
static Observation tgaOf(const Sample &s, std::mt19937 &rng, bool air, double toT) {
    std::normal_distribution<double> N;
    Observation o;
    o.kind = air ? Observation::TgaAir : Observation::TgaInert, o.technique = Technique::TGA;
    const double charred = hard ? uniform(rng, 0.45, 1) : std::clamp(0.75 + 0.15 * N(rng), 0.0, 1.0), ox = 0.0507 + 0.002 * std::min(0.0, N(rng)), flakes = toT >= 850 ? uniform(rng, 0.5, 1) : uniform(rng, 0.1, 0.9);
    double net = 0, loss = 0, up = 0;
    for (int i = 0; i < s.u.size(); ++i) {
        const QString &n = s.u[i].name;
        if (n == "PVDF") net -= s.w[i], loss += charred * s.w[i];
        if (n == "amorphous carbon") net -= s.w[i];
        if (n == "graphite") net -= flakes * s.w[i];
        if (n == "LiFePO4") net += ox * s.w[i], up = ox * s.w[i];
    }
    auto noisy = [&](double v) { return 100 * v + 0.3 * N(rng) + 0.02 * 100 * v * N(rng); };
    if (hard) {   // steps that overlap with water and with carbon reducing LiFePO4 (its first part lies below 650 °C)
        const bool carbon = std::any_of(s.u.cbegin(), s.u.cend(), [](const Unknown &u) { return u.compound == "C"; });
        loss += uniform(rng, -0.1, 0.1) * loss + (carbon ? uniform(rng, 0, 0.008) : 0), net += uniform(rng, -0.005, 0.005);
    }
    o.mass.toT = toT;
    if (air) o.mass.gainMidT = 450, o.mass.net = noisy(net), o.mass.gain = std::max(0.0, 100 * up * std::uniform_real_distribution<double>(0.3, 1)(rng) + 0.2 * N(rng));
    else o.mass.loss = std::max(0.0, noisy(loss));
    return o;
}
static Observation edsOf(const Sample &s, std::mt19937 &rng) {
    std::normal_distribution<double> N;
    Observation o;
    o.kind = Observation::Elements, o.technique = Technique::EDS;
    QMap<QString, double> el;
    for (int i = 0; i < s.u.size(); ++i) {
        const auto n = atomsOf(s.u[i].compound);
        for (auto it = n.cbegin(); it != n.cend(); ++it) if (it.key() != "H" && it.key() != "Li") el[it.key()] += s.w[i] * it.value() / massOfAtoms(n);
    }
    double sum = 0;
    if (hard) { const double light = uniform(rng, 0, 1) < 0.5 ? 0.9 : 1.1; for (auto it = el.begin(); it != el.end(); ++it) if (it.key() == "O" || it.key() == "F") *it *= light; }
    for (auto it = el.begin(); it != el.end(); ++it) sum += *it *= std::exp((it.key() == "O" || it.key() == "F" ? 0.12 : 0.05) * N(rng));
    for (auto it = el.cbegin(); it != el.cend(); ++it) o.elements << Amount{it.key(), {}, std::max(0.0, 100 * it.value() / sum + 0.2 * N(rng)), Weight::Full, {}, false, NAN};
    return o;
}

// Independent of the solver: can the amounts be determined at all from these methods? Unit vector j must lie in the space spanned by the
// derivatives of what is measured, taken at the true composition.
static QVector<bool> determinable(const Sample &s, const QVector<Observation> &obs) {
    const int n = int(s.u.size());
    QVector<QVector<double>> rows{QVector<double>(n, 1.0)};
    for (const Observation &o : obs) {
        if (o.kind == Observation::Xrd || o.kind == Observation::Elements) {
            QMap<QString, QVector<double>> q;   // measured quantities, linear in w; only their ratios count
            for (int j = 0; j < n; ++j) {
                if (o.kind == Observation::Xrd) { if (s.u[j].crystalline) q[s.u[j].name] = QVector<double>(n, 0.0), q[s.u[j].name][j] = 1; continue; }
                const auto a = atomsOf(s.u[j].compound);
                for (auto it = a.cbegin(); it != a.cend(); ++it) if (it.key() != "H" && it.key() != "Li" && it.key() != "C") { auto &v = q[it.key()]; if (v.isEmpty()) v = QVector<double>(n, 0.0); v[j] = 100 * it.value() / massOfAtoms(a); }
            }
            QVector<double> tot(n, 0.0);
            double T = 0;
            for (const auto &v : q) for (int j = 0; j < n; ++j) tot[j] += v[j], T += v[j] * s.w[j];
            for (const auto &v : q) { double V = 0; for (int j = 0; j < n; ++j) V += v[j] * s.w[j]; QVector<double> d(n); for (int j = 0; j < n; ++j) d[j] = v[j] / T - tot[j] * V / T / T; rows << d; }
        } else {
            QVector<double> d(n, 0.0);
            for (int j = 0; j < n; ++j) {
                const QString &x = s.u[j].name;
                if (o.kind == Observation::TgaInert) d[j] = x == "PVDF" ? 0.75 : 0;
                else d[j] = x == "PVDF" || x == "amorphous carbon" ? -1 : x == "graphite" ? (o.mass.toT >= 850 ? -1 : -0.5) : x == "LiFePO4" ? 0.0507 : 0;
            }
            rows << d;
        }
    }
    QVector<QVector<double>> q;
    auto strip = [&](QVector<double> v) { for (int k = 0; k < 2; ++k) for (const auto &e : q) { double p = 0; for (int j = 0; j < n; ++j) p += e[j] * v[j]; for (int j = 0; j < n; ++j) v[j] -= p * e[j]; } return v; };
    auto norm = [](const QVector<double> &v) { double t = 0; for (double x : v) t += x * x; return std::sqrt(t); };
    for (const auto &r : rows) { const double n0 = norm(r); if (n0 <= 0) continue; auto v = strip(r); const double l = norm(v); if (l < 1e-6 * n0) continue; for (double &x : v) x /= l; q << v; }
    QVector<bool> can;
    for (int j = 0; j < n; ++j) { QVector<double> e(n, 0.0); e[j] = 1; can << (norm(strip(e)) < 1e-4); }
    return can;
}

static void known() {
    std::mt19937 rng(5);
    const Sample s{{LFP, AL, CB, PVDF}, {0.80, 0.08, 0.07, 0.05}};
    const Observation xrd = xrdOf(s, rng, 0.01), air = tgaOf(s, rng, true, 900), n2 = tgaOf(s, rng, false, 900);
    auto of = [](const Composition &c, const char *n) { for (const auto &a : c.compounds) if (a.compound == QLatin1String(n)) return a; return CompoundAmount(); };
    const Composition one = solveComposition(s.u, {xrd});
    check(!of(one, "LiFePO4").wt.decided && !of(one, "PVDF").wt.decided && one.together.isEmpty(), "XRD alone: the amorphous share is open, and with it all amounts");
    const Composition two = solveComposition(s.u, {xrd, air});
    check(of(two, "LiFePO4").wt.decided && std::abs(of(two, "LiFePO4").wt.v - 80) < 3 && !of(two, "PVDF").wt.decided && !of(two, "C").wt.decided, "XRD + TGA in air: LiFePO4 yes, binder or carbon black no");
    check(two.together.size() == 1 && std::abs(two.together[0].wt.v - 12) < 1.5 && two.together[0].advice == QStringLiteral("TGA in N₂"), "together, and what separates them");
    const Composition all = solveComposition(s.u, {xrd, air, n2});
    check(of(all, "PVDF").wt.decided && std::abs(of(all, "PVDF").wt.v - 5) < 2.5 && of(all, "PVDF").from.join("").contains("N₂"), "with N2: the binder, from TGA in N2");
    Observation flat = air;   // no rise seen: nothing measures LiFePO4 itself
    flat.mass.gain = 0;
    check(of(solveComposition(s.u, {xrd, flat, n2}), "LiFePO4").bySum && !of(all, "PVDF").bySum, "what rests on the sum of 100 %");
    const Composition nothing = solveComposition(s.u, {});
    check(!nothing.valid && nothing.compounds.isEmpty(), "no method: no numbers");
    // A or B, found as one phase
    Observation either;
    either.shares = {PhaseShare{"LiFePO4", 90, 1, NAN, NAN, NAN, {}, {}}, PhaseShare{"Al", 10, 1, NAN, NAN, NAN, "or LiF", {}}};
    const Composition ab = solveComposition({LFP, AL, LIF}, {either});
    check(!of(ab, "Al").wt.decided && !of(ab, "LiF").wt.decided && ab.together.size() == 1 && std::abs(ab.together[0].wt.v - 10) < 2, "A or B: only their sum");
    // contradiction: XRD says 50/50, the elements 90/10
    Observation half, el;
    half.shares = {PhaseShare{"LiFePO4", 50, 2, NAN, NAN, NAN, {}, {}}, PhaseShare{"Al", 50, 2, NAN, NAN, NAN, {}, {}}};
    el = edsOf({{LFP, AL}, {0.9, 0.1}}, rng);
    const Composition no = solveComposition({LFP, AL}, {half, el});
    std::printf("contradiction: %d, LiFePO4 %.0f (%.0f-%.0f) %s\n", int(no.clashes.size()), of(no, "LiFePO4").wt.v, of(no, "LiFePO4").wt.lo2, of(no, "LiFePO4").wt.hi2, qPrintable(no.clashes.value(0).text));
    check(no.clashes.size() == 1 && of(no, "LiFePO4").conflict && of(no, "LiFePO4").wt.lo2 < 52 && of(no, "LiFePO4").wt.hi2 > 86, "a contradiction is named and not averaged");
    // review 11: mol% too (about 15 against 60 mol%): the range covers both, no value
    check(no.elements.isEmpty(), "a contradiction gives no at.% either (no point estimate of the joint fit)");
    check(!of(no, "LiFePO4").mol.decided && of(no, "LiFePO4").mol.lo2 < 20 && of(no, "LiFePO4").mol.hi2 > 55, "a contradiction widens mol% as well");
    // a glass nobody thought of: the mass gain only allows 60 % of LiFePO4
    Observation gain;
    gain.kind = Observation::TgaAir, gain.technique = Technique::TGA, gain.mass.net = 1.5, gain.mass.gain = 1.5, gain.mass.toT = 900, gain.mass.gainMidT = 450;
    Observation pure;
    pure.shares = {PhaseShare{"LiFePO4", 95, 1, NAN, NAN, NAN, {}, {}}, PhaseShare{"Al", 5, 1, NAN, NAN, NAN, {}, {}}};
    const Composition glass = solveComposition({LFP, AL}, {pure, gain});
    check(glass.unseen.v > 50 && glass.unseen.v < 85 && glass.clashes.isEmpty(), "a part no method sees");
    // review 10: a gain far outside 300-600 °C is not taken for LiFePO4 oxidising (it would ask for 79 % of it)
    Observation late = gain;
    late.mass.gain = 4, late.mass.net = 4, late.mass.gainMidT = 800;   // the rise stays in the net change: that change is not used either
    const Composition l = solveComposition({LFP, AL}, {half, late});
    check(std::abs(of(l, "LiFePO4").wt.v - 50) < 6 && l.clashes.isEmpty(), "a late gain is not LiFePO4's");
    late.mass.gainMidT = NAN;   // where the rise is: not known (a project saved before 0.2.1)
    const Composition l2 = solveComposition({LFP, AL}, {half, late});
    check(std::abs(of(l2, "LiFePO4").wt.v - 50) < 6 && l2.clashes.isEmpty(), "a gain of unknown place is not LiFePO4's");
    // review 3: nothing measured vanishes before the rest is closed to 100 %
    Observation cu;
    cu.kind = Observation::Elements, cu.technique = Technique::EDS;
    cu.elements.resize(2), cu.elements[0].element = "Al", cu.elements[1].element = "Cu", cu.elements[0].at = cu.elements[1].at = 50;
    const Composition c1 = solveComposition({AL}, {cu});
    check(!c1.valid && c1.why.contains("Cu"), "an element of no compound: no amounts, and why");
    Observation pv;
    pv.shares = {PhaseShare{"Al", 60, 1, NAN, NAN, NAN, {}, {}}, PhaseShare{"PVDF", 40, 1, NAN, NAN, NAN, {}, {}}};
    const Composition c2 = solveComposition({AL, PVDF}, {pv});
    check(!c2.valid && c2.why.contains("PVDF"), "a crystalline share of a compound taken as amorphous: no amounts, and why");
    Unknown lix = AL;
    lix.compound = lix.name = "LixFePO4", lix.shown = false;
    const Composition c3 = solveComposition({LFP, AL, lix}, {half});
    check(!c3.valid && c3.why.contains("LixFePO4"), "an expected compound without a usable formula: no amounts, and why");
    // review 7: an XRD limit bounds only crystals; 20 % of amorphous LiF measured by the elements stays 20 %
    Observation alOnly;
    alOnly.shares = {PhaseShare{"Al", 100, 1, NAN, NAN, NAN, {}, {}}, PhaseShare{"LiF", NAN, NAN, NAN, NAN, 2, {}, {}}};
    const Composition am = solveComposition({AL, LIF}, {alOnly, edsOf({{AL, LIF}, {0.8, 0.2}}, rng)});
    check(am.valid && std::abs(of(am, "LiF").wt.v - 20) < 4, "an XRD limit does not bound an amorphous compound");
    std::printf("known: LiFePO4 %s, binder %s, carbon %s; together %s; unseen %s\n", qPrintable(rangeCell(of(all, "LiFePO4").wt)), qPrintable(rangeCell(of(all, "PVDF").wt)), qPrintable(rangeCell(of(all, "C").wt)),
                qPrintable(rangeCell(two.together.value(0).wt)), qPrintable(rangeCell(glass.unseen)));
}

// Fixed before looking at any result (2026-12-26): a share is too low when a true share of p would give so few with a probability below 1 %.
static bool atLeast(int hits, int n, double p) { return hits >= p * n - 2.33 * std::sqrt(p * (1 - p) * n) - 0.5; }
struct Count { int n = 0, in1 = 0, in2 = 0; void add(const Range &r, double t) { ++n; in1 += t >= r.lo1 - 0.05 && t <= r.hi1 + 0.05; in2 += t >= r.lo2 - 0.05 && t <= r.hi2 + 0.05; } };
static void line(const char *name, const Count &c) { std::printf("%-46s %4d   within 1 s %3.0f %%   within 2 s %3.0f %%   outside 2 s %3.0f %%\n", name, c.n, 100.0 * c.in1 / std::max(1, c.n), 100.0 * c.in2 / std::max(1, c.n), 100.0 * (c.n - c.in2) / std::max(1, c.n)); }

static void study(int samples, unsigned seed) {
    std::mt19937 rng(seed);
    auto uni = [&](double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); };
    Count holds, fails;
    double tooHigh = 0;
    Count decided, starred, glass, range, sums, bounded;
    int open = 0, openSaid = 0, can = 0, canSaid = 0, clashes = 0, clean = 0, glasses = 0, glassFound = 0;
    double width = 0;
    for (int k = 0; k < samples; ++k) {
        Sample s;
        QVector<Unknown> pool{FP, HEM, AL, LIF, ALOX, GR};
        std::shuffle(pool.begin(), pool.end(), rng);
        const bool amorphous = uni(0, 1) < 0.7;
        const int parts = 3 + int(uni(0, 3.999));
        s.u << LFP;
        if (amorphous) s.u << (uni(0, 1) < 0.5 ? CB : PVDF);
        if (amorphous && parts > 3) s.u << (s.u.last().name == "PVDF" ? CB : PVDF);
        while (s.u.size() < parts) s.u << pool.takeFirst();
        double sum = 0;
        for (int i = 0; i < s.u.size(); ++i) s.w << (i == 0 ? uni(0.5, 3) : uni(0.03, 0.4)), sum += s.w.last();
        if (uni(0, 1) < 0.15) s.hidden = uni(0.05, 0.25);
        for (double &w : s.w) w *= (1 - s.hidden) / sum;
        if (uni(0, 1) < 0.5) s.u << pool.takeFirst(), s.w << 0;   // thought possible, but not there
        if (std::none_of(s.u.cbegin(), s.u.cend(), [](const Unknown &u) { return u.name == "amorphous carbon"; }) && uni(0, 1) < 0.5) s.u << CB, s.w << 0;
        for (int i = 0; i < s.u.size(); ++i) s.u[i].shown = s.w[i] > 0 && s.u[i].name != "amorphous carbon" && uni(0, 1) < 0.8;
        QVector<Observation> obs;
        while (obs.isEmpty()) {
            if (uni(0, 1) < 0.8) obs << xrdOf(s, rng, uni(0.03, 0.12));
            if (uni(0, 1) < 0.5) obs << tgaOf(s, rng, true, uni(0, 1) < 0.5 ? 900 : 700);
            if (uni(0, 1) < 0.4) obs << tgaOf(s, rng, false, 800);
            if (uni(0, 1) < 0.4) obs << edsOf(s, rng);
        }
        const Composition c = solveComposition(s.u, obs);
        const QVector<bool> could = determinable(s, obs);
        (s.hidden > 0 ? glasses : clean)++;
        (s.hidden > 0 ? glassFound : clashes) += s.hidden > 0 ? std::isfinite(c.unseen.v) : !c.clashes.isEmpty() || std::isfinite(c.unseen.v);
        auto truth = [&](const QString &name, const QString &compound) { double t = 0; for (int j = 0; j < s.u.size(); ++j) if (name.isEmpty() ? s.u[j].compound == compound : s.u[j].name == name) t += 100 * s.w[j]; return t; };
        for (const CompoundAmount &a : c.compounds) {
            const double t = truth({}, a.compound);
            if (!a.without.isEmpty() && s.hidden <= 0) {
                double there = 0;
                for (const QString &n : a.without) there += truth(n, {});
                (there > 0 ? fails : holds).add(a.ifWt, t);
                if (there > 0) tooHigh += a.ifWt.v - t;
            }
            int members = 0;
            bool det = true;
            for (int j = 0; j < s.u.size(); ++j) if (s.u[j].compound == a.compound) ++members, det &= could[j];
            if (a.wt.decided) (s.hidden > 0 && a.bySum ? glass : a.bySum ? starred : decided).add(a.wt, t), width += a.wt.s();
            else if (s.hidden <= 0) range.add(a.wt, t);
            if (members == 1 && s.w[int(std::find_if(s.u.begin(), s.u.end(), [&](const Unknown &u) { return u.compound == a.compound; }) - s.u.begin())] > 0) (det ? can : open)++, (det ? canSaid : openSaid) += det == a.wt.decided;
            if (members == 1 && !det && a.wt.decided && s.hidden <= 0) {
                bounded.add(a.wt, t);
                if (bounded.n % 9 == 1 && samples < 50) { QString o; for (const auto &x : obs) o += x.name() + " "; std::printf("  bounded: %s true %.1f, %s (%.1f-%.1f), %s\n", qPrintable(a.name), t, qPrintable(rangeCell(a.wt)), a.wt.lo2, a.wt.hi2, qPrintable(o)); }
            }
        }
        if (s.hidden <= 0) for (const Together &t : c.together) { double v = 0; for (const QString &n : t.names) v += truth(n, {}); sums.add(t.wt, v); }
    }
    std::printf("STUDY%s: %d samples, seed %u\n", hard ? ", errors outside the model" : "", samples, seed);
    line("if no X, and X is not there", holds);
    line("if no X, but X is there", fails);
    std::printf("  then too high by %.1f wt%% on average\n", tooHigh / std::max(1, fails.n));
    line("decided", decided);
    line("decided if nothing else is there (*)", starred);
    line("the same (*), but a hidden glass is there", glass);
    line("undecided: the range given", range);
    line("no unique solution, yet narrow (limits, w >= 0)", bounded);
    line("sums of undecided compounds", sums);
    const int all = decided.n + starred.n + glass.n, wrong = all - decided.in2 - starred.in2 - glass.in2;
    std::printf("mean s of decided amounts %.1f wt%%; wrong by more than 2 s, all together: %d of %d (%.0f %%)\n", width / std::max(1, all), wrong, all, 100.0 * wrong / std::max(1, all));
    std::printf("cannot be determined (rank): %d, called undecided %.0f %%; can be: %d, called decided %.0f %%\n", open, 100.0 * openSaid / std::max(1, open), can, 100.0 * canSaid / std::max(1, can));
    std::printf("false contradictions: %d of %d; hidden glass noticed: %d of %d\n", clashes, clean, glassFound, glasses);
    const int n = decided.n + starred.n;
    if (hard) { check(atLeast(decided.in2 + starred.in2, n, 0.85), "study with errors outside the model: 85 % within 2 s"); return; }
    check(atLeast(holds.in1, holds.n, 0.60) && atLeast(holds.in2, holds.n, 0.90), "study: amounts on condition, where the condition holds");
    check(atLeast(decided.in1 + starred.in1, n, 0.60) && atLeast(decided.in2 + starred.in2, n, 0.90), "study: the truth lies within the uncertainties");
    check(atLeast(openSaid, open, 0.90) && atLeast(bounded.in2, bounded.n, 0.90), "study: what cannot be determined is called undecided, or bounded rightly by limits");
    check(clashes < 0.05 * clean, "study: few false contradictions");
}

int main(int argc, char **argv) {
    QElapsedTimer t;
    t.start();
    known();
    std::printf("%.1f s\n", t.restart() / 1000.0);
    study(argc > 1 ? atoi(argv[1]) : 300, argc > 2 ? unsigned(atoi(argv[2])) : 1u);
    hard = true;
    study(argc > 1 ? atoi(argv[1]) : 300, argc > 2 ? unsigned(atoi(argv[2])) : 1u);
    std::printf("%.1f s\n%s\n", t.elapsed() / 1000.0, failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
