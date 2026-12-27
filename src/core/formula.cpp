#include "core/formula.h"

#include <QMap>
#include <QRegularExpression>
#include <QSet>

namespace lm {

QString canonicalFormula(const QString &nameOrFormula) {
    QString s = nameOrFormula.trimmed();
    // polymers: repeating unit; Na-CMC with one carboxymethyl group per sugar unit, SBR with 25 wt% styrene (both typical, assumed)
    static const QMap<QString, QString> names{{"cmc", "C8H11NaO7"}, {"na-cmc", "C8H11NaO7"}, {"nacmc", "C8H11NaO7"}, {"cmc (na salt)", "C8H11NaO7"},
                                              {"sbr", "C62H85"}, {"ptfe", "C2F4"}, {"paa", "C3H4O2"},
                                              {"pvdf", "C2H2F2"}, {"graphite", "C"}, {"carbon", "C"},
                                              {"carbon black", "C"}, {"aluminium", "Al"}, {"aluminum", "Al"},
                                              {"copper", "Cu"}};
    const auto n = names.find(s.toLower());
    if (n != names.end()) s = *n;
    s.remove(QLatin1Char(' '));
    // brackets multiplied out, innermost first: Li3Fe2(PO4)3 -> Li3Fe2P3O12
    static const QRegularExpression group(QStringLiteral("\\(((?:[A-Z][a-z]?\\d*(?:\\.\\d+)?)+)\\)(\\d*(?:\\.\\d+)?)")), inside(QStringLiteral("([A-Z][a-z]?)(\\d*(?:\\.\\d+)?)"));
    for (auto g = group.match(s); g.hasMatch(); g = group.match(s)) {
        const double k = g.captured(2).isEmpty() ? 1 : g.captured(2).toDouble();
        QString in;
        for (auto it = inside.globalMatch(g.captured(1)); it.hasNext();) {
            const auto m = it.next();
            in += m.captured(1) + QString::number(k * (m.captured(2).isEmpty() ? 1 : m.captured(2).toDouble()), 'g', 8);
        }
        s.replace(g.capturedStart(), g.capturedLength(), in);
    }
    static const QRegularExpression whole(QStringLiteral("^([A-Z][a-z]?\\d*(\\.\\d+)?)+$"));
    if (!whole.match(s).hasMatch()) return nameOrFormula.trimmed().toLower();
    static const QRegularExpression part(QStringLiteral("([A-Z][a-z]?)(\\d*(?:\\.\\d+)?)"));
    QMap<QString, double> count;
    for (auto it = part.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        count[m.captured(1)] += m.captured(2).isEmpty() ? 1 : m.captured(2).toDouble();
    }
    QStringList order = count.keys();   // alphabetical
    if (count.contains(QStringLiteral("C"))) {
        order.removeAll(QStringLiteral("C"));
        order.removeAll(QStringLiteral("H"));
        if (count.contains(QStringLiteral("H"))) order.prepend(QStringLiteral("H"));
        order.prepend(QStringLiteral("C"));
    }
    QString out;
    for (const QString &e : order) {
        out += e;
        if (count[e] != 1) out += QString::number(count[e], 'g', 6);
    }
    return out;
}

QString plainFormula(const QString &shown) {
    static const QString subs = QStringLiteral("₀₁₂₃₄₅₆₇₈₉");
    static const QString sups = QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻");
    QString out;
    for (const QChar c : shown) {
        if (const int k = subs.indexOf(c); k >= 0) out += QChar('0' + k);
        else if (!sups.contains(c)) out += c;
    }
    return out;
}

QStringList elementsOf(const QString &nameOrFormula) {
    QString c = nameOrFormula.trimmed() == QLatin1String("LixFePO4") ? QStringLiteral("LiFePO4") : nameOrFormula.trimmed();
    c = canonicalFormula(c.remove(QLatin1Char('(')).remove(QLatin1Char(')')));   // Ni(OH)2: which elements, not how many
    QStringList out;
    if (c.isEmpty() || !c[0].isUpper()) return out;
    static const QRegularExpression el(QStringLiteral("[A-Z][a-z]?"));
    for (auto it = el.globalMatch(c); it.hasNext();) out << it.next().captured(0);
    return out;
}

bool isFormula(const QString &nameOrFormula) {
    const QString c = canonicalFormula(nameOrFormula);
    return !c.isEmpty() && c[0].isUpper();
}

namespace {
// elements in the usual order of a formula: most electropositive first (Pauling), "FeLiO4P" -> "LiFePO4"
QString usualOrder(const QString &formula) {
    static const QMap<QString, double> en{
        {"Cs", .79}, {"K", .82}, {"Rb", .821}, {"Ba", .89}, {"Na", .93}, {"Sr", .95}, {"Li", .98}, {"Ca", 1.0}, {"La", 1.1}, {"Ce", 1.12},
        {"Mg", 1.31}, {"Zr", 1.33}, {"Ti", 1.54}, {"Mn", 1.55}, {"Nb", 1.6}, {"Al", 1.61}, {"V", 1.63}, {"Zn", 1.65}, {"Cr", 1.66},
        {"Fe", 1.83}, {"Co", 1.88}, {"Cu", 1.9}, {"Si", 1.901}, {"Ni", 1.91}, {"Ag", 1.93}, {"Sn", 1.96}, {"B", 2.04}, {"Mo", 2.16}, {"P", 2.19},
        {"H", 2.2}, {"W", 2.36}, {"C", 2.55}, {"S", 2.58}, {"N", 3.04}, {"Cl", 3.16}, {"O", 3.44}, {"F", 3.98}};
    static const QRegularExpression whole(QStringLiteral("^([A-Z][a-z]?\\d*(\\.\\d+)?)+$")), part(QStringLiteral("([A-Z][a-z]?)(\\d*(?:\\.\\d+)?)"));
    if (formula == QLatin1String("C")) return QStringLiteral("carbon");
    if (formula == QLatin1String("C2H2F2")) return QStringLiteral("PVDF");
    if (formula == QLatin1String("C8H11NaO7")) return QStringLiteral("Na-CMC");
    if (formula == QLatin1String("C62H85")) return QStringLiteral("SBR");
    if (formula == QLatin1String("C2F4")) return QStringLiteral("PTFE");
    if (formula == QLatin1String("C3H4O2")) return QStringLiteral("PAA");
    if (formula == QLatin1String("PO4")) return QStringLiteral("phosphate");
    if (formula == QLatin1String("CO3")) return QStringLiteral("carbonate");
    if (!whole.match(formula).hasMatch()) return formula;
    static const QMap<QString, QString> usual{   // groups the element order cannot show
        {"HLiO", "LiOH"}, {"H3LiO2", "LiOH·H2O"}, {"H2NiO2", "Ni(OH)2"}, {"H2O5CCu2", "Cu2(OH)2CO3"}, {"F3Na3O8P2V2", "Na3V2(PO4)2F3"}, {"Na3O12P3V2", "Na3V2(PO4)3"},
        {"Fe2Li3O12P3", "Li3Fe2(PO4)3"}};
    if (const auto u = usual.constFind(canonicalFormula(formula)); u != usual.constEnd()) return *u;
    {   // layered oxides with Ni, Mn and Co: the group is known, the exact mixture is the reference's, not the sample's
        static const QRegularExpression el(QStringLiteral("[A-Z][a-z]?"));
        QSet<QString> have;
        for (auto it = el.globalMatch(formula); it.hasNext();) have << it.next().captured(0);
        if (have == QSet<QString>{"Li", "Ni", "Mn", "Co", "O"} && formula.contains(QLatin1Char('.'))) return QStringLiteral("NMC");
    }
    QVector<QPair<double, QString>> p;
    QStringList seen;
    for (auto it = part.globalMatch(formula); it.hasNext();) {
        const auto m = it.next();
        if (!en.contains(m.captured(1)) || seen.contains(m.captured(1))) return formula;   // unknown element, or CH3COOH: as written
        seen << m.captured(1);
        p << qMakePair(en[m.captured(1)], m.captured(0));
    }
    if (seen.contains(QStringLiteral("C")) && seen.contains(QStringLiteral("H"))) return formula;   // organic: C, H first
    std::stable_sort(p.begin(), p.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QString out;
    for (const auto &x : p) out += x.second;
    return out;
}
}  // namespace

QString prettyFormula(const QString &name) {
    if (name == QLatin1String("LixFePO4")) return QStringLiteral("LiₓFePO₄");   // LibreXRD's olivine between LiFePO4 and FePO4
    const QString formula = usualOrder(name);
    static const QString subs = QStringLiteral("₀₁₂₃₄₅₆₇₈₉");
    QString out;
    for (int i = 0; i < formula.size(); ++i) {
        const QChar c = formula[i];
        const bool sub = c.isDigit() && i > 0 && (formula[i - 1].isLetter() || formula[i - 1].isDigit() || formula[i - 1] == QLatin1Char(')') || (formula[i - 1] == QLatin1Char('.') && i > 1 && formula[i - 2].isDigit() && out.size() > 1 && subs.contains(out[out.size() - 2])));
        out += sub ? subs[c.digitValue()] : c;
    }
    return out;
}

}  // namespace lm
