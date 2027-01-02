#include "core/combine.h"
#include "core/amounts.h"
#include "core/formula.h"
#include "core/polymers.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace lm {
namespace {
double massOf(const QString &el) {
    static const QHash<QString, double> m{   // standard atomic weights (IUPAC, abridged); radioactive elements: the longest-lived isotope
        {"H", 1.008}, {"He", 4.0026}, {"Li", 6.94}, {"Be", 9.0122}, {"B", 10.81}, {"C", 12.011}, {"N", 14.007}, {"O", 15.999}, {"F", 18.998}, {"Ne", 20.180},
        {"Na", 22.990}, {"Mg", 24.305}, {"Al", 26.982}, {"Si", 28.085}, {"P", 30.974}, {"S", 32.06}, {"Cl", 35.45}, {"Ar", 39.95}, {"K", 39.098}, {"Ca", 40.078},
        {"Sc", 44.956}, {"Ti", 47.867}, {"V", 50.942}, {"Cr", 51.996}, {"Mn", 54.938}, {"Fe", 55.845}, {"Co", 58.933}, {"Ni", 58.693}, {"Cu", 63.546}, {"Zn", 65.38},
        {"Ga", 69.723}, {"Ge", 72.630}, {"As", 74.922}, {"Se", 78.971}, {"Br", 79.904}, {"Kr", 83.798}, {"Rb", 85.468}, {"Sr", 87.62}, {"Y", 88.906}, {"Zr", 91.224},
        {"Nb", 92.906}, {"Mo", 95.95}, {"Tc", 98}, {"Ru", 101.07}, {"Rh", 102.91}, {"Pd", 106.42}, {"Ag", 107.87}, {"Cd", 112.41}, {"In", 114.82}, {"Sn", 118.71},
        {"Sb", 121.76}, {"Te", 127.60}, {"I", 126.90}, {"Xe", 131.29}, {"Cs", 132.91}, {"Ba", 137.33}, {"La", 138.91}, {"Ce", 140.12}, {"Pr", 140.91}, {"Nd", 144.24},
        {"Pm", 145}, {"Sm", 150.36}, {"Eu", 151.96}, {"Gd", 157.25}, {"Tb", 158.93}, {"Dy", 162.50}, {"Ho", 164.93}, {"Er", 167.26}, {"Tm", 168.93}, {"Yb", 173.05},
        {"Lu", 174.97}, {"Hf", 178.49}, {"Ta", 180.95}, {"W", 183.84}, {"Re", 186.21}, {"Os", 190.23}, {"Ir", 192.22}, {"Pt", 195.08}, {"Au", 196.97}, {"Hg", 200.59},
        {"Tl", 204.38}, {"Pb", 207.2}, {"Bi", 208.98}, {"Po", 209}, {"At", 210}, {"Rn", 222}, {"Fr", 223}, {"Ra", 226}, {"Ac", 227}, {"Th", 232.04},
        {"Pa", 231.04}, {"U", 238.03}, {"Np", 237}, {"Pu", 244}};
    return m.value(el, NAN);
}
}  // namespace
QMap<QString, double> atomsOf(const QString &compound) {   // per formula unit
    static const QRegularExpression one(QStringLiteral("([A-Z][a-z]?)([0-9.]*)"));
    QMap<QString, double> n;
    if (!isFormula(compound)) return n;
    for (auto it = one.globalMatch(canonicalFormula(compound)); it.hasNext();) {
        const auto m = it.next();
        n[m.captured(1)] += m.captured(2).isEmpty() ? 1 : m.captured(2).toDouble();
    }
    return n;
}
double massOfAtoms(const QMap<QString, double> &n) {
    double m = 0;
    for (auto it = n.cbegin(); it != n.cend(); ++it) m += it.value() * massOf(it.key());
    return m;   // NaN: an element without a mass here
}
namespace {
QString listed(const QVector<Technique> &t) {
    QStringList n;
    for (Technique k : t) n << techniqueName(k);
    return n.size() < 2 ? n.join(QString()) : QStringList(n.mid(0, n.size() - 1)).join(QStringLiteral(", ")) + QStringLiteral(" and ") + n.last();
}
bool crystalline(const QString &compound, bool found = false) {   // XRD can look for it: not a polymer, nor carbon black; but graphite when XRD found it
    if (found) return true;
    const auto n = atomsOf(compound);
    return !n.isEmpty() && !isPolymer(compound) && !(n.contains(QStringLiteral("C")) && (n.contains(QStringLiteral("H")) || n.size() == 1));
}
QString couldTell(const QString &compound, const QVector<const Measurement *> &ms) {
    const bool graphite = std::any_of(ms.cbegin(), ms.cend(), [&](const Measurement *m) {
        return m->technique == Technique::XRD && std::any_of(m->evidence.cbegin(), m->evidence.cend(), [&](const Evidence &e) { return e.seen != Seen::Absent && sameCompound(e.compound, compound); });
    });
    const auto n = atomsOf(compound);
    const bool carbon = sameCompound(compound, QStringLiteral("C"));
    QVector<Technique> t = n.size() == 1 && !carbon ? QVector<Technique>{Technique::XRD, Technique::XPS, Technique::EDS}   // a metal: Raman is silent
        : crystalline(compound, graphite) ? QVector<Technique>{Technique::XRD, Technique::XPS, Technique::Raman}
        : carbon ? QVector<Technique>{Technique::Raman, Technique::TGA} : QVector<Technique>{Technique::IR, Technique::XPS, Technique::TGA};
    for (const Measurement *m : ms)   // used, and it said something about this compound
        if (m->weight != Weight::NotReportable && std::any_of(m->evidence.cbegin(), m->evidence.cend(), [&](const Evidence &e) { return sameCompound(e.compound, compound); })) t.removeAll(m->technique);
    return t.isEmpty() ? QStringLiteral("The methods that could tell were used; a better measurement is needed.")
                       : QStringLiteral("Could tell: %1.").arg(listed(t).replace(QStringLiteral(" and "), QStringLiteral(" or ")));
}
QJsonValue num(double v) { return std::isfinite(v) ? QJsonValue(std::round(v * 100) / 100) : QJsonValue(); }
int places(double s) { return s >= 9.5 ? 0 : 1; }
}  // namespace

bool parseComposition(const QString &text, QVector<Part> *parts, QString *why, bool keep) {
    parts->clear();
    double sum = 0;
    bool ok = true;
    static const QRegularExpression one(QStringLiteral("^(\\S.*?)[\\s:=]+([0-9]+(?:\\.[0-9]+)?)\\s*%?$"));
    for (const QString &e : text.split(QRegularExpression(QStringLiteral("[,;\\n]")), Qt::SkipEmptyParts)) {
        if (e.trimmed().isEmpty()) continue;
        const auto m = one.match(e.trimmed());
        const QString all = m.captured(1);
        const bool either = all.contains(QLatin1String(" or "));
        QStringList names;
        for (const QString &n : either ? all.split(QStringLiteral(" or ")) : all.split(QLatin1Char('+'))) names << plainFormula(n.trimmed());
        if (!m.hasMatch() || m.captured(2).toDouble() <= 0 || std::any_of(names.cbegin(), names.cend(), [](const QString &n) { return !(massOfAtoms(atomsOf(n)) > 0); })) {
            if (why) *why = QStringLiteral("“%1”: write a formula and its weight %, for example LiFePO4 90").arg(e.trimmed());
            if (keep) { sum += m.hasMatch() ? m.captured(2).toDouble() : 0; ok = false; continue; }
            parts->clear();
            return false;
        }
        const double wt = m.captured(2).toDouble();
        QStringList shown;
        for (const QString &n : names) shown << prettyFormula(n);
        for (const QString &n : names) *parts << (names.size() == 1 ? Part{n, wt, {}, 0} : Part{n, wt / names.size(), shown.join(either ? QStringLiteral(" or ") : QStringLiteral(" + ")), wt});
        sum += wt;
    }
    for (Part &p : *parts) p.wt *= 100 / sum, p.groupWt *= 100 / sum;
    return ok;
}

QString statusName(Status s) {
    switch (s) {
    case Status::Confirmed: return QStringLiteral("Confirmed");
    case Status::Contradicted: return QStringLiteral("Contradicted");
    case Status::NotSeen: return QStringLiteral("Not seen, although expected");
    case Status::NotFound: return QStringLiteral("Not found");
    case Status::Unknown: break;
    }
    return QStringLiteral("Unknown");
}

QString amountCell(double v, double s) {
    if (!std::isfinite(v)) return {};
    if (!std::isfinite(s)) return QString::number(v, 'f', 1);
    return QStringLiteral("%1 ± %2").arg(v, 0, 'f', places(s)).arg(s, 0, 'f', places(s));
}
QString wtCell(const PhaseShare &p) {
    if (std::isfinite(p.wt)) return amountCell(p.wt, p.sWt) + (p.mark.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(p.mark));
    return std::isfinite(p.limit) ? QStringLiteral("< %1").arg(p.limit, 0, 'f', p.limit < 9.5 ? 1 : 0) : QString();
}

QString amountOf(const CompoundRow &r) {
    if (!r.amount.without.isEmpty()) return QStringLiteral("%1 if no %2").arg(rangeCell(r.amount.ifWt), r.amount.without.join(QStringLiteral(" or ")));
    if (!r.amount.shown && !r.amount.wt.decided && !r.amount.conflict && r.amount.wt.lo2 < 0.5) return QStringLiteral("at most %1").arg(r.amount.wt.hi2, 0, 'f', 0);
    const QString t = rangeCell(r.amount.wt);
    return t + (r.amount.bySum && !t.isEmpty() ? QStringLiteral(" *") : QString());
}

namespace {
// The composition from all measurements (docs/combined.md). The expected amounts are looked at only after it is calculated.
void composeAmounts(Combined *c, const QVector<const Measurement *> &ms) {
    QVector<Observation> obs;   // every measurement that gives amounts: replicates each with their own scale; what contradicts is told as a clash
    QVector<const Measurement *> fresh;
    // two exports of one acquisition (scan.brml and scan.xy, or the same numbers twice) are one measurement: counted once
    auto sameNumbers = [](const Measurement &a, const Measurement &b) {
        if (a.shares.size() != b.shares.size() || a.amounts.size() != b.amounts.size()) return false;
        for (int i = 0; i < a.shares.size(); ++i) if (a.shares[i].compound != b.shares[i].compound || !(a.shares[i].wt == b.shares[i].wt || (std::isnan(a.shares[i].wt) && std::isnan(b.shares[i].wt)))) return false;
        for (int i = 0; i < a.amounts.size(); ++i) if (a.amounts[i].element != b.amounts[i].element || a.amounts[i].at != b.amounts[i].at) return false;
        if (a.technique == Technique::TGA) return a.mass.atmosphere == b.mass.atmosphere && a.mass.loss == b.mass.loss && a.mass.net == b.mass.net && a.mass.gain == b.mass.gain && a.mass.water == b.mass.water;
        return !a.shares.isEmpty() || !a.amounts.isEmpty();
    };
    auto stem = [](const QString &f) { const QFileInfo i(f); return (i.path() + QLatin1Char('/') + i.completeBaseName()).toLower(); };
    auto once = [&](const Measurement *m) {
        for (const Measurement *f : fresh)
            if (f->technique == m->technique && f->part == m->part && ((!m->file.isEmpty() && f->file != m->file && stem(f->file) == stem(m->file)) || sameNumbers(*f, *m))) {
                c->notes << QStringLiteral("%1: %2 and %3 are one acquisition; counted once.").arg(techniqueName(m->technique), f->file.section(QLatin1Char('/'), -1), m->file.section(QLatin1Char('/'), -1));
                return false;
            }
        return true;
    };
    for (const Measurement *m : ms) {   // an earlier result whose file could not be analysed again: told, never counted
        if (m->stale.isEmpty()) { if (once(m)) fresh << m; }
        else if (hasResult(*m)) c->notes << QStringLiteral("%1%2 (%3): %4; its earlier result is not used for amounts.").arg(techniqueName(m->technique), m->part.isEmpty() ? QString() : QStringLiteral(" ") + m->part, m->file.section(QLatin1Char('/'), -1), m->stale);
    }
    for (const Measurement *m : fresh) {
        if (m->technique != Technique::XRD || m->shares.isEmpty() || m->amountWeight == Weight::NotChecked || m->amountWeight == Weight::NotReportable) continue;
        Observation o;
        o.shares = m->shares, o.care = m->amountWeight != Weight::Full;
        obs << o;
    }
    for (const Measurement *m : fresh) {
        Observation o;
        o.technique = m->technique, o.care = m->weight == Weight::WithCare;
        if (m->weight == Weight::NotReportable) continue;
        if (m->technique == Technique::TGA && (m->mass.atmosphere == QLatin1String("air") || m->mass.atmosphere == QLatin1String("inert"))) o.kind = m->mass.atmosphere == QLatin1String("air") ? Observation::TgaAir : Observation::TgaInert, o.mass = m->mass;   // another gas: no amounts
        else if (m->technique == Technique::EDS && !m->amounts.isEmpty() && m->amountWeight != Weight::NotReportable) o.kind = Observation::Elements, o.elements = m->amounts, o.care |= m->amountWeight == Weight::WithCare;
        else {
            if (m->technique == Technique::EDS && (!m->amountReason.isEmpty() || (!m->amounts.isEmpty() && m->amountWeight == Weight::NotReportable)))
                c->notes << QStringLiteral("EDS%1: not used for amounts. %2 %3").arg(m->part.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(m->part), m->amountReason.isEmpty() ? QStringLiteral("Its element amounts are not reportable.") : m->amountReason, m->amountTodo).trimmed();
            continue;
        }
        if (o.kind == Observation::TgaAir && o.mass.gain >= 1 && !(o.mass.gainMidT >= 300 && o.mass.gainMidT <= 600))
            c->notes << (std::isfinite(o.mass.gainMidT)
                             ? QStringLiteral("%1: its mass gain (half done at %2 °C) is outside 300–600 °C, where LiFePO₄ oxidises; its mass change is not used for amounts.").arg(o.name()).arg(o.mass.gainMidT, 0, 'f', 0)
                             : QStringLiteral("%1: where its mass gain happens is not known (analyse the file again); its mass change is not used for amounts.").arg(o.name()));
        if (o.kind != Observation::Elements && std::isfinite(o.mass.loss) && o.mass.toT < 600)
            c->notes << QStringLiteral("%1 up to %2 °C: too short for amounts (600 °C or more needed); its mass loss is not used.").arg(o.name()).arg(o.mass.toT, 0, 'f', 0);
        obs << o;
    }
    QVector<Unknown> u;
    for (const CompoundRow &r : c->compounds) {
        const Answer a = r.conclusion.answer;
        const bool sign = a == Answer::Present || a == Answer::Open || a == Answer::Undecided || a == Answer::Disagree, wanted = std::isfinite(r.expectedWt) || !r.group.isEmpty();
        if (!sign && !wanted) continue;
        const bool bulk = std::isfinite(r.xrd.wt);
        bool onlyXps = a == Answer::Present || a == Answer::Open;
        for (const Measurement *m : ms) for (const Evidence &e : m->evidence) if (e.seen != Seen::Absent && m->weight != Weight::NotReportable && sameCompound(e.compound, r.compound)) onlyXps &= m->technique == Technique::XPS;
        if (isCarbon(r.compound)) {
            if (bulk) u << Unknown{r.compound, QStringLiteral("graphite"), true, false, true};
            u << Unknown{r.compound, QStringLiteral("carbon black"), false, false, a == Answer::Present && !bulk};
        } else u << Unknown{r.compound, prettyFormula(r.compound), !isPolymer(r.compound), onlyXps && !bulk && !isPolymer(r.compound), bulk || a == Answer::Present};
    }
    c->composition = solveComposition(u, obs);
    // "100.0 if nothing else is there" is true by definition: no amount
    for (CompoundAmount &a : c->composition.compounds) if (a.ifBySum && a.ifWt.lo2 > 99) a.without.clear(), a.ifWt = Range(), a.ifBySum = false;
    // a run that is there but whose gas nobody stated: state it, do not measure again
    if (std::any_of(ms.cbegin(), ms.cend(), [](const Measurement *m) { return m->technique == Technique::TGA && m->weight != Weight::NotReportable && m->mass.atmosphere.isEmpty() && std::isfinite(m->mass.loss); })) {
        auto have = [](QString *s) { if (s->contains(QLatin1String("TGA"))) *s = QStringLiteral("stating the gas of the TGA run that is here"); };
        for (CompoundAmount &a : c->composition.compounds) have(&a.advice);
        for (CompoundAmount &a : c->composition.forms) have(&a.advice);
        for (Together &t : c->composition.together) have(&t.advice);
    }
    const Composition &k = c->composition;
    if (!k.valid) return;
    for (CompoundRow &r : c->compounds)
        for (const CompoundAmount &a : k.compounds) {
            if (!sameCompound(a.compound, r.compound)) continue;
            r.amount = a;
            QStringList t;
            const bool layer = std::any_of(u.cbegin(), u.cend(), [&](const Unknown &x) { return x.surface && sameCompound(x.compound, a.compound); });
            const QString by = a.from.join(QStringLiteral(" + "));
            if (layer) t << QStringLiteral("Only XPS shows it: taken as a surface layer, a few wt% at most (assumed).");
            else if (a.conflict) t << QStringLiteral("The methods contradict each other: the range covers what each of them says.");
            else if (a.wt.decided) t << QStringLiteral("From %1%2.").arg(by, a.bySum ? QStringLiteral("; * only if nothing else is in the sample (sum 100 %)") : QString());
            else if (!a.without.isEmpty()) t << QStringLiteral("%1 wt% if there is no %2%3. With it: %4 wt%.").arg(rangeCell(a.ifWt), a.without.join(QStringLiteral(" and no ")),
                                                                 a.ifBySum ? QStringLiteral(" and nothing else that no method sees") : QString(), rangeCell(a.wt)) + (a.advice.isEmpty() ? QString() : QStringLiteral(" To settle it: %1.").arg(a.advice));
            else if (!a.shown && a.wt.lo2 < 0.5) t << QStringLiteral("No measurement here shows it: up to %1 wt%.").arg(a.wt.hi2, 0, 'f', 0) + (a.advice.isEmpty() ? QString() : QStringLiteral(" To settle it: %1.").arg(a.advice));
            else t << QStringLiteral("Not decided by the measurements.") + (a.advice.isEmpty() ? QString() : QStringLiteral(" %1 would tell.").arg(a.advice));
            if (a.compound == r.compound && isCarbon(a.compound)) for (const CompoundAmount &f : k.forms) t << QStringLiteral("%1: %2 wt%.").arg(f.name, rangeCell(f.wt));
            if (std::isfinite(r.expectedWt)) {
                const double e = r.expectedWt, tol = std::max(1.0, a.wt.decided ? 2 * a.wt.s() : 0.0);
                const bool less = std::min(a.wt.lo2, a.wt.v - tol) > e, more = std::max(a.wt.hi2, a.wt.v + tol) < e;
                t << QStringLiteral("Expected %1 wt%: %2.").arg(e, 0, 'f', e < 9.95 ? 1 : 0).arg(less ? QStringLiteral("there is more") : more ? QStringLiteral("there is less")
                        : a.wt.decided ? QStringLiteral("as expected") : !a.without.isEmpty() && std::abs(a.ifWt.v - e) <= std::max(1.0, 2 * a.ifWt.s()) ? QStringLiteral("as expected if there is no %1").arg(a.without.join(QStringLiteral(" and no "))) : QStringLiteral("possible, not shown"));
            }
            r.amountText = t.join(QLatin1Char(' '));
        }
    for (CompoundRow &r : c->compounds)   // what the amount rests on
        if (std::any_of(r.amount.from.cbegin(), r.amount.from.cend(), [](const QString &f) { return f.startsWith(QLatin1String("TGA")); }))
            if (const QString n = polymerNote(r.compound); !n.isEmpty()) r.amountText += QLatin1Char(' ') + n;
    // carbon black keeps other amounts open: it gets its own row
    if (std::any_of(k.compounds.cbegin(), k.compounds.cend(), [](const CompoundAmount &a) { return a.without.contains(QStringLiteral("carbon black")); }))
        for (const CompoundAmount &f : k.forms) {
            if (f.name != QLatin1String("carbon black")) continue;
            CompoundRow r;
            r.compound = QStringLiteral("carbon black (amorphous)"), r.amount = f, r.amount.compound = r.compound, r.amount.without.clear();
            r.amountText = QStringLiteral("Nothing here can see how much there is: XRD does not show it, and Raman and XPS show carbon but not how much. Up to %1 wt%.").arg(f.wt.hi2, 0, 'f', 0)
                           + (f.advice.isEmpty() ? QString() : QStringLiteral(" To settle it: %1.").arg(f.advice));
            c->compounds << r;
        }
    for (const Clash &x : k.clashes) c->notes << x.text;
    for (const Together &t : k.together) {
        const QString last = t.names.last();
        c->notes << QStringLiteral("%1 and %2: together %3 wt%%4.").arg(t.names.mid(0, t.names.size() - 1).join(QStringLiteral(", ")), last, rangeCell(t.wt) + (t.bySum ? QStringLiteral(" *") : QString()),
                                                                 t.advice.isEmpty() ? QString() : QStringLiteral("; %1 would separate them").arg(t.advice));
    }
    if (std::isfinite(k.unseen.v)) c->notes << QStringLiteral("%1 wt% of the sample is seen by no method used here (amorphous?).").arg(rangeCell(k.unseen));
}
}  // namespace

Combined combine(const QStringList &rows, int expected, const QString &composition, const QVector<const Measurement *> &all) {
    Combined c;
    // a measurement whose file is missing (or could not be analysed again) counts in nothing: no amounts, no evidence,
    // no sample count; it is only named
    QVector<const Measurement *> ms;
    QStringList staleNotes;
    for (const Measurement *m : all) {
        if (m->stale.isEmpty()) ms << m;
        else staleNotes << QStringLiteral("%1%2 (%3): %4; its earlier result is not used (no amounts, no evidence).").arg(techniqueName(m->technique), m->part.isEmpty() ? QString() : QStringLiteral(" ") + m->part, m->file.section(QLatin1Char('/'), -1), m->stale);
    }
    QVector<Part> parts;
    QString unread;
    if (!parseComposition(composition, &parts, &unread, true) && !unread.isEmpty()) c.notes << QStringLiteral("Expected composition: %1. This entry is left out.").arg(unread);
    const Measurement *xrd = nullptr, *xps = nullptr;   // the best of each: amounts of two measurements are not mixed
    auto better = [](const Measurement *m, const Measurement *old) { return !old || (m->amountWeight == Weight::Full && old->amountWeight != Weight::Full); };
    for (const Measurement *m : ms) {
        if (m->amountWeight == Weight::NotChecked || m->amountWeight == Weight::NotReportable) continue;
        if (m->technique == Technique::XRD && !m->shares.isEmpty() && better(m, xrd)) xrd = m;
        if (m->technique == Technique::XPS && !m->amounts.isEmpty() && better(m, xps)) xps = m;
    }
    if (xrd) c.xrdVerdict = xrd->amountVerdict, c.xrdReason = xrd->amountReason;
    if (xps) c.xpsVerdict = xps->amountVerdict, c.xpsReason = xps->amountReason;

    QStringList names = rows;
    for (const Part &p : parts)
        if (std::none_of(names.cbegin(), names.cend(), [&](const QString &n) { return sameCompound(n, p.compound); })) names << p.compound;
    for (int i = 0; i < names.size(); ++i) {
        CompoundRow r;
        r.compound = names[i];
        for (const Part &p : parts) if (sameCompound(p.compound, r.compound)) p.group.isEmpty() ? void(r.expectedWt = (std::isfinite(r.expectedWt) ? r.expectedWt : 0) + p.wt) : void(r.group = p.group);
        // the user's composition says what is expected; without one, the compounds of the chemistry are only looked for
        r.expected = parts.isEmpty() ? i == 0 && expected > 0 : std::isfinite(r.expectedWt) || !r.group.isEmpty();
        if (xrd)
            for (const PhaseShare &p : xrd->shares) {
                if (!sameCompound(p.compound, r.compound)) continue;
                if (r.xrd.compound.isEmpty() || (std::isfinite(p.wt) && !std::isfinite(r.xrd.wt))) r.xrd = p;
                else if (std::isfinite(p.wt) && std::isfinite(r.xrd.wt)) {   // two forms found: the compound is their sum
                    // a form without its σ counts with 20 % of itself (as in the amounts); mol% only when both forms give it
                    auto sOf = [](double v, double sv) { return std::isfinite(sv) ? sv : 0.2 * v; };
                    r.xrd.sWt = std::hypot(sOf(r.xrd.wt, r.xrd.sWt), sOf(p.wt, p.sWt)), r.xrd.wt += p.wt;
                    if (std::isfinite(r.xrd.mol) && std::isfinite(p.mol)) r.xrd.sMol = std::hypot(sOf(r.xrd.mol, r.xrd.sMol), sOf(p.mol, p.sMol)), r.xrd.mol += p.mol;
                    else r.xrd.mol = r.xrd.sMol = NAN;
                    if (r.xrd.mark.isEmpty()) r.xrd.mark = p.mark;
                } else if (!std::isfinite(p.wt) && !std::isfinite(r.xrd.wt)) r.xrd.limit = std::max(r.xrd.limit, p.limit);   // two forms, none found: the weaker limit
            }
        r.conclusion = conclude(r.compound, ms);
        const Conclusion &k = r.conclusion;
        const bool limitTells = std::isfinite(r.expectedWt) && std::isfinite(r.xrd.limit) && !std::isfinite(r.xrd.wt) && xrd->amountWeight == Weight::Full
                                && k.absentBy.contains(Technique::XRD) && r.expectedWt > 2 * r.xrd.limit && crystalline(r.compound);
        const QString limit = std::isfinite(r.xrd.limit) && !std::isfinite(r.xrd.wt) ? QStringLiteral(" XRD would show more than %1 wt% of it, if crystalline.").arg(r.xrd.limit, 0, 'f', 1) : QString();
        switch (k.answer) {
        case Answer::Present:
            r.status = Status::Confirmed;
            r.text = QStringLiteral("By %1.").arg(listed(k.foundBy));
            if (!k.alsoBy.isEmpty()) r.text += QStringLiteral(" Its bands are also in %1 (not checked).").arg(listed(k.alsoBy));
            if (std::isfinite(r.xrd.wt) && sameCompound(r.compound, QStringLiteral("C"))) r.text += QStringLiteral(" Graphite; XRD does not count amorphous carbon.");
            if (!k.absentBy.isEmpty()) r.text += QStringLiteral(" Not seen by %1.").arg(listed(k.absentBy)) + limit;
            break;
        case Answer::Disagree:
            r.status = Status::Contradicted;
            r.text = k.why;
            break;
        case Answer::RuledOut:
            // XRD sees only crystals: a limit bounds the crystalline part, never the whole amount
            r.status = !r.expected ? Status::NotFound : Status::NotSeen;
            r.text = QStringLiteral("Not seen by %1%2.").arg(listed(k.absentBy), k.certain ? QString() : QStringLiteral(", not certain")) + limit;
            if (limitTells && k.certain)
                r.text += QStringLiteral(" %1 wt% expected: if it is there, it is amorphous; measure it by another method (EDS, TGA).").arg(r.expectedWt, 0, 'f', 1);
            break;
        case Answer::Open:
        case Answer::Undecided:
        case Answer::NoData:
            r.text = (k.answer == Answer::NoData ? QStringLiteral("No method used here tells.") : k.why) + QLatin1Char(' ') + couldTell(r.compound, ms);
            break;
        }
        if (!r.xrd.note.isEmpty()) r.text += QStringLiteral(" XRD: %1 %2, their lines are nearly the same.").arg(prettyFormula(r.compound), r.xrd.note);
        c.compounds << r;
    }

    // measurements of two samples (one file that holds several) never enter one composition: the user says which is which
    QString samples;
    for (Technique t : {Technique::XRD, Technique::XPS, Technique::EDS, Technique::TGA, Technique::Raman, Technique::IR}) {
        QStringList p;
        for (const Measurement *m : ms) if (m->technique == t && !m->part.isEmpty() && !p.contains(m->part)) p << m->part;
        if (p.size() > 1 && samples.isEmpty()) samples = QStringLiteral("%1 of %2 samples (%3)").arg(techniqueName(t)).arg(p.size()).arg(p.join(QStringLiteral(", ")));
    }
    if (!samples.isEmpty()) {
        c.composition.why = QStringLiteral("No amounts: this stage holds %1. Remove the measurements of the other samples, or move each to its own stage; then the amounts are calculated.").arg(samples);
        c.notes << c.composition.why;
    } else {
        composeAmounts(&c, ms);
        if (!c.composition.valid && !c.composition.why.isEmpty()) c.notes.prepend(c.composition.why);
    }
    c.notes << staleNotes;
    QStringList told;
    for (const Part &p : parts) if (!p.group.isEmpty() && !told.contains(p.group)) told << p.group, c.notes << QStringLiteral("Expected: %1, %2 wt%%3.").arg(p.group).arg(p.groupWt, 0, 'f', 1).arg(p.group.contains(QLatin1String(" or ")) ? QString() : QStringLiteral(" together"));

    // elements, all without H: XPS does not see it
    QMap<QString, ElementRow> el;
    auto row = [&](const QString &e) -> ElementRow & { ElementRow &r = el[e]; r.element = e; return r; };
    QSet<QString> mixed;
    if (xrd || xps) {
        double sum = 0;
        for (const Part &p : parts) {
            const auto n = atomsOf(p.compound);
            for (auto it = n.cbegin(); it != n.cend(); ++it) {
                if (it.key() == QLatin1String("H")) continue;
                const double v = p.wt / massOfAtoms(n) * it.value();
                ElementRow &r = row(it.key());
                r.expected = (std::isfinite(r.expected) ? r.expected : 0) + v, sum += v;
            }
        }
        for (ElementRow &r : el) r.expected *= 100 / sum;
        if (xrd) {
            double h = 0;
            for (const Amount &a : xrd->amounts) if (a.element == QLatin1String("H")) h += a.at;
            for (const Amount &a : xrd->amounts)
                if (a.element != QLatin1String("H") && h < 99) row(a.element).xrd = a.at * 100 / (100 - h), row(a.element).sXrd = a.s * 100 / (100 - h);
        }
        if (xps)
            for (const Amount &a : xps->amounts) {
                const double share = xps->amountWeight == Weight::Full ? 0.1 : 0.2;   // typical for tabulated sensitivity factors
                ElementRow &r = row(a.element);
                r.xps = (std::isfinite(r.xps) ? r.xps : 0) + a.at;
                if (std::isfinite(a.s)) r.sXps = std::hypot(std::isfinite(r.sXps) ? r.sXps : 0, a.s);
                else r.sXps = std::max(0.5, r.xps * share), c.xpsSigma = QStringLiteral("± of XPS: assumed, %1 % of the value; its program gives none.").arg(100 * share, 0, 'f', 0);
                if (a.mixed) mixed << a.element;
            }
    }
    const bool haveExpected = !parts.isEmpty();
    for (ElementRow &r : el) {
        const double sx = std::isfinite(r.sXrd) ? r.sXrd : 0;
        auto differ = [](double d, double s) { return std::abs(d) > std::max(2.0, 2 * s); };
        auto more = [](double d) { return QStringLiteral("%1 at.% %2").arg(std::abs(d), 0, 'f', 0).arg(d > 0 ? QStringLiteral("more") : QStringLiteral("less")); };
        const double plan = haveExpected ? (std::isfinite(r.expected) ? r.expected : 0) : NAN;
        QStringList say;
        const double ref = haveExpected ? plan : !xrd ? NAN : std::isfinite(r.xrd) ? r.xrd : 0;
        if (std::isfinite(r.xps) && std::isfinite(ref)) {
            const double d = r.xps - ref;
            if (differ(d, std::hypot(r.sXps, haveExpected ? 0 : sx)))
                say << QStringLiteral("XPS %1 than %2: %3").arg(more(d), haveExpected ? QStringLiteral("expected") : QStringLiteral("XRD"),
                            mixed.contains(r.element) ? QStringLiteral("may its line be another element's?")
                            : d < 0 ? QStringLiteral("covered by a surface layer?")
                            : r.element == QLatin1String("C") ? QStringLiteral("carbon from the air, or a surface layer?") : QStringLiteral("surface layer?"));
        }
        if (xrd && haveExpected) {
            const double d = (std::isfinite(r.xrd) ? r.xrd : 0) - plan;
            if (differ(d, sx))
                say << QStringLiteral("XRD %1 than expected: %2").arg(more(d), d < 0 ? QStringLiteral("in an amorphous part, which XRD does not show?")
                            : plan > 0 ? QStringLiteral("other parts amorphous?") : QStringLiteral("a phase that was not expected?"));
        }
        if (!say.isEmpty()) r.text = r.element + QStringLiteral(": ") + say.join(QStringLiteral("; "));
        c.elements << r;
    }
    std::stable_sort(c.elements.begin(), c.elements.end(), [](const ElementRow &a, const ElementRow &b) {
        auto v = [](const ElementRow &r) { return std::isfinite(r.expected) ? 1000 + r.expected : std::isfinite(r.xrd) ? r.xrd : std::isfinite(r.xps) ? r.xps - 1000 : -2000; };
        return v(a) > v(b);
    });

    QSet<int> used;
    for (const Measurement *m : ms) if (m->weight != Weight::NotReportable) used << int(m->technique);
    if (used.contains(int(Technique::XRD))) c.cannotSee << QStringLiteral("XRD: only crystalline phases; the amorphous share is unknown, H and Li are weak.");
    if (used.contains(int(Technique::XPS))) c.cannotSee << QStringLiteral("XPS: only the top 5–10 nm; no H or He; lines of two elements can overlap.");
    if (used.contains(int(Technique::TGA))) c.cannotSee << QStringLiteral("TGA: only mass changes; not which compound.");
    if (used.contains(int(Technique::EDS))) c.cannotSee << QStringLiteral("EDS: no H, He, Li or Be; not which compound.");
    if (used.contains(int(Technique::IR))) c.cannotSee << QStringLiteral("IR: bands, not amounts; metals are silent.");
    if (used.contains(int(Technique::Raman))) c.cannotSee << QStringLiteral("Raman: bands, not amounts; metals are silent, fluorescence can hide bands.");
    return c;
}

QJsonObject combinedObject(const Combined &c) {
    QJsonArray comp, el;
    for (const CompoundRow &r : c.compounds) {
        QJsonObject o{{"compound", r.compound}, {"expected", r.expected}, {"expected_wt", num(r.expectedWt)}, {"answer", answerName(r.conclusion.answer)},
                      {"certain", r.conclusion.certain}, {"status", statusName(r.status)}, {"text", r.text}};
        QJsonArray by, no, also;
        for (Technique t : r.conclusion.alsoBy) also << techniqueName(t);
        for (Technique t : r.conclusion.foundBy) by << techniqueName(t);
        for (Technique t : r.conclusion.absentBy) no << techniqueName(t);
        o["found_by"] = by, o["not_seen_by"] = no, o["seen_not_checked"] = also;
        if (!r.xrd.compound.isEmpty())
            o["xrd"] = QJsonObject{{"wt", num(r.xrd.wt)}, {"wt_sigma", num(r.xrd.sWt)}, {"mol", num(r.xrd.mol)}, {"mol_sigma", num(r.xrd.sMol)}, {"below_wt", num(r.xrd.limit)}, {"note", r.xrd.note}, {"rough", r.xrd.mark}};
        if (!r.amount.compound.isEmpty()) {
            const CompoundAmount &a = r.amount;
            // methods that contradict each other: no joint value, only the range that covers each of them
            o["amount"] = QJsonObject{{"wt", a.conflict ? QJsonValue() : num(a.wt.v)}, {"wt_sigma", a.conflict ? QJsonValue() : num(a.wt.s())}, {"wt_low", num(a.wt.lo2)}, {"wt_high", num(a.wt.hi2)}, {"mol", a.conflict ? QJsonValue() : num(a.mol.v)}, {"mol_low", num(a.mol.lo2)}, {"mol_high", num(a.mol.hi2)},
                                      {"decided", a.wt.decided}, {"only_if_nothing_else", a.bySum}, {"contradiction", a.conflict}, {"from", QJsonArray::fromStringList(a.from)}, {"text", r.amountText}};
        }
        comp << o;
    }
    for (const ElementRow &r : c.elements)
        el << QJsonObject{{"element", r.element}, {"expected_at", num(r.expected)}, {"xrd_at", num(r.xrd)}, {"xrd_sigma", num(r.sXrd)}, {"xps_at", num(r.xps)}, {"xps_sigma", num(r.sXps)}, {"text", r.text}};
    QJsonArray at;
    for (const ElementTotal &e : c.composition.elements) at << QJsonObject{{"element", e.element}, {"at", num(e.at.v)}, {"low", num(e.at.lo2)}, {"high", num(e.at.hi2)}, {"decided", e.at.decided}};
    return {{"format", "librematerials-combined 1"}, {"all_methods_at", at}, {"all_methods_notes", QJsonArray::fromStringList(c.notes)}, {"all_methods_basis", "whole sample; low and high: 2 sigma; at.% without H"}, {"all_methods_valid", c.composition.valid}, {"all_methods_why", c.composition.why}, {"all_methods_chi2", num(c.composition.chi2)}, {"compounds", comp}, {"elements", el}, {"cannot_see", QJsonArray::fromStringList(c.cannotSee)},
            {"elements_basis", "at.% without H; XRD: crystalline part of the bulk; XPS: top 5-10 nm"},
            {"xrd_amounts", QJsonObject{{"verdict", c.xrdVerdict}, {"reason", c.xrdReason}}}, {"xps_amounts", QJsonObject{{"verdict", c.xpsVerdict}, {"reason", c.xpsReason}, {"sigma", c.xpsSigma}}}};
}

QString combinedText(const Combined &c) {
    QString t;
    if (c.composition.valid) {
        t = QStringLiteral("AMOUNTS, whole sample, from all methods together (wt%; mol%)\n");
        for (const CompoundRow &r : c.compounds)
            if (!r.amount.compound.isEmpty()) t += QStringLiteral("%1: %2; %3. %4\n").arg(prettyFormula(r.compound), amountOf(r), r.amount.mol.decided || r.amount.mol.v >= 0 ? rangeCell(r.amount.mol) : QStringLiteral("–"), r.amountText);
        for (const QString &n : c.notes) t += n + QLatin1Char('\n');
        QStringList at;
        for (const ElementTotal &e : c.composition.elements) at << e.element + QLatin1Char(' ') + rangeCell(e.at);
        if (!at.isEmpty()) t += QStringLiteral("At.% without H: ") + at.join(QStringLiteral(", ")) + QLatin1Char('\n');
        t += QLatin1Char('\n');
    } else if (!c.composition.why.isEmpty()) {
        t = QStringLiteral("AMOUNTS, whole sample: none. %1\n").arg(c.composition.why);
        for (const QString &n : c.notes) if (n != c.composition.why) t += n + QLatin1Char('\n');   // (a missing file, too)
        t += QLatin1Char('\n');
    } else if (!c.notes.isEmpty()) {
        for (const QString &n : c.notes) t += n + QLatin1Char('\n');
        t += QLatin1Char('\n');
    }
    t += QStringLiteral("COMPOUNDS\n");
    for (const CompoundRow &r : c.compounds) {
        t += QStringLiteral("%1: %2. %3").arg(prettyFormula(r.compound), statusName(r.status), r.text);
        if (std::isfinite(r.xrd.wt)) t += QStringLiteral(" XRD: %1 wt%").arg(wtCell(r.xrd)) + (std::isfinite(r.xrd.mol) ? QStringLiteral(", %1 mol%").arg(amountCell(r.xrd.mol, r.xrd.sMol)) : QString()) + QStringLiteral(" of the crystalline part.");
        t += QLatin1Char('\n');
    }
    if (c.hasXrd()) t += QStringLiteral("Amounts from XRD: %1").arg(c.xrdVerdict) + (c.xrdReason.isEmpty() ? QString() : QStringLiteral(". ") + c.xrdReason) + QLatin1Char('\n');
    if (!c.elements.isEmpty()) {
        auto cell = [](const QString &s) { return (s.isEmpty() ? QStringLiteral("–") : s).leftJustified(14); };
        t += QStringLiteral("\nELEMENTS, at.% without H\n") + cell(QString()).replace(QStringLiteral("–"), QStringLiteral(" ")).left(4) + cell(QStringLiteral("expected")) + cell(QStringLiteral("XRD (bulk)")) + QStringLiteral("XPS (surface)\n");
        for (const ElementRow &r : c.elements)
            t += r.element.leftJustified(4) + cell(amountCell(r.expected, NAN)) + cell(amountCell(r.xrd, r.sXrd)) + (std::isfinite(r.xps) ? amountCell(r.xps, r.sXps) : QStringLiteral("–")) + QLatin1Char('\n');
        if (!c.xpsSigma.isEmpty()) t += c.xpsSigma + QLatin1Char('\n');
        for (const ElementRow &r : c.elements) if (!r.text.isEmpty()) t += r.text + QLatin1Char('\n');
    }
    if (!c.cannotSee.isEmpty()) t += QStringLiteral("\nWHAT THE METHODS CANNOT SEE\n") + c.cannotSee.join(QLatin1Char('\n')) + QLatin1Char('\n');
    return t;
}

}  // namespace lm
