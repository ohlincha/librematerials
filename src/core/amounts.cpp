#include "core/amounts.h"
#include "core/formula.h"
#include "core/polymers.h"
#include "core/tgarules.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace lm {

bool isCarbon(const QString &c) { return sameCompound(c, QStringLiteral("C")); }
bool isPolymer(const QString &c) {
    const auto n = atomsOf(c);
    return (n.contains(QStringLiteral("C")) && n.contains(QStringLiteral("H"))) || sameCompound(c, QStringLiteral("PTFE"));
}
QString Observation::name() const {
    return kind == TgaInert ? QStringLiteral("TGA in N₂") : kind == TgaAir ? QStringLiteral("TGA in air") : techniqueName(technique);
}

namespace {
using Vec = QVector<double>;

// Σ a_j w_j + b k_m = y with 1 σ = sqrt(s² + (sk k_m)² + Σ (sa_j w_j)²); k_m: the method's own unknown scale
struct Row { Vec a, sa; double y = 0, s = 0, b = 0, sk = 0; int scale = -1, method = 0; bool atLeast = false; QString about; };
struct Problem {
    int n = 0, scales = 0;   // compounds (the last one may be the unseen part), scales
    QVector<Row> rows;
};
struct Ratio { Vec num, den; };   // a number asked for: num·w / den·w

constexpr double kExact = 3e3, kRidge = 1e-2;   // 1/σ of the equations that hold exactly, and of w = 0 for what nothing determines

// Least squares with x ≥ 0 (Lawson and Hanson's active set) from the normal equations; x: start and result
// scales in [s0, s1): where nothing determines them they go to 1 (the method saw all of it), so limits are never too tight
void nnls(const QVector<Vec> &A, const Vec &y, int n, int s0, int s1, Vec *x) {
    std::vector<long double> G(size_t(n) * n, 0), c(n, 0);
    for (int r = 0; r < A.size(); ++r)
        for (int i = 0; i < n; ++i) {
            if (A[r][i] == 0) continue;
            c[i] += A[r][i] * y[r];
            for (int j = 0; j < n; ++j) G[i * n + j] += (long double)A[r][i] * A[r][j];
        }
    for (int i = 0; i < n; ++i) G[i * n + i] += kRidge * kRidge, c[i] += i >= s0 && i < s1 ? kRidge * kRidge : 0;
    std::vector<char> in(n, 0);
    std::vector<long double> v(n, 0);
    for (int outer = 0; outer < 4 * n; ++outer) {
        int best = -1;
        long double top = 1e-7L;
        for (int i = 0; i < n; ++i) {
            if (in[i]) continue;
            long double g = c[i];
            for (int j = 0; j < n; ++j) g -= G[i * n + j] * v[j];
            if (g / std::sqrt(G[i * n + i]) > top) top = g / std::sqrt(G[i * n + i]), best = i;
        }
        if (best < 0) break;
        in[best] = 1;
        for (int inner = 0; inner < 4 * n; ++inner) {
            std::vector<int> id;
            for (int i = 0; i < n; ++i) if (in[i]) id.push_back(i);
            const int m = int(id.size());
            std::vector<long double> M(size_t(m) * (m + 1));   // Cholesky-like elimination; positive definite through the ridge
            for (int i = 0; i < m; ++i) { for (int j = 0; j < m; ++j) M[i * (m + 1) + j] = G[id[i] * n + id[j]]; M[i * (m + 1) + m] = c[id[i]]; }
            for (int p = 0; p < m; ++p)
                for (int i = p + 1; i < m; ++i) {
                    const long double f = M[i * (m + 1) + p] / M[p * (m + 1) + p];
                    if (f != 0) for (int j = p; j <= m; ++j) M[i * (m + 1) + j] -= f * M[p * (m + 1) + j];
                }
            std::vector<long double> z(m);
            for (int i = m - 1; i >= 0; --i) {
                z[i] = M[i * (m + 1) + m];
                for (int j = i + 1; j < m; ++j) z[i] -= M[i * (m + 1) + j] * z[j];
                z[i] /= M[i * (m + 1) + i];
            }
            long double step = 1;
            for (int i = 0; i < m; ++i) if (z[i] <= 0) step = std::min(step, v[id[i]] / (v[id[i]] - z[i] + 1e-30L));
            for (int i = 0; i < m; ++i) v[id[i]] += step * (z[i] - v[id[i]]);
            if (step >= 1) break;
            for (int i = 0; i < m; ++i) if (v[id[i]] <= 1e-12L) v[id[i]] = 0, in[id[i]] = 0;
        }
    }
    for (int i = 0; i < n; ++i) (*x)[i] = double(v[i]);
}

double sigmaOf(const Row &r, const Vec &x, int n) {
    double v = r.s * r.s;
    if (r.scale >= 0) v += std::pow(r.sk * std::max(0.002, x[n + r.scale]), 2);
    for (int j = 0; j < r.sa.size(); ++j) v += std::pow(r.sa[j] * x[j], 2);
    return std::sqrt(v);
}
double missing(const Row &r, const Vec &x, int n) {
    double v = r.y - (r.scale >= 0 ? r.b * x[n + r.scale] : 0);
    for (int j = 0; j < r.a.size(); ++j) v -= r.a[j] * x[j];
    return r.atLeast ? std::max(0.0, v) : v;
}
// χ² of the best composition, with `ask` fixed at t when given; x: start (for the weights) and result
double fitOnce(const Problem &p, Vec *x, const Ratio *ask, double t, int rounds, double full) {   // full > 0: pulls the scales to 1; not counted in χ²
    int slack = 0;   // "at least y": one more unknown >= 0 takes up what is above y
    for (const Row &r : p.rows) slack += r.atLeast;
    const int n = p.n + p.scales + slack;
    double chi = 0;
    for (int round = 0; round < rounds; ++round) {
        QVector<Vec> A;
        Vec y, one(n, 0.0);
        for (int j = 0; j < p.n; ++j) one[j] = kExact;
        A << one, y << kExact;
        if (ask) {
            Vec f(n, 0.0);
            for (int j = 0; j < p.n; ++j) f[j] = kExact * (ask->num[j] - t * ask->den[j]);
            A << f, y << 0;
        }
        for (int k = 0; full > 0 && k < p.scales; ++k) { Vec s(n, 0.0); s[p.n + k] = full; A << s, y << full; }
        int next = p.n + p.scales;
        for (const Row &r : p.rows) {
            const double w = 1 / sigmaOf(r, *x, p.n);
            Vec a(n, 0.0);
            for (int j = 0; j < r.a.size(); ++j) a[j] = w * r.a[j];
            if (r.scale >= 0) a[p.n + r.scale] = w * r.b;
            if (r.atLeast) a[next++] = -w;
            A << a, y << w * r.y;
        }
        Vec z(n);
        nnls(A, y, n, p.n, p.n + p.scales, &z);
        *x = z.mid(0, p.n + p.scales);
    }
    for (const Row &r : p.rows) chi += std::pow(missing(r, *x, p.n) / sigmaOf(r, *x, p.n), 2);
    if (ask) {   // a value that no composition gives
        double off = 0;
        for (int j = 0; j < p.n; ++j) off += (ask->num[j] - t * ask->den[j]) * (*x)[j];
        chi += std::pow(kExact * off, 2);
    }
    return chi;
}
// "Not found, less than L % of what XRD sees" allows more the more XRD sees, and that is only in the σ of the row, where least squares
// does not look for it: so also from the side where it sees all.
double fit(const Problem &p, Vec *x, const Ratio *ask = nullptr, double t = 0, int rounds = 4) {
    Vec y = *x;
    const double chi = fitOnce(p, x, ask, t, rounds, 0);
    if (std::none_of(p.rows.cbegin(), p.rows.cend(), [](const Row &r) { return r.scale >= 0 && r.b == 0; })) return chi;
    const double other = fitOnce(p, &y, ask, t, rounds, 10);
    if (other < chi - 1e-6) { *x = y; return other; }
    return chi;
}
double value(const Ratio &r, const Vec &x) {
    double a = 0, b = 0;
    for (int j = 0; j < r.num.size(); ++j) a += r.num[j] * x[j], b += r.den[j] * x[j];
    return b > 0 ? a / b : NAN;
}
// Where χ² has risen by 0.04 (flat?), 1 and 4 on both sides, in %
Range profile(const Problem &p, const Vec &best, double chi0, const Ratio &r) {
    Range out;
    const double v = value(r, best);
    if (!std::isfinite(v)) return out;
    auto edge = [&](double level, double end) {
        auto g = [&](double t) { Vec x = best; return std::sqrt(std::max(0.0, fit(p, &x, &r, t, 3) - chi0)) - level; };
        double a = v, b = end, ga = -level, gb = g(end);
        if (gb <= 0) return end;
        for (int k = 0; k < 14 && std::abs(b - a) > 2e-4; ++k) {   // the crossing: chords and halves in turn (χ falls steeply at an end)
            const double m = k % 2 ? (a + b) / 2 : std::clamp(a - ga * (b - a) / (gb - ga), std::min(a, b) + 1e-5, std::max(a, b) - 1e-5);
            const double gm = g(m);
            if (std::abs(gm) < 0.01 * level) return m;
            (gm > 0 ? b : a) = m, (gm > 0 ? gb : ga) = gm;
        }
        return (a + b) / 2;
    };
    out.v = 100 * v;
    out.lo1 = 100 * edge(1, 0), out.hi1 = 100 * edge(1, 1);
    out.lo2 = 100 * edge(2, 0), out.hi2 = 100 * edge(2, 1);
    const double w = out.hi1 - out.lo1;
    out.decided = w <= 24 && out.hi2 - out.lo2 < 3.5 * w + 1 && (w < 1 || 100 * (edge(0.2, 1) - edge(0.2, 0)) < 0.4 * w);
    if (w > 2 && out.lo2 > 0.05 && std::min(out.v - out.lo1, out.hi1 - out.v) < 0.1 * w) out.decided = false;   // a range with the best fit at its end
    return out;
}

struct Basis { QVector<Unknown> u; QVector<QMap<QString, double>> n; Vec m; };

// p_i ε_i of independent factors ε, from the ± of shares that add up to 1: s_i²/p_i² = Σ_k (δ_ik (1 − 2 p_i) + p_k²) ε_k²
Vec freeErrors(const Vec &p, const Vec &s) {
    const int n = int(p.size());
    Vec e(n);
    for (int i = 0; i < n; ++i) e[i] = std::pow(s[i] / p[i] / std::max(0.05, 1 - p[i]), 2);
    if (n > 1)
        for (int k = 0; k < 200; ++k) {
            Vec next = e;
            for (int i = 0; i < n; ++i) {
                double v = (1 - 2 * p[i]) * e[i];
                for (int j = 0; j < n; ++j) v += p[j] * p[j] * e[j];
                next[i] = e[i] * std::sqrt(std::pow(s[i] / p[i], 2) / std::max(1e-12, v));
            }
            e = next;
        }
    for (int i = 0; i < n; ++i) e[i] = std::min(1.0, std::sqrt(e[i]));
    return e;
}

void addRows(const Observation &o, const Basis &b, int method, Problem *p) {
    const int n = int(b.u.size());
    auto row = [&] { Row r; r.a = r.sa = Vec(p->n, 0.0); r.method = method; return r; };
    const double care = o.care ? 1.5 : 1;
    if (o.kind == Observation::Xrd) {
        auto find = [&](const QString &c) { for (int j = 0; j < n; ++j) if (b.u[j].crystalline && sameCompound(b.u[j].compound, c)) return j; return -1; };
        Vec share, s;
        QVector<PhaseShare> in;
        for (const PhaseShare &x : o.shares) {   // two forms of one compound (anatase and rutile): one amount, their sum
            if (!(x.wt > 0) || find(x.compound) < 0) continue;
            const double sx = (std::isfinite(x.sWt) ? x.sWt : 0.2 * x.wt) / 100;
            int i = 0;
            while (i < in.size() && !sameCompound(in[i].compound, x.compound)) ++i;
            if (i == in.size()) in << x, share << x.wt / 100, s << sx;
            else share[i] += x.wt / 100, s[i] = std::hypot(s[i], sx);
        }
        const Vec e = freeErrors(share, s);
        const int k = in.isEmpty() ? -1 : p->scales++;
        for (int i = 0; i < in.size(); ++i) {
            Row r = row();
            r.a[find(in[i].compound)] = 1;
            for (QString other : QString(in[i].note).remove(QStringLiteral("or ")).split(QStringLiteral(", "), Qt::SkipEmptyParts))
                if (const int j = find(other); j >= 0) r.a[j] = 1;
            r.b = -share[i], r.scale = k, r.sk = share[i] * care * std::hypot(e[i], 0.03) + 1e-4, r.about = in[i].compound;
            p->rows << r;
        }
        // a limit bounds only the crystalline part: it enters only where the compound also has an amorphous unknown (carbon)
        auto amorphousToo = [&](const QString &c) { for (int j = 0; j < n; ++j) if (!b.u[j].crystalline && sameCompound(b.u[j].compound, c)) return true; return false; };
        for (const PhaseShare &x : o.shares)
            if (const int j = find(x.compound); j >= 0 && x.limit > 0 && !(x.wt > 0) && k >= 0 && amorphousToo(x.compound)
                && std::none_of(in.cbegin(), in.cend(), [&](const PhaseShare &f) { return sameCompound(f.compound, x.compound); })) {   // another form was found
                Row r = row();
                r.a[j] = 1, r.scale = k, r.sk = x.limit / 200, r.about = x.compound;
                p->rows << r;
            }
    } else if (o.kind == Observation::Elements) {
        const int k = p->scales;
        QStringList seen;
        for (const Amount &a : o.elements) {
            if (a.element == QLatin1String("C") || a.element == QLatin1String("H")) continue;
            Row r = row();
            double most = 0;
            for (int j = 0; j < n; ++j) if (const double v = 100 * b.n[j].value(a.element) / b.m[j]; v > 0) r.a[j] = v, most = std::max(most, v), r.about = v == most ? b.u[j].compound : r.about;
            if (most == 0) continue;   // an element of no compound considered: the elements beside it still give their ratios
            const double at = a.at / 10;
            r.b = -at, r.scale = k, r.sk = care * std::hypot(at * (a.element == QLatin1String("O") || a.element == QLatin1String("F") ? 0.15 : 0.05), 0.03, std::isfinite(a.s) ? a.s / 10 : 0);
            seen << a.element;
            p->rows << r;
        }
        if (seen.size() == 1) p->rows.removeLast();   // one element alone gives no ratio
        else if (seen.size() > 1) ++p->scales;
    } else {
        const MassChanges &c = o.mass;
        const bool air = o.kind == Observation::TgaAir;
        Row w = row(), r = row();
        double most = 0;
        for (int j = 0; j < n; ++j) {
            const Unknown &u = b.u[j];
            double f = 0, sf = 0;
            if (sameCompound(u.compound, QStringLiteral("H2O"))) w.a[j] = 1;
            else if (isPolymer(u.compound)) {
                const PolymerLoss l = polymerLoss(u.compound);
                f = air ? -l.air : l.inert, sf = air ? l.sAir : l.sInert;
            } else if (air && isCarbon(u.compound)) !u.crystalline ? (f = -1, sf = 0.02) : c.toT >= 850 ? (f = -0.8, sf = 0.2) : (f = -0.5, sf = 0.3);   // docs/combined.md
            else if (air && sameCompound(u.compound, QStringLiteral("LiFePO4"))) f = lfpOxidationGainPct() / 100, sf = 0.003;
            r.a[j] = f, r.sa[j] = sf;
            if (std::abs(f) > most) most = std::abs(f), r.about = u.compound;
        }
        if (std::isfinite(c.water) && std::any_of(w.a.cbegin(), w.a.cend(), [](double v) { return v > 0; })) w.y = c.water / 100, w.s = 0.003, w.about = QStringLiteral("H2O"), p->rows << w;
        const double y = air ? c.net : c.loss;
        if (!std::isfinite(y) || !(c.toT >= 600)) return;
        // a rise elsewhere (or where it is not known: files before 0.2.1) stays in the net change: that change cannot be used
        const bool gainHere = c.gainMidT >= 300 && c.gainMidT <= 600;
        if (air && c.gain >= 1 && !gainHere) return;
        r.y = y / 100, r.s = care * std::hypot(0.003, 0.03 * r.y);
        p->rows << r;
        // the rise counts as LiFePO4 oxidising only where that happens (300-600 °C, as in tgarules), or another reaction is taken for it
        if (air && c.gain >= 1 && gainHere) {   // what burns at the same time only lowers the rise
            Row g = row();
            for (int j = 0; j < n; ++j) if (r.a[j] > 0) g.a[j] = r.a[j], g.sa[j] = r.sa[j], g.about = b.u[j].compound;
            if (g.about.isEmpty()) return;
            g.y = c.gain / 100, g.s = care * 0.003, g.atLeast = true;
            p->rows << g;
        }
    }
}

Problem build(const Basis &b, const QVector<Observation> &obs, bool unseen, int without = -1, int only = -1, int only2 = -1) {
    Problem p;
    p.n = int(b.u.size()) + (unseen ? 1 : 0);
    for (int j = 0; j < b.u.size(); ++j)
        if (b.u[j].surface) {
            Row r;
            r.a = r.sa = Vec(p.n, 0.0);
            r.a[j] = 1, r.s = 0.02, r.method = -1, r.about = b.u[j].compound;
            p.rows << r;
        }
    for (int k = 0; k < obs.size(); ++k)
        if (k != without && (only < 0 || k == only || k == only2)) {
            const int first = int(p.rows.size()), scales = p.scales;
            addRows(obs[k], b, k, &p);
            if (p.scales == scales) continue;
            Row r;   // ratios alone would also fit "nothing of it is there": at least 5 % of the sample is what this method saw
            r.a = r.sa = Vec(p.n, 0.0), r.y = 0.05, r.s = 0.001, r.method = -1, r.atLeast = true;
            for (int i = first; i < p.rows.size(); ++i) for (int j = 0; j < p.n; ++j) if (p.rows[i].a[j] > 0) r.a[j] = 1;
            p.rows << r;
        }
    return p;
}
Vec start(const Problem &p) { return Vec(p.n + p.scales, 1.0 / p.n); }
double solve(const Problem &p, Vec *x) { *x = start(p); return fit(p, x, nullptr, 0, 10); }

Ratio wtOf(const Basis &b, int size, const std::function<bool(int)> &in) {
    Ratio r{Vec(size, 0.0), Vec(size, 1.0)};
    for (int j = 0; j < b.u.size(); ++j) r.num[j] = in(j);
    return r;
}

// Measurements that could be added: with the values the best composition gives
QVector<QPair<QString, QVector<Observation>>> possibleMeasurements(const Basis &b, const Vec &x, const QVector<Observation> &have) {
    auto missingKind = [&](Observation::Kind k) { return std::none_of(have.cbegin(), have.cend(), [&](const Observation &o) { return o.kind == k; }); };
    Observation n2, air, xrd, eds;
    n2.kind = Observation::TgaInert, air.kind = Observation::TgaAir, eds.kind = Observation::Elements;
    n2.mass.toT = air.mass.toT = 900, n2.mass.loss = air.mass.net = 0;
    double cryst = 0;
    QMap<QString, double> el;
    for (int j = 0; j < b.u.size(); ++j) {
        const Unknown &u = b.u[j];
        const bool polymer = isPolymer(u.compound), water = sameCompound(u.compound, QStringLiteral("H2O"));
        if (polymer) n2.mass.loss += 75 * x[j];
        if (water) n2.mass.water = air.mass.water = 100 * x[j];
        air.mass.net += 100 * x[j] * (polymer || isCarbon(u.compound) ? -1 : sameCompound(u.compound, QStringLiteral("LiFePO4")) ? lfpOxidationGainPct() / 100 : 0);
        if (u.crystalline && !polymer && !water) cryst += x[j];
        for (auto it = b.n[j].cbegin(); it != b.n[j].cend(); ++it) if (!QStringList{"H", "Li", "Be", "C"}.contains(it.key())) el[it.key()] += x[j] * it.value() / b.m[j];
    }
    for (int j = 0; j < b.u.size() && cryst > 0; ++j)
        if (const double s = 100 * x[j] / cryst; b.u[j].crystalline && !isPolymer(b.u[j].compound)) xrd.shares << (s > 2 ? PhaseShare{b.u[j].compound, s, 0.07 * s * (1 - s / 100) + 0.1, NAN, NAN, NAN, {}, {}} : PhaseShare{b.u[j].compound, NAN, NAN, NAN, NAN, 2, {}, {}});
    double sum = 0;
    for (double v : el) sum += v;
    for (auto it = el.cbegin(); it != el.cend(); ++it) eds.elements << Amount{it.key(), {}, 100 * it.value() / sum, Weight::Full, {}, false, NAN};
    QVector<QPair<QString, QVector<Observation>>> v;
    if (missingKind(Observation::Xrd)) v << qMakePair(QStringLiteral("XRD"), QVector<Observation>{xrd});
    if (missingKind(Observation::TgaInert)) v << qMakePair(QStringLiteral("TGA in N₂"), QVector<Observation>{n2});
    if (missingKind(Observation::TgaAir)) v << qMakePair(QStringLiteral("TGA in air up to 900 °C"), QVector<Observation>{air});
    if (missingKind(Observation::Elements)) v << qMakePair(QStringLiteral("EDS or elemental analysis"), QVector<Observation>{eds});
    if (missingKind(Observation::TgaAir) && missingKind(Observation::TgaInert)) v << qMakePair(QStringLiteral("TGA in N₂ and in air"), QVector<Observation>{n2, air});
    return v;
}
QString reasonFor(const Observation &a, const Observation &b, const QString &compound) {
    const bool xrd = a.kind == Observation::Xrd || b.kind == Observation::Xrd, eds = a.kind == Observation::Elements || b.kind == Observation::Elements;
    if (xrd && eds) return QStringLiteral("part of it amorphous, crystals lying in one direction (XRD), or a piece that is not the same everywhere (EDS)?");
    if (xrd) return isCarbon(compound) || isPolymer(compound) ? QStringLiteral("an amorphous part that XRD does not show?") : QStringLiteral("part of it amorphous, or crystals lying in one direction (XRD)?");
    if (eds) return QStringLiteral("a piece that is not the same everywhere, or its surface (EDS)?");
    return QStringLiteral("two pieces that are not the same, or a gas that was not pure?");
}
}  // namespace

Composition solveComposition(const QVector<Unknown> &unknowns, const QVector<Observation> &all) {
    Composition c;
    Basis b;
    for (const Unknown &u : unknowns) if (const auto n = atomsOf(u.compound); massOfAtoms(n) > 0) b.u << u, b.n << n, b.m << massOfAtoms(n);
    // a measured compound whose mass cannot be calculated would vanish and the rest be closed to 100 %: no amounts then
    QStringList lost;
    auto inBasis = [&](const QString &k) { return std::any_of(b.u.cbegin(), b.u.cend(), [&](const Unknown &u) { return sameCompound(u.compound, k); }); };
    // also one expected but not shown: the rest would be closed to 100 % without it
    for (const Unknown &u : unknowns) if (!inBasis(u.compound) && !lost.contains(u.name)) lost << u.name;
    auto crystalIn = [&](const QString &k) { return std::any_of(b.u.cbegin(), b.u.cend(), [&](const Unknown &u) { return u.crystalline && sameCompound(u.compound, k); }); };
    for (const Observation &o : all)
        if (o.kind == Observation::Xrd) {   // a crystalline share of what is taken as amorphous (a polymer) has no unknown to go to
            for (const PhaseShare &x : o.shares) if (x.wt > 0 && !crystalIn(x.compound) && !lost.contains(prettyFormula(x.compound))) lost << prettyFormula(x.compound);
        } else if (o.kind == Observation::Elements) {   // an element (1 at.% or more) of no compound considered
            for (const Amount &a : o.elements)
                if (a.at >= 1 && a.element != QLatin1String("C") && a.element != QLatin1String("H") && !lost.contains(a.element)
                    && std::none_of(b.n.cbegin(), b.n.cend(), [&](const QMap<QString, double> &n) { return n.value(a.element) > 0; }))
                    lost << a.element;
        }
    if (!lost.isEmpty()) {
        c.why = QStringLiteral("No amounts: %1 %2 measured, but %3 amount cannot be calculated here (no formula with known elements, or not among the compounds of this sample). "
                               "Enter it as a formula with fixed numbers (LiFePO4, not LixFePO4) or name it in the expected composition; then the amounts are calculated.")
                    .arg(lost.join(QStringLiteral(", ")), lost.size() > 1 ? QStringLiteral("are") : QStringLiteral("is"), lost.size() > 1 ? QStringLiteral("their") : QStringLiteral("its"));
        return c;
    }
    QVector<Observation> obs;
    for (const Observation &o : all) if (const Problem p = build(b, {o}, false); std::any_of(p.rows.cbegin(), p.rows.cend(), [](const Row &r) { return r.method >= 0; })) obs << o;
    if (b.u.isEmpty() || obs.isEmpty()) return c;
    // a method that no mixture of these compounds can explain, even alone and with a part that nothing sees: no amounts
    for (int k = 0; k < obs.size(); ++k) {
        const Problem p = build(b, obs, true, -1, k);
        Vec y;
        solve(p, &y);
        double worst = 0;
        QString about;
        for (const Row &r : p.rows) if (r.method < 0) continue; else if (const double z = std::abs(missing(r, y, p.n) / sigmaOf(r, y, p.n)); z > worst) worst = z, about = r.about;
        if (worst <= 5) continue;
        c.why = QStringLiteral("No amounts: %1 cannot be explained by the compounds of this sample (off by %3 σ, about %2). A compound may be missing from the list, "
                               "or the measurement may be faulty. Add the missing compound to the expected composition, or check or remove the %1 measurement.")
                    .arg(obs[k].name(), about.isEmpty() ? QStringLiteral("the mass change") : prettyFormula(about), QString::number(worst, 'f', 0));
        return c;
    }
    c.valid = true;
    Vec xa, xb;
    const Problem closed = build(b, obs, false), open = build(b, obs, true);
    const double chiA = solve(closed, &xa), chiB = solve(open, &xb);

    // methods that contradict each other, by pairs; and a part that none of them sees
    const bool unseen = chiA - chiB > 9;
    QVector<QPair<int, int>> clash;
    QStringList touched;
    for (int i = 0; i < obs.size(); ++i)
        for (int j = i + 1; j < obs.size(); ++j) {
            Vec x, y;
            const double one = solve(build(b, obs, true, -1, i), &x), two = solve(build(b, obs, true, -1, j), &x);
            const Problem both = build(b, obs, true, -1, i, j);
            if (solve(both, &y) - one - two <= 9) continue;
            double worst = 0;
            QString about;
            for (const Row &r : both.rows) if (r.method < 0) continue; else if (const double z = std::abs(missing(r, y, both.n) / sigmaOf(r, y, both.n)); z > worst) worst = z, about = r.about;
            clash << qMakePair(i, j), touched << about;
            c.clashes << Clash{obs[i].name(), obs[j].name(), about, QStringLiteral("%1 and %2 contradict each other about %3: %4").arg(obs[i].name(), obs[j].name(), prettyFormula(about), reasonFor(obs[i], obs[j], about))};
        }

    const Problem &used = unseen ? open : closed;
    const Vec &x = unseen ? xb : xa;
    c.chi2 = unseen ? chiB : chiA;
    if (unseen) {
        Ratio r{Vec(used.n, 0.0), Vec(used.n, 1.0)};
        r.num[used.n - 1] = 1;
        c.unseen = profile(used, x, chiB, r);
    }
    const auto more = possibleMeasurements(b, x, obs);
    auto advise = [&](const std::function<bool(int)> &in) {
        for (const auto &m : more) {
            const Problem p = build(b, obs + m.second, unseen);
            Vec z;
            const double chi = solve(p, &z);
            if (profile(p, z, chi, wtOf(b, p.n, in)).decided) return m.first;
        }
        return QString();
    };
    auto rests = [&](const std::function<bool(int)> &in) { return !unseen && !profile(open, xb, chiB, wtOf(b, open.n, in)).decided; };
    // the amount if one or two unknowns that no measurement shows are not there; the fit must be as good without them
    auto onCondition = [&](const std::function<bool(int)> &in, CompoundAmount *a) {
        QVector<int> free;
        for (const bool crystalline : {false, true})
            for (int j = 0; j < b.u.size(); ++j) if (b.u[j].crystalline == crystalline && !b.u[j].shown && !b.u[j].surface && !in(j)) free << j;
        QVector<QVector<int>> sets;
        for (int j : free) sets << QVector<int>{j};
        for (int i = 0; i < free.size(); ++i) for (int j = i + 1; j < free.size(); ++j) sets << QVector<int>{free[i], free[j]};
        auto without = [&](Problem p, const QVector<int> &none) {
            for (int j : none) { Row r; r.a = r.sa = Vec(p.n, 0.0), r.a[j] = 1, r.s = 3e-4, r.method = -1; p.rows << r; }
            return p;
        };
        for (const auto &none : sets) {
            const Problem p = without(used, none);
            Vec z;
            const double chi = solve(p, &z);
            if (chi > c.chi2 + 4) continue;
            const Range w = profile(p, z, chi, wtOf(b, p.n, in));
            if (!w.decided || w.hi2 - w.lo2 > 0.7 * (a->wt.hi2 - a->wt.lo2)) continue;   // the condition must make a difference
            a->ifWt = w;
            for (int j : none) a->without << b.u[j].name;
            if (!unseen) { const Problem q = without(open, none); const double chiQ = solve(q, &z); a->ifBySum = !profile(q, z, chiQ, wtOf(b, q.n, in)).decided; }
            return;
        }
    };
    auto amount = [&](const std::function<bool(int)> &in, const QString &compound, const QString &name) {
        CompoundAmount a;
        a.compound = compound, a.name = name;
        a.wt = profile(used, x, c.chi2, wtOf(b, used.n, in));
        Ratio mol{Vec(used.n, 0.0), Vec(used.n, 0.0)};
        for (int j = 0; j < b.u.size(); ++j) mol.den[j] = 100 / b.m[j], mol.num[j] = in(j) ? mol.den[j] : 0;
        if (!unseen) a.mol = profile(used, x, c.chi2, mol);
        if (a.wt.decided) a.bySum = rests(in);
        else a.advice = advise(in);
        for (int j = 0; j < b.u.size(); ++j) if (in(j)) a.shown &= b.u[j].shown;
        QStringList any;
        for (int k = 0; k < obs.size(); ++k) {   // it decides when the amount is less certain without it
            any << obs[k].name();
            if (obs.size() == 1) { a.from = any; break; }
            const Problem p = build(b, obs, unseen, k);
            Vec z;
            const double chi = solve(p, &z);
            const Range w = profile(p, z, chi, wtOf(b, p.n, in));
            if (w.s() > 1.15 * a.wt.s() + 0.02 || (a.wt.decided && !w.decided)) a.from << obs[k].name();
            for (int q = 0; q < clash.size(); ++q)
                if ((clash[q].first == k || clash[q].second == k) && std::abs(w.v - a.wt.v) > std::max(1.0, w.s())) {
                    a.conflict = true;   // what the methods say without this one
                    a.wt.lo2 = std::min(a.wt.lo2, w.lo2), a.wt.hi2 = std::max(a.wt.hi2, w.hi2), a.wt.lo1 = std::min(a.wt.lo1, w.lo1), a.wt.hi1 = std::max(a.wt.hi1, w.hi1);
                    if (!unseen) {   // mol% the same way: each method's answer is inside the range
                        const Range wm = profile(p, z, chi, mol);
                        a.mol.lo2 = std::min(a.mol.lo2, wm.lo2), a.mol.hi2 = std::max(a.mol.hi2, wm.hi2), a.mol.lo1 = std::min(a.mol.lo1, wm.lo1), a.mol.hi1 = std::max(a.mol.hi1, wm.hi1);
                    }
                }
        }
        if (a.from.isEmpty()) a.from = any;
        if (a.conflict) a.wt.decided = a.mol.decided = false;
        if (!a.wt.decided && !a.conflict) onCondition(in, &a);
        return a;
    };
    QStringList done;
    QVector<QPair<QString, QString>> groups;   // compounds, for the sums; carbon as its forms
    for (int i = 0; i < b.u.size(); ++i) {
        const QString key = canonicalFormula(b.u[i].compound);
        if (done.contains(key)) continue;
        done << key;
        int same = 0;
        for (const Unknown &u : b.u) same += sameCompound(u.compound, key);
        c.compounds << amount([&](int j) { return sameCompound(b.u[j].compound, key); }, b.u[i].compound, prettyFormula(b.u[i].compound));
        if (same > 1) for (int f = 0; f < b.u.size(); ++f) if (sameCompound(b.u[f].compound, key)) c.forms << amount([&](int j) { return j == f; }, b.u[f].compound, b.u[f].name);
    }
    // the smallest sums that are decided although their parts are not
    QVector<int> loose;
    for (int i = 0; i < b.u.size(); ++i) {
        bool l = false;
        for (const auto &a : c.compounds) l |= !a.wt.decided && !a.conflict && sameCompound(a.compound, b.u[i].compound);
        for (const auto &a : c.forms) if (a.name == b.u[i].name) l = !a.wt.decided && !a.conflict;
        if (l) loose << i;
    }
    QVector<QVector<int>> sets;
    for (int i = 0; i < loose.size(); ++i) for (int j = i + 1; j < loose.size(); ++j) sets << QVector<int>{loose[i], loose[j]};
    for (int i = 0; i < loose.size(); ++i) for (int j = i + 1; j < loose.size(); ++j) for (int k = j + 1; k < loose.size(); ++k) sets << QVector<int>{loose[i], loose[j], loose[k]};
    QVector<QVector<int>> found;
    for (const auto &s : sets) {
        if (sets.size() > 60 || std::any_of(found.cbegin(), found.cend(), [&](const auto &f) { return std::any_of(f.cbegin(), f.cend(), [&](int j) { return s.contains(j); }); })) continue;
        auto in = [&](int j) { return s.contains(j); };
        const Range w = profile(used, x, c.chi2, wtOf(b, used.n, in));
        if (!w.decided) continue;
        found << s;
        Together t;
        t.wt = w, t.bySum = rests(in);
        for (int j : s) t.compounds << b.u[j].compound, t.names << b.u[j].name;
        t.advice = advise([&](int j) { return j == s[0]; });
        c.together << t;
    }
    if (!unseen && clash.isEmpty()) {
        QMap<QString, double> el;
        for (const auto &n : b.n) for (auto it = n.cbegin(); it != n.cend(); ++it) if (it.key() != QLatin1String("H")) el[it.key()] = 0;
        for (auto it = el.cbegin(); it != el.cend(); ++it) {
            Ratio r{Vec(used.n, 0.0), Vec(used.n, 0.0)};
            for (int j = 0; j < b.u.size(); ++j) {
                r.num[j] = 100 * b.n[j].value(it.key()) / b.m[j];
                for (auto e = b.n[j].cbegin(); e != b.n[j].cend(); ++e) if (e.key() != QLatin1String("H")) r.den[j] += 100 * e.value() / b.m[j];
            }
            c.elements << ElementTotal{it.key(), profile(used, x, c.chi2, r)};
        }
    }
    return c;
}

QString rangeCell(const Range &r) {
    if (!std::isfinite(r.v)) return {};
    auto num = [](double v, bool fine) { return QString::number(v, 'f', fine ? 1 : 0); };
    if (r.lo2 < 0.05 && (r.lo1 < 0.05 || r.v < 0.1)) return r.hi2 > 99.5 ? QStringLiteral("0–100") : r.decided ? QStringLiteral("< ") + num(r.hi2, r.hi2 < 9.5) : QStringLiteral("0–") + num(r.hi2, r.hi2 < 9.5);
    if (!r.decided) return num(r.lo2, r.hi2 < 9.5) + QStringLiteral("–") + num(r.hi2, r.hi2 < 9.5);
    const double s = std::max(0.1, r.s());
    return num(r.v, s < 1.95) + QStringLiteral(" ± ") + num(s, s < 1.95);
}

}  // namespace lm
