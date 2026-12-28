#include "core/samplemodel.h"

#include "core/formula.h"

#include <QHash>
#include <cmath>

namespace lm {

QString techniqueName(Technique t) {
    switch (t) {
    case Technique::XRD: return QStringLiteral("XRD");
    case Technique::XPS: return QStringLiteral("XPS");
    case Technique::EDS: return QStringLiteral("EDS");
    case Technique::Raman: return QStringLiteral("Raman");
    case Technique::IR: return QStringLiteral("IR");
    case Technique::TGA: return QStringLiteral("TGA");
    case Technique::Echem: return QStringLiteral("Electrochemistry");
    case Technique::Cycling: return QStringLiteral("Cycling");
    case Technique::NMR: return QStringLiteral("NMR");
    case Technique::SEM: return QStringLiteral("SEM");
    case Technique::Other: break;
    }
    return QStringLiteral("Other");
}

Weight weightFromVerdict(const QString &verdict) {
    const QString v = verdict.trimmed();
    if (v.compare(QLatin1String("Usable"), Qt::CaseInsensitive) == 0) return Weight::Full;
    if (v.startsWith(QLatin1String("Usable, with care"), Qt::CaseInsensitive)) return Weight::WithCare;
    // LibreXRD: peaks are left that no reference explains, so what was found or not found needs a second technique
    if (v == QLatin1String("Phases not identified") || v == QLatin1String("Phases identified in part")) return Weight::WithCare;
    if (v.startsWith(QLatin1String("Not reportable"), Qt::CaseInsensitive)) return Weight::NotReportable;
    return Weight::NotChecked;
}

QString weightName(Weight w) {
    switch (w) {
    case Weight::Full: return QStringLiteral("Usable");
    case Weight::WithCare: return QStringLiteral("Usable, with care");
    case Weight::NotReportable: return QStringLiteral("Not reportable");
    case Weight::NotChecked: break;
    }
    return QStringLiteral("Not checked");
}

Weight weaker(Weight a, Weight b) {
    auto rank = [](Weight w) { return w == Weight::Full ? 3 : w == Weight::WithCare ? 2 : w == Weight::NotChecked ? 1 : 0; };
    return rank(a) < rank(b) ? a : b;
}

bool hasResult(const Measurement &m) {
    return !m.evidence.isEmpty() || !m.summary.isEmpty() || !m.amounts.isEmpty() || !m.shares.isEmpty() || std::isfinite(m.mass.loss) || std::isfinite(m.mass.net) || std::isfinite(m.mass.water);
}
QString verdictText(const Measurement &m) { return m.verdict.isEmpty() ? weightName(m.weight) : m.verdict; }

QVector<int> Component::children(int stage) const {
    QVector<int> out;
    for (int i = 0; i < stages.size(); ++i)
        if (stages[i].parent == stage) out << i;
    return out;
}

QVector<int> Component::path(int stage) const {
    QVector<int> out;
    for (int s = stage, guard = 0; s >= 0 && s < stages.size() && guard <= stages.size(); s = stages[s].parent, ++guard)
        out.prepend(s);
    return out;
}

Material Material::single(const QString &name) {
    Material m;
    m.name = name;
    Component c;
    c.name = QStringLiteral("material");
    Stage s;
    s.name = QStringLiteral("as received");
    c.stages << s;
    m.components << c;
    return m;
}

bool Component::contains(int ancestor, int stage) const {
    if (ancestor == stage) return true;
    if (stage < 0 || stage >= stages.size()) return false;
    if (stages[stage].parent >= 0 && stages[stage].parent < stage && contains(ancestor, stages[stage].parent)) return true;
    for (int k : stages[stage].mixedWith)
        if (k >= 0 && k < stage && contains(ancestor, k)) return true;
    return false;
}

QString resultLine(const Measurement &m, const QStringList &expected) {
    QStringList asked;
    for (const QString &e : expected) asked << canonicalFormula(e);
    if (m.weight == Weight::NotReportable) return verdictText(m) + (m.weightReason.isEmpty() ? QString() : QStringLiteral(": ") + m.weightReason);
    QStringList found, maybe, absent, known;   // known: a compound with two references (polymorphs) counts once, the best statement
    QHash<QString, Seen> best;
    auto rank = [](Seen x) { return x == Seen::Present ? 3 : x == Seen::Possible ? 2 : x == Seen::Hidden ? 1 : 0; };
    for (const Evidence &e : m.evidence) {
        const QString k = canonicalFormula(e.compound);
        if (!best.contains(k) || rank(e.seen) > rank(best[k])) best[k] = e.seen;
    }
    for (const Evidence &e : m.evidence) {
        QStringList &l = e.seen == Seen::Present ? found : e.seen == Seen::Absent ? absent : maybe;
        const QString key = canonicalFormula(e.compound);
        if (e.seen != best[key] || known.contains(key)) continue;
        known << key;
        if (e.seen == Seen::Absent && !asked.contains(canonicalFormula(e.compound))) continue;
        const QString n = prettyFormula(e.compound);
        if (!l.contains(n)) l << n;
    }
    QStringList r;
    if (!found.isEmpty()) r << QStringLiteral("Found ") + found.join(QStringLiteral(", "));
    if (!maybe.isEmpty()) r << QStringLiteral("could be ") + maybe.join(QStringLiteral(", "));
    if (!absent.isEmpty()) r << QStringLiteral("no ") + absent.join(QStringLiteral(", "));
    if (m.verdict.startsWith(QLatin1String("Phases "))) r.prepend(m.verdict);   // LibreXRD: not identified, or in part
    if (!m.summary.isEmpty()) r.prepend(m.summary);
    if (r.isEmpty() && !m.evidence.isEmpty()) return QStringLiteral("None of the compounds looked for");
    if (r.isEmpty()) return m.weightReason.isEmpty() ? QStringLiteral("Kept, not analysed") : m.weightReason;
    QString t = r.join(QStringLiteral("; "));
    if (!m.summary.isEmpty()) return t;   // may start with a sample's own name
    return t.left(1).toUpper() + t.mid(1);
}

}  // namespace lm
