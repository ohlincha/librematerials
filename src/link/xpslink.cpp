#include "link/xpslink.h"

#include "core/assess.h"
#include "core/checks.h"
#include "core/formula.h"
#include "core/load.h"
#include "core/species.h"
#include "core/summary.h"

#include <QSet>
#include <algorithm>
#include <cmath>

static void initPrivateSpecies() { Q_INIT_RESOURCE(lmspecies); }   // a static library: register its resources

namespace lm {
// "label (compound)": the compound in brackets is the key, before the whole name is read as a formula, or
// "Fe³⁺ (FePO₄)" would become Fe2PO4; "Ca(OH)₂" (no space before the bracket) stays one formula
QString xpsSpeciesKey(const QString &name) {
    const QString plain = plainFormula(name).trimmed();
    const int a = plain.indexOf(QStringLiteral(" (")), b = plain.lastIndexOf(QLatin1Char(')'));
    if (a > 0 && b == plain.size() - 1) {
        const QString inner = plain.mid(a + 2, b - a - 2).trimmed();
        return isFormula(inner) && !inner.contains(QLatin1Char(' ')) ? inner : QString();
    }
    return isFormula(plain) ? plain : QString();
}

namespace {

// The battery materials of this program beside LibreXPS's standards (resources/references/species.json).
bool loadSpecies(QString *why) {
    initPrivateSpecies();
    return xps::loadSpeciesFile(QStringLiteral(":/lm-species/species.json"), why);
}

// LibreXPS's species names as compound keys: "Li₂CO₃" → Li2CO3, "Fe³⁺ (FePO₄)" → FePO4, "PVDF"; empty when the
// name is no compound (C-C/C-H, "Cu or Cu₂O")
QString keyOf(const QString &name) { return xpsSpeciesKey(name); }

Weight weightOf(xps::Level l) {   // Change (fine itself, another total is wrong): the number will move
    return l == xps::Level::Ok ? Weight::Full : l == xps::Level::No ? Weight::NotReportable : Weight::WithCare;
}
QString elementOf(const QString &line) { return line.section(QLatin1Char(' '), 0, 0); }

// lines LibreXPS marks (from this level on) for what they are: the peak may belong to another element, or the fit is wrong.
// Marks on totals for other reasons concern the amounts only.
QSet<QString> marked(const xps::Assessment &a, xps::Level least) {
    QSet<QString> l;
    for (const xps::Mark &m : a.marks)
        if (m.level >= least && m.line == xps::base(m.line)   // the species come from the first scans: a fault of a repeat stays there
            && (m.topic == QLatin1String("overlap") || m.place == QLatin1String("line") || m.place == QLatin1String("component"))) l << xps::base(m.line);
    return l;
}

QVector<Evidence> evidenceOf(const xps::Sample &s, const QSet<QString> &bad, const QSet<QString> &doubtful) {   // bad: no evidence; doubtful: no absence from them
    QVector<Evidence> ev;
    QSet<QString> seen;
    const xps::SpeciesReport rep = xps::speciesReport(s);
    for (const xps::SpeciesRow &r : rep.rows) {
        const QString k = keyOf(r.name);
        if (k.isEmpty() || seen.contains(canonicalFormula(k))) continue;
        seen << canonicalFormula(k);
        QStringList where;   // the lines that count; O 1s alone, which nearly every compound shares, names none
        bool own = false;
        for (const QString &w : r.where) {
            const QString line = w.section(QLatin1Char(' '), 0, 1);
            if (bad.contains(line)) continue;
            where << w;
            own |= line != QLatin1String("O 1s");
        }
        if (where.size() < r.where.size()) {   // compared with a line that may be another element: at most a possibility
            if (own) ev << Evidence{k, Seen::Possible, where.join(QStringLiteral(", "))};
            continue;
        }
        // found when its elements were compared and agree; a single line is a possibility
        const bool agreed = r.checked && !r.partial && r.level == xps::Finding::Note;
        QString d = r.where.join(QStringLiteral(", "));
        if (!r.agreement.isEmpty()) d += QStringLiteral(" (") + r.agreement + QStringLiteral(")");
        ev << Evidence{k, agreed ? Seen::Present : Seen::Possible, d};
    }
    // a measured absence at the surface: the compound's main line was fitted and no component lies there
    // (no fitted component anywhere in its range, widened by 0.5 eV for the charge reference)
    QSet<QString> fitted;
    QMultiMap<QString, QVector<double>> energies;   // line: the energies fitted in one region, rising
    QVector<QPair<QString, double>> centres;   // line, eV
    for (const xps::Region &r : s.regions)
        if (r.hasFit() && r.name == xps::base(r.name)) {
            fitted << r.name;
            QVector<double> e;
            for (int i : r.fitted()) e << r.be[i];
            std::sort(e.begin(), e.end());
            energies.insert(r.name, e);
            for (const xps::Component &c : r.components())
                if (std::isfinite(c.centre)) centres << qMakePair(r.name, c.centre);
        }
    for (const xps::SpeciesRef &sp : xps::speciesLibrary()) {
        const QString k = keyOf(QString::fromUtf8(sp.name));
        if (k.isEmpty() || seen.contains(canonicalFormula(k))) continue;
        const xps::SpeciesSite *main = nullptr;
        for (const xps::SpeciesSite &st : sp.sites)
            if (st.trigger && QLatin1String(st.line) != QLatin1String("O 1s")) { main = &st; break; }
        if (!main || !fitted.contains(QString::fromUtf8(main->line)) || doubtful.contains(QString::fromUtf8(main->line))) continue;
        {   // measured there, without a gap?
            bool covered = false;
            for (const QVector<double> &e : energies.values(QString::fromUtf8(main->line))) {   // by one region alone
                bool whole = !e.isEmpty() && e.first() <= main->lo && e.last() >= main->hi;
                for (int i = 1; i < e.size(); ++i) whole &= e[i] - e[i - 1] < 0.5 || e[i] <= main->lo || e[i - 1] >= main->hi;
                covered |= whole;
            }
            if (!covered) continue;
        }
        bool near = false;
        for (const auto &c : centres)
            near |= c.first == QLatin1String(main->line) && c.second >= main->lo - 0.5 && c.second <= main->hi + 0.5;
        if (near) continue;   // something is there: it could be this compound under another name
        seen << canonicalFormula(k);
        ev << Evidence{k, Seen::Absent,
                       QStringLiteral("no %1 component near %2 eV").arg(QString::fromUtf8(main->line)).arg(main->be, 0, 'f', 1)};
    }
    return ev;
}

}  // namespace

QVector<Measurement> measureXps(const QStringList &paths, QStringList *errors) {
    static QString refused;
    static const bool species = loadSpecies(&refused);
    if (!species && errors) *errors << QStringLiteral("The built-in species of battery materials: ") + refused;
    const QStringList files = xps::expandPaths(paths);
    QVector<xps::Sample> samples = xps::loadSamples(files, errors);
    QVector<Measurement> out;
    for (xps::Sample &s : samples) xps::checkSample(&s);
    const QVector<xps::TableMatch> tables = xps::applyTables(samples, files + paths);
    for (int k = 0; k < samples.size(); ++k) {
        const xps::Sample &s = samples[k];
        Measurement m;
        m.file = s.file;
        m.technique = Technique::XPS;
        if (std::none_of(s.regions.cbegin(), s.regions.cend(), [](const xps::Region &r) { return r.hasFit(); })) {   // nothing was checked
            m.weightReason = QStringLiteral("No fit in this file.");
            for (const xps::Finding &f : s.findings)
                if (f.level == xps::Finding::Stop) { m.weightReason = f.what, m.todo = f.todo; break; }
            out << m;
            continue;
        }
        const xps::Assessment a = xps::assess(s, tables.value(k));
        m.weight = weightOf(a.species.level);
        m.verdict = xps::answerWords(a.species.level);
        m.weightReason = a.species.text, m.todo = a.species.todo;
        m.amountWeight = weightOf(a.amounts.level);
        m.amountVerdict = xps::answerWords(a.amounts.level);
        m.amountReason = a.amounts.text, m.amountTodo = a.amounts.todo;
        QSet<QString> mixed;   // lines whose signal may be another element's
        for (const xps::Mark &k2 : a.marks) if (k2.topic == QLatin1String("overlap") && k2.level >= xps::Level::Check) mixed << xps::base(k2.line);
        for (const xps::TotalRow &t : a.totals)
            if (std::isfinite(t.at)) m.amounts << Amount{elementOf(t.line), t.line, t.at, weaker(m.amountWeight, weightOf(t.level)), t.text, mixed.contains(xps::base(t.line))};
            else if (t.topic == QLatin1String("detection")) m.amounts << Amount{elementOf(t.line), t.line, 0, Weight::NotReportable, t.text};   // measured, no peak
        m.evidence = evidenceOf(s, marked(a, xps::Level::No), marked(a, xps::Level::Check));
        out << m;
    }
    return out;
}

}  // namespace lm
