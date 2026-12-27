#include "core/evidence.h"
#include "core/formula.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace lm {

QString answerName(Answer a) {
    switch (a) {
    case Answer::NoData: return QStringLiteral("No data");
    case Answer::Open: return QStringLiteral("Could be present");
    case Answer::Present: return QStringLiteral("Present");
    case Answer::RuledOut: return QStringLiteral("Not found");
    case Answer::Disagree: return QStringLiteral("Measurements disagree");
    case Answer::Undecided: return QStringLiteral("Not determined");
    }
    return {};
}

QString techniqueScope(Technique t) {
    switch (t) {
    case Technique::XRD: return QStringLiteral("crystalline phases in the bulk, above the detection limit");
    case Technique::XPS: return QStringLiteral("the surface, top few nm");
    case Technique::EDS: return QStringLiteral("elements from B up, about 1 µm deep");
    case Technique::Raman: return QStringLiteral("a micrometre spot; dark samples: near the surface");
    case Technique::IR: return QStringLiteral("molecular groups; ATR: top micrometres");
    case Technique::TGA: return QStringLiteral("the whole specimen, by mass change on heating");
    case Technique::Echem:
    case Technique::Cycling: return QStringLiteral("the electrochemically active material");
    default: break;
    }
    return {};
}

double techniqueDepth(Technique t) {
    switch (t) {
    case Technique::XPS: return 5;
    case Technique::EDS:
    case Technique::Raman:
    case Technique::IR: return 1e3;
    default: return 1e5;
    }
}

bool canRuleOut(Technique t, const QString &compound) {
    if (t == Technique::EDS) {   // H, He, Li, Be: not seen by EDS detectors in practice
        static const QRegularExpression light(QStringLiteral("(H|He|Li|Be)(?![a-z])"));
        if (light.match(compound).hasMatch()) return false;
    }
    return true;
}

namespace {
// settled by one Full, or WithCare from two different techniques
struct Tally {
    bool full = false;
    QSet<int> careTechniques, all, weighed;   // weighed: not the unchecked ones, which never decide
    bool settled() const { return full || careTechniques.size() >= 2; }
    void add(const Measurement &m, bool clear = false) {   // clear: this statement counts as good
        all.insert(int(m.technique));
        if (m.weight == Weight::Full || m.weight == Weight::WithCare) weighed.insert(int(m.technique));
        if (m.weight == Weight::Full || (clear && m.weight == Weight::WithCare)) full = true;
        else if (m.weight == Weight::WithCare) careTechniques.insert(int(m.technique));
    }
};
QString names(const QSet<int> &t) {
    QList<int> l(t.cbegin(), t.cend());
    std::sort(l.begin(), l.end());
    QStringList n;
    for (int k : l) n << techniqueName(Technique(k));
    return n.size() < 2 ? n.join(QString()) : QStringList(n.mid(0, n.size() - 1)).join(QStringLiteral(", ")) + QStringLiteral(" and ") + n.last();
}

// why a measurement that did not find it cannot settle that, short: "the scan needs care: phases not identified"
QString doubt(const Measurement &m) {
    if (m.weight == Weight::NotChecked) return QStringLiteral("%1 results are not checked here").arg(techniqueName(m.technique));
    QString r = m.verdict.startsWith(QLatin1String("Phases ")) ? m.verdict : m.weightReason.section(QStringLiteral(". "), 0, 0).section(QStringLiteral(": "), 0, 0);
    while (r.endsWith(QLatin1Char('.'))) r.chop(1);
    if (r.size() > 1 && r[0].isUpper() && r[1].isLower() && r.section(QLatin1Char(' '), 0, 0).size() > 2) r[0] = r[0].toLower();   // not Li, Fe
    return (m.technique == Technique::XRD ? QStringLiteral("the scan needs care") : QStringLiteral("the %1 result needs care").arg(techniqueName(m.technique)))
           + (r.isEmpty() || r.size() > 100 ? QString() : QStringLiteral(": ") + r);
}

// The elements of the compound that a measurement shows although its species cannot be used, or need care and do not name it.
// Not H, C and O, which are on every surface, nor those a compound found here accounts for (P and Fe next to LiFePO4), nor a
// signal that may be another element's. Empty, too, when one of the compound's elements was measured and is not there.
QStringList elementsShown(const Measurement &m, const QString &compound, const QSet<QString> &accounted) {
    if (m.weight != Weight::NotReportable && m.weight != Weight::WithCare) return {};
    static const QSet<QString> everywhere{"H", "C", "O"};
    QStringList shown;
    for (const QString &el : elementsOf(compound)) {
        if (everywhere.contains(el)) continue;
        bool measured = false, there = false, sure = false;
        for (const Amount &a : m.amounts)
            if (a.element == el) {
                measured = true;
                if (a.at >= 0.1) there = true, sure |= !a.mixed;   // at.%: about what XPS detects
            }
        if (measured && !there) return {};
        if (sure && !accounted.contains(el)) shown << el;
    }
    return shown;
}

// what a technique that did not find it can have missed
QString missed(const QSet<int> &t) {
    QStringList l;
    if (t.contains(int(Technique::XRD))) l << QStringLiteral("XRD does not show a thin layer, an amorphous phase or a small amount");
    if (t.contains(int(Technique::XPS))) l << QStringLiteral("XPS sees only the top few nm");
    if (t.contains(int(Technique::Raman))) l << QStringLiteral("Raman sees only the spots measured");
    if (t.contains(int(Technique::IR))) l << QStringLiteral("IR misses small amounts");
    return l.isEmpty() ? QString() : QStringLiteral(" ") + l.join(QStringLiteral("; ")) + QLatin1Char('.');
}
}  // namespace

Conclusion conclude(const QString &compound, const QVector<const Measurement *> &measurements) {
    Conclusion c;
    c.compound = compound;
    Tally present, absent;
    bool indication = false, seenPresent = false;   // seenPresent: a counted measurement found it
    QStringList doubts;       // why the absences that do not settle it do not
    double depth = INFINITY;  // the least deep method that did not find it
    QSet<int> foundBy, maybeBy, saysMaybe;   // saysMaybe: signals of its own, not merely hidden under others
    for (const Measurement *m : measurements) {
        // the strongest statement this measurement makes about the compound (two references, one formula:
        // e.g. two TiO2 polymorphs)
        const Evidence *e = nullptr;
        auto rank = [](Seen x) { return x == Seen::Present ? 3 : x == Seen::Absent ? 0 : x == Seen::Possible ? 2 : 1; };
        const QString key = canonicalFormula(compound);
        for (const Evidence &x : m->evidence)
            if (canonicalFormula(x.compound) == key && (!e || rank(x.seen) > rank(e->seen) || (x.clear && !e->clear && x.seen == e->seen))) e = &x;
        if (!e) continue;
        if (m->weight == Weight::NotReportable) { ++c.ignored; continue; }
        if (e->seen == Seen::Absent && !canRuleOut(m->technique, compound)) {   // it does not see it: says nothing
            c.why = QStringLiteral("%1 cannot see it.").arg(techniqueName(m->technique));
            continue;
        }
        ++c.counted;
        switch (e->seen) {
        case Seen::Present: present.add(*m, e->clear); foundBy.insert(int(m->technique)); indication = seenPresent = true; break;
        case Seen::Possible: if (m->technique != Technique::TGA) saysMaybe.insert(int(m->technique)); [[fallthrough]];   // a mass-loss step fits many things
        case Seen::Hidden: maybeBy.insert(int(m->technique)); indication = true; break;
        case Seen::Absent:
            absent.add(*m);
            depth = std::min(depth, techniqueDepth(m->technique));
            if (m->weight != Weight::Full && !doubts.contains(doubt(*m))) doubts << doubt(*m);
            break;
        }
    }
    auto sorted = [](const QSet<int> &s) {
        QList<int> l(s.cbegin(), s.cend());
        std::sort(l.begin(), l.end());
        QVector<Technique> t;
        for (int k : l) t << Technique(k);
        return t;
    };
    c.foundBy = sorted(present.weighed), c.alsoBy = sorted(foundBy - present.weighed), c.absentBy = sorted(absent.all - foundBy);
    QStringList shown;    // its elements, seen by a method that sees less deep than those that did not find it
    QSet<int> shownBy;
    bool silent = false;   // its species count, but none of them is this compound
    if (!indication && !absent.all.isEmpty()) {
        QSet<QString> accounted;   // the elements of the compounds that are present
        for (const Measurement *m : measurements)
            for (const Evidence &e : m->evidence)
                if (m->weight != Weight::NotReportable && e.seen == Seen::Present && conclude(e.compound, measurements).answer == Answer::Present)   // it has a sign, so this goes no deeper
                    for (const QString &el : elementsOf(e.compound)) accounted.insert(el);
        for (const Measurement *m : measurements)
            if (techniqueDepth(m->technique) < depth)
                for (const QString &el : elementsShown(*m, compound, accounted)) {
                    shownBy.insert(int(m->technique));
                    silent |= m->weight == Weight::WithCare;
                    if (!shown.contains(el)) shown << el;
                }
    }
    const QSet<int> both = present.weighed & absent.weighed;   // one technique says both, each time with some weight
    if (present.settled()) {
        c.answer = !both.isEmpty() && absent.settled() ? Answer::Disagree : Answer::Present;
        c.why = QStringLiteral("Found by %1.").arg(names(present.weighed));
        if (const QSet<int> also = foundBy - present.weighed; !also.isEmpty()) c.why += QStringLiteral(" Its bands are also in %1 (not checked).").arg(names(also));
        const QSet<int> others = absent.all - foundBy;
        if (c.answer == Answer::Disagree) c.why = QStringLiteral("%1 found it in one measurement and not in another. Compare how the specimens were prepared.").arg(names(both));
        else {
            if (!both.isEmpty()) c.why += QStringLiteral(" A weaker %1 measurement did not find it.").arg(names(both));
            if (!others.isEmpty()) c.why += QStringLiteral(" Not by %1").arg(names(others)) + (missed(others).isEmpty() ? QStringLiteral(".") : QStringLiteral(":") + missed(others));
        }
    } else if (!indication && !absent.all.isEmpty() && !shown.isEmpty()) {
        c.answer = Answer::Undecided;
        c.why = QStringLiteral("Not seen by %1. %2 shows %3 at the surface, but %4.").arg(names(absent.all), names(shownBy), shown.join(QStringLiteral(" and ")),
                                                                                      silent ? QStringLiteral("not in which compound") : QStringLiteral("its species cannot be used here"))
                + missed(absent.all);
    } else if (absent.settled() && !seenPresent && (absent.weighed != QSet<int>{int(Technique::XRD)} || (saysMaybe - absent.weighed).isEmpty())) {   // XRD alone cannot overrule another method's signal
        c.answer = Answer::RuledOut;
        c.why = QStringLiteral("Looked for with %1 and not found.").arg(names(absent.all)) + missed(absent.all);
    } else if (!indication && !absent.all.isEmpty()) {   // no sign of it, but nothing that settles the absence
        c.answer = Answer::RuledOut;
        c.certain = false;
        c.why = QStringLiteral("Not found by %1, but not certain; %2.").arg(names(absent.all), doubts.join(QStringLiteral("; "))) + missed(absent.all);
    } else if (indication) {
        c.answer = Answer::Open;
        QStringList w;
        if (!foundBy.isEmpty()) w << QStringLiteral("%1 suggests it, but not firmly enough alone.").arg(names(foundBy));
        if (const QSet<int> m = maybeBy - foundBy; !m.isEmpty()) w << QStringLiteral("%1 cannot tell.").arg(names(m));
        if (!absent.all.isEmpty()) w << QStringLiteral("Not found by %1.").arg(names(absent.all)) + missed(absent.all);
        c.why = w.join(QLatin1Char(' '));
    }
    return c;
}

}  // namespace lm
