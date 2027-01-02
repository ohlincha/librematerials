// Unit tests: data model, weighting rule, techniques and samples from file and folder names (synthetic names), and the linked cores
// (LibreXRD's calculated example scan; LibreXPS's loader on a missing file). No measurement data.
#include "core/combine.h"
#include "core/formula.h"
#include "core/project.h"
#include "link/pack.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QDir>
#include <QFileInfo>
#include "core/evidence.h"
#include "core/example.h"
#include "core/filing.h"
#include "core/bands.h"
#include "core/formula.h"
#include "core/importer.h"
#include "core/presets.h"
#include "core/project.h"
#include "core/samplemodel.h"
#include "core/tgarules.h"
#include "core/aztec.h"
#include "link/edslink.h"
#include "link/irlink.h"
#include "link/ramanlink.h"
#include "link/thermallink.h"
#include "link/xpslink.h"
#include "link/xrdlink.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextStream>
#include <cmath>
#include <cstdio>

using namespace lm;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

Measurement meas(Technique t, Weight w, const QString &compound, Seen s) {
    Measurement m;
    m.technique = t;
    m.weight = w;
    m.evidence << Evidence{compound, s, {}};
    return m;
}
Answer answer(const QVector<Measurement> &ms, const QString &compound) {
    QVector<const Measurement *> p;
    for (const Measurement &m : ms) p << &m;
    return conclude(compound, p).answer;
}

void testModel() {
    Material m = Material::single(QStringLiteral("sample A"));
    check(m.components.size() == 1 && m.components[0].stages.size() == 1, "single sample: one component, one stage");
    // a history tree: 0 as made → 1 dried → {2 stored in air, 3 stored in Ar} → 4 (cycled, from 3)
    Component &c = m.components[0];
    for (const char *n : {"dried", "stored in air", "stored in Ar", "cycled"}) {
        Stage s;
        s.name = QString::fromUtf8(n);
        c.stages << s;
    }
    c.stages[1].parent = 0;
    c.stages[2].parent = 1;
    c.stages[3].parent = 1;
    c.stages[4].parent = 3;
    check(c.children(1) == QVector<int>({2, 3}), "branches share a parent");
    check(c.path(4) == QVector<int>({0, 1, 3, 4}), "path from first stage");
    c.stages[0].parent = 4;   // a cycle must not hang
    check(c.path(4).size() <= c.stages.size() + 1, "cycle guarded");

    check(weightFromVerdict(QStringLiteral("Usable")) == Weight::Full, "verdict Usable");
    check(weightFromVerdict(QStringLiteral("Usable, with care")) == Weight::WithCare, "verdict with care");
    check(weightFromVerdict(QStringLiteral("Not reportable")) == Weight::NotReportable, "verdict not reportable");
    check(weightFromVerdict(QString()) == Weight::NotChecked, "no checker: not checked");
}

void testRule() {
    const QString F = QStringLiteral("LiF");
    check(answer({}, F) == Answer::NoData, "no data, no conclusion");
    check(answer({meas(Technique::XRD, Weight::Full, F, Seen::Present)}, F) == Answer::Present, "one usable settles");
    check(answer({meas(Technique::XRD, Weight::WithCare, F, Seen::Present)}, F) == Answer::Open, "with care alone does not settle");
    check(answer({meas(Technique::XRD, Weight::WithCare, F, Seen::Present), meas(Technique::XRD, Weight::WithCare, F, Seen::Present)}, F) ==
              Answer::Open, "two with care, same technique, do not settle");
    check(answer({meas(Technique::XRD, Weight::WithCare, F, Seen::Present), meas(Technique::XPS, Weight::WithCare, F, Seen::Present)}, F) ==
              Answer::Present, "with care from two techniques settles");
    check(answer({meas(Technique::XRD, Weight::NotReportable, F, Seen::Present)}, F) == Answer::NoData, "not reportable carries no weight");
    check(answer({meas(Technique::Raman, Weight::NotChecked, F, Seen::Present)}, F) == Answer::Open, "not checked never decides");
    check(answer({meas(Technique::XRD, Weight::Full, F, Seen::Hidden)}, F) == Answer::Open, "hidden: could be present");
    check(answer({meas(Technique::XRD, Weight::Full, F, Seen::Hidden), meas(Technique::XPS, Weight::Full, F, Seen::Absent)}, F) ==
              Answer::RuledOut, "measured absence settles what XRD could not");
    check(answer({meas(Technique::EDS, Weight::Full, F, Seen::Absent)}, F) == Answer::NoData, "EDS does not see Li: it says nothing about LiF");
    check(answer({meas(Technique::EDS, Weight::Full, QStringLiteral("AlF3"), Seen::Absent)}, QStringLiteral("AlF3")) == Answer::RuledOut,
          "EDS rules out a compound it sees");
    check(answer({meas(Technique::XRD, Weight::Full, F, Seen::Present), meas(Technique::XPS, Weight::Full, F, Seen::Absent)}, F) ==
              Answer::Present, "bulk yes, surface no: present, not a contradiction");
    check(answer({meas(Technique::XRD, Weight::Full, F, Seen::Present), meas(Technique::XRD, Weight::Full, F, Seen::Absent)}, F) == Answer::Disagree, "one technique says both: disagree");
    check(answer({meas(Technique::XRD, Weight::Full, F, Seen::Absent), meas(Technique::XPS, Weight::Full, F, Seen::Possible)}, F) == Answer::Open, "XRD alone does not overrule XPS's signal");
    check(!canRuleOut(Technique::EDS, QStringLiteral("LiFePO4")) && canRuleOut(Technique::EDS, QStringLiteral("FePO4")) &&
              canRuleOut(Technique::EDS, QStringLiteral("Hf")) == true,
          "light-element test by element symbol");
}

// docs/conclusions.md is the table of the rule: every cell of it is checked here
Measurement stated(Technique t, const QString &words) {   // "not seen, care", "unusable, F"
    static const QHash<QString, Seen> seen{{"found", Seen::Present}, {"possible", Seen::Possible}, {"hidden", Seen::Hidden}, {"not seen", Seen::Absent}, {"unusable", Seen::Possible}, {"silent", Seen::Possible}};
    static const QHash<QString, Weight> weight{{"good", Weight::Full}, {"care", Weight::WithCare}, {"unchecked", Weight::NotChecked}, {"", Weight::NotReportable}};
    const bool f = words.endsWith(", F");   // XPS shows F
    const QString a = words.section(',', 0, 0).trimmed(), b = (f ? words.chopped(3) : words).section(',', 1).trimmed();
    if (!seen.contains(a) || !weight.contains(b)) std::printf("not understood: %s\n", qPrintable(words)), ++failures;
    Measurement m = meas(t, weight.value(b), QStringLiteral("LiF"), seen.value(a));
    if (a == "silent") m.evidence.clear();   // says nothing about this compound
    if (f) m.amounts << Amount{"F", "F 1s", 22, Weight::NotReportable, {}, false} << Amount{"Li", "Li 1s", 30, Weight::NotReportable, {}, true};
    return m;
}
void testConclusionTable() {
    QFile f(QStringLiteral(LM_DOCS "/conclusions.md"));
    check(f.open(QIODevice::ReadOnly | QIODevice::Text), "docs/conclusions.md");
    int cells = 0;
    auto cell = [&](const QVector<Measurement> &ms, const QString &want, const QString &where) {
        QVector<const Measurement *> p;
        for (const Measurement &m : ms) p << &m;
        const Conclusion c = conclude("LiF", p);
        const QString got = answerName(c.answer) + (c.certain ? "" : "*");
        if (got != want) std::printf("FAIL conclusions.md: %s: %s, the table says %s\n", qPrintable(where), qPrintable(got), qPrintable(want)), ++failures;
        check((c.answer == Answer::NoData) == (c.counted == 0), "counted");
        check(c.answer == Answer::NoData || !c.why.isEmpty(), "every answer has its reason");
        ++cells;
    };
    QStringList head;
    for (QString l : QString::fromUtf8(f.readAll()).split('\n')) {
        if (l.startsWith("##")) head.clear();
        if (!l.startsWith("| ")) continue;
        QStringList c = l.mid(1, l.trimmed().size() - 2).split('|');
        for (QString &x : c) x = x.trimmed();
        if (c[0] == "XRD \\ XPS" || c[0] == "Measurements") { head = c; continue; }
        if (head.size() > 2)
            for (int k = 1; k < c.size(); ++k) {
                QVector<Measurement> ms;
                if (c[0] != "none") ms << stated(Technique::XRD, c[0]);
                if (head[k] != "none") ms << stated(Technique::XPS, head[k]);
                cell(ms, c[k], c[0] + " / " + head[k]);
            }
        else if (head.size() == 2) {
            QVector<Measurement> ms;
            for (const QString &one : c[0].split(" + ")) {
                const QString t = one.section(' ', 0, 0);
                ms << stated(t == "XRD" ? Technique::XRD : t == "XPS" ? Technique::XPS : t == "EDS" ? Technique::EDS : t == "TGA" ? Technique::TGA : t == "IR" ? Technique::IR : Technique::Raman, one.section(' ', 1));
            }
            cell(ms, c[1], c[0]);
        }
    }
    check(cells == 10 * 11 + 25, "every row of docs/conclusions.md was read");

    // the reasons, in words
    Measurement xrd = stated(Technique::XRD, "not seen, care"), xps = stated(Technique::XPS, "unusable, F");
    xrd.verdict = "Phases not identified", xrd.weightReason = "None of the 40 reference(s) is clearly present.";
    check(conclude("LiF", {&xrd}).why.startsWith("Not found by XRD, but not certain; the scan needs care: phases not identified."), "why the absence is not certain");
    xrd.weight = Weight::Full;
    check(conclude("LiF", {&xrd, &xps}).why.startsWith("Not seen by XRD. XPS shows F at the surface, but its species cannot be used here."), "XPS shows F");
    // from the elements, not from the compound's name
    xrd.evidence = {Evidence{"FePO4", Seen::Absent, {}}, Evidence{"Li2CO3", Seen::Absent, {}}, Evidence{"AlF3", Seen::Absent, {}}, Evidence{"Al", Seen::Absent, {}}};
    xps.amounts << Amount{"P", "P 2p", 5, Weight::NotReportable, {}, false} << Amount{"O", "O 1s", 30, Weight::NotReportable, {}, false} << Amount{"C", "C 1s", 30, Weight::NotReportable, {}, false};
    check(conclude("FePO4", {&xrd, &xps}).answer == Answer::Undecided, "P, Fe not measured: FePO4 not determined");
    xrd.evidence << Evidence{"FeLiO4P", Seen::Present, {}};
    check(conclude("FePO4", {&xrd, &xps}).answer == Answer::RuledOut, "LiFePO4 found accounts for the P");
    check(conclude("Li2CO3", {&xrd, &xps}).answer == Answer::RuledOut, "C and O are on every surface, Li 1s may be Fe: nothing about Li2CO3");
    xps.amounts << Amount{"Al", "Al 2p", 8, Weight::NotReportable, {}, false};
    check(conclude("AlF3", {&xrd, &xps}).why.contains("XPS shows Al and F"), "AlF3: both elements");
    check(conclude("Al", {&xrd, &xps}).answer == Answer::Undecided, "Al");
    Measurement care = meas(Technique::XRD, Weight::WithCare, "AlF3", Seen::Present), lif = meas(Technique::XRD, Weight::Full, "LiF", Seen::Absent);
    check(conclude("LiF", {&lif, &xps, &care}).answer == Answer::Undecided, "an AlF3 that is not settled does not account for the F");
    care.weight = Weight::Full;
    check(conclude("LiF", {&lif, &xps, &care}).answer == Answer::RuledOut, "an AlF3 that is present does");
    care.weight = Weight::WithCare, care.evidence << care.evidence[0], care.evidence[1].clear = true;
    check(conclude("AlF3", {&care}).answer == Answer::Present, "two references, the second one clear");
    check(answerQuestion(Question{{}, "LiF", false}, conclude("LiF", {&lif})) == "not seen", "question: settled");
    lif.weight = Weight::WithCare;
    check(answerQuestion(Question{{}, "LiF", false}, conclude("LiF", {&lif})) == "not known", "question: an uncertain absence is no answer");
    Measurement no = meas(Technique::XRD, Weight::NotReportable, "LiF", Seen::Present);
    check(conclude("LiF", {&lif, &xps, &no}).answer == Answer::Undecided, "a finding without weight next to an absence");
    Measurement none = xps;
    for (Amount &a : none.amounts) if (a.element == "F") a.at = 0;
    check(conclude("AlF3", {&xrd, &none}).answer == Answer::RuledOut, "F measured and not there: no AlF3");
    xps.weight = Weight::Full;
    check(conclude("Al", {&xrd, &xps}).answer == Answer::RuledOut, "usable XPS that says nothing about it: XRD decides");
    xps.weight = Weight::WithCare;
    check(conclude("Al", {&xrd, &xps}).why.contains("XPS shows Al at the surface, but not in which compound."), "XPS with care that does not name it");
}

void testFiling() {
    FileSuggestion s = suggestFiling(QStringLiteral("batch 1/XRD/scan1.raw"));
    check(s.technique == Technique::XRD && !s.techniqueFromContent && s.words == QStringList("xrd"), "folder word: XRD");
    s = suggestFiling(QStringLiteral("batch 2\\IR\\pattern.brml"));
    check(s.technique == Technique::XRD && s.techniqueFromContent, "backslashes, .brml decides");
    check(suggestFiling(QStringLiteral("batch 1/E-chem/cell 1.ndax")).technique == Technique::Cycling, ".ndax: cycling");
    check(suggestFiling(QStringLiteral("batch 1/IR/sample.dpt")).technique == Technique::IR, ".dpt in IR");
    s = suggestFiling(QStringLiteral("misc/notes.txt"));
    check(s.technique == Technique::Other && s.words.isEmpty(), "nothing found: nothing suggested");
    for (const char *n : {"XRD", "ir", "Raman", "FT-IR", "E-chem", "Raman spectra", "XPS_data", "SEM-EDS", "TGA results"})
        check(namesOnlyTechnique(QString::fromLatin1(n)), n);
    for (const char *n : {"batch 1", "XRD batch 1", "air", "iron", "Irene", "data", "electrode A", "semi", "XRD 2", ""})
        check(!namesOnlyTechnique(QString::fromLatin1(n)), n);
}

void testLinkedCores() {
    const Measurement m = measureXrdExample();
    check(m.technique == Technique::XRD && m.weight != Weight::NotChecked, "LibreXRD verdict carried as weight");
    bool lfp = false;
    for (const Evidence &e : m.evidence)
        if (e.seen == Seen::Present && e.compound.contains(QStringLiteral("Fe")) && e.compound.contains(QStringLiteral("P"))) lfp = true;
    check(lfp, "LibreXRD example: LiFePO4 present");
    check(verdictText(m) == m.verdict && weightFromVerdict(m.verdict) == m.weight, "LibreXRD's own answer kept");
    check(weightFromVerdict("Phases not identified") == Weight::WithCare && weightFromVerdict("Phases identified in part") == Weight::WithCare, "phases not identified: never decides alone");
    std::printf("xrd example: %s, %d compounds\n", qPrintable(weightName(m.weight)), int(m.evidence.size()));

    QStringList errors;
    const QVector<Measurement> x = measureXps({QStringLiteral("/nonexistent/fit.xlsx")}, &errors);
    check(x.isEmpty(), "LibreXPS linked: a missing file gives no measurement");
}

void testFormula() {
    check(canonicalFormula("LiFePO4") == canonicalFormula("FeLiO4P"), "Hill order and written order match");
    check(canonicalFormula("Li2CO3") == QStringLiteral("CLi2O3"), "carbon first (Hill)");
    check(sameCompound("PVDF", "C2H2F2") && sameCompound("Graphite", "C"), "common names");
    check(!sameCompound("FePO4", "LiFePO4"), "different compounds stay apart");
    check(prettyFormula("LiFePO4") == QStringLiteral("LiFePO₄"), "subscripts");
}

QVector<const Measurement *> stageMeasurements(const Stage &s) {
    QVector<const Measurement *> v;
    for (const Specimen &sp : s.specimens)
        for (const Measurement &m : sp.measurements) v << &m;
    return v;
}

void testExampleAndProject() {
    const Material m = exampleMaterial(measureXrdExample(), measureXrdExample(true));
    const Component &c = m.components.first();
    check(c.stages.size() == 2 && c.children(0).size() == 1 && c.path(1) == QVector<int>({0, 1}), "example: as made and after 100 cycles");
    auto ans = [&](int st, const char *compound) { return conclude(compound, stageMeasurements(c.stages[st])).answer; };
    check(ans(0, "LiFePO4") == Answer::Present && ans(1, "LiFePO4") == Answer::Present, "LiFePO4 present in both (LibreXRD)");
    check(ans(0, "PVDF") == Answer::Present && ans(1, "PVDF") == Answer::Present, "PVDF present in both (XPS)");
    check(ans(0, "LiF") == Answer::RuledOut && ans(1, "LiF") == Answer::Present, "LiF only after cycling");
    check(ans(1, "FePO4") != Answer::RuledOut && ans(1, "FePO4") != Answer::NoData, "cycled: a sign of FePO4");
    check(conclude("Fe2O3", stageMeasurements(c.stages[1])).ignored == 1, "an unreportable XPS is ignored");
    int raman = 0;
    for (const Measurement *x : stageMeasurements(c.stages[0])) raman += x->technique == Technique::Raman && !x->evidence.isEmpty();
    check(raman == 1, "as made: a Raman measurement");
    const Preset p = presetFor("LFP");
    const QStringList rows = compoundRows(p, stageMeasurements(c.stages[0]));
    check(rows.mid(0, p.compounds.size()) == p.compounds, "preset rows first");
    check(!p.compounds.contains("PVDF") && rows.contains("PVDF"), "a binder is no compound of the preset; it has a row when found");
    check(rows.size() < p.compounds.size() + 6, "unexpected absences add no rows");
    for (const Question &q : p.questions) check(!q.text.contains("inder") && !q.text.contains("intact"), "no fixed question about a binder");
    check(answerQuestion(p.questions[0], ans(0, "LiFePO4")) == QStringLiteral("yes"), "LiFePO4 present? yes");

    // from the run to the amounts: mass changes, the project file, and one from before there were any
    const Material full = exampleMaterial(measureXrdExample(), measureXrdExample(true), measureTgaExampleInert(), measureTgaExampleAir(), measureTgaExampleCycled());
    auto near = [](double a, double b, double by) { return std::abs(a - b) < by; };
    {
        const MassChanges n2 = measureTgaExampleInert().mass, air = measureTgaExampleAir().mass;
        check(n2.atmosphere == QLatin1String("inert") && near(n2.water, 1.5, 0.3) && near(n2.loss, 4.0, 0.3) && near(n2.toT, 800, 5), "mass changes in N2");
        check(air.atmosphere == QLatin1String("air") && near(air.water, 1.5, 0.3) && near(air.net, -13.6, 0.6) && near(air.gain, 3.9, 0.5) && near(air.toT, 900, 5), "mass changes in air");
        std::printf("air: water %.2f net %.2f gain %.2f to %.0f\n", air.water, air.net, air.gain, air.toT);
        auto amountsOf = [&](const Material &m, int stage) { const auto s = stageMeasurements(m.components[0].stages[stage]); return combine(compoundRows(p, s), int(p.compounds.size()), m.composition, s); };
        auto cell = [](const Combined &c, const char *n) { for (const CompoundRow &r : c.compounds) if (r.compound == QLatin1String(n)) return r; return CompoundRow(); };
        const Combined open = amountsOf(full, 1), known = amountsOf(full, 0);
        for (const Combined *c : {&open, &known}) for (const CompoundRow &r : c->compounds) if (!r.amount.compound.isEmpty()) std::printf("  %s: %s | %s\n", qPrintable(r.compound), qPrintable(amountOf(r)), qPrintable(r.amountText));
        // review 7: XRD limits do not bound amorphous FePO4, LiF or SiO2, so XRD + TGA alone leave LiFePO4 open and say what would settle it
        check(!cell(open, "LiFePO4").amount.wt.decided && cell(open, "FePO4").amountText.contains("EDS or elemental analysis"), "example: amorphous compounds left open, the method that settles them named");
        check(cell(known, "LiFePO4").amount.wt.decided, "example with TGA in air: decided");
        QTemporaryDir q;
        QString err;
        const QString file = q.filePath("a.json"), old = q.filePath("old.json");
        check(saveProject(full, file, &err), "project written");
        for (const Stage &s : full.components[0].stages) for (const Specimen &sp : s.specimens) for (const Measurement &x : sp.measurements)   // the example's files, so that its results count
            if (!x.file.isEmpty()) { QDir().mkpath(QFileInfo(q.filePath(x.file)).path()); QFile h(q.filePath(x.file)); h.open(QIODevice::WriteOnly); }
        Material back, before;
        check(loadProject(file, &back, &err) && amountOf(cell(amountsOf(back, 0), "LiFePO4")) == amountOf(cell(known, "LiFePO4")), "project file keeps the mass changes");
        QFile f(file), g(old);
        check(f.open(QIODevice::ReadOnly) && g.open(QIODevice::WriteOnly), "files");
        g.write(f.readAll().replace("\"mass_changes\"", "\"not_known_then\"")), g.close();
        check(loadProject(old, &before, &err) && !cell(amountsOf(before, 0), "LiFePO4").amount.wt.decided && cell(amountsOf(before, 0), "LiFePO4").amount.from == QStringList{"XRD"}, "a project file without mass changes: XRD only");
    }

    QTemporaryDir d;
    QString err;
    const QString f = d.filePath("sample.lmproj");
    check(saveProject(m, f, &err), "save");
    Material back;
    check(loadProject(f, &back, &err), "load");
    check(toJson(back, d.path()) == toJson(m, d.path()), "project round trip");
    int refit = 0;
    for (const Measurement *x : stageMeasurements(back.components.first().stages[1])) refit += x->redo == Redo::Refit;
    check(refit == 1, "redo kept");
}

void testEntered() {
    check(sameCompound("Li3Fe2(PO4)3", "Li3Fe2P3O12") && sameCompound("Ca(OH)2", "CaH2O2"), "brackets are multiplied out");
    QVector<Part> p;
    QString why;
    check(parseComposition("LiFePO4 90, Na-CMC 2, SBR 2, PTFE 3, PAA 3", &p, &why) && p.size() == 5, "polymers have a formula");
    check(parseComposition("LiFePO4 90, Na-CMC + SBR 4, PVDF or PTFE 6", &p, &why) && p.size() == 5 && p[1].group.contains("+") && std::abs(p[1].groupWt - 4) < 1e-9 && p[3].group.contains(" or "), "A + B and A or B");
    check(!parseComposition("LiFePO4 90, Unobtainium 10", &p, &why, true) && p.size() == 1 && why.contains("Unobtainium"), "an unknown name is told, the rest is read");
    Measurement n2;   // made up: 4 % lost in N2, and the same with no gas stated
    n2.technique = Technique::TGA, n2.weight = Weight::Full, n2.mass = {"inert", 0, 4, -4, 0, 800};
    n2.evidence << Evidence{"H2O", Seen::Possible, {}};
    auto row = [](const Combined &c, const char *n) { for (const CompoundRow &r : c.compounds) if (sameCompound(r.compound, n)) return r; return CompoundRow(); };
    const Combined cmc = combine({"LiFePO4"}, 1, "LiFePO4 93, Na-CMC 7", {&n2});
    std::printf("CMC: %s | %s\n", qPrintable(amountOf(row(cmc, "Na-CMC"))), qPrintable(row(cmc, "Na-CMC").amountText));
    check(std::abs(row(cmc, "Na-CMC").amount.wt.v - 6.5) < 0.6 && row(cmc, "Na-CMC").amountText.contains("Assumed"), "Na-CMC from its own TGA loss, marked as assumed");
    Measurement gone = n2;   // its file could not be analysed again: told, not counted
    gone.stale = "file missing", gone.file = "/x/run.txt";
    const Combined stl = combine({"LiFePO4"}, 1, "LiFePO4 93, Na-CMC 7", {&gone});
    check(!row(stl, "Na-CMC").amount.wt.decided && !std::isfinite(row(stl, "Na-CMC").amount.wt.v) && stl.notes.join(" ").contains("run.txt): file missing; its earlier result is not used"), "a stale result enters no amounts, and the notes say so");
    Measurement eds;   // review: element amounts marked not reportable enter no composition
    eds.technique = Technique::EDS, eds.weight = Weight::Full, eds.amountWeight = Weight::NotReportable;
    eds.amounts.resize(2), eds.amounts[0].element = "Fe", eds.amounts[1].element = "Al", eds.amounts[0].at = eds.amounts[1].at = 50;
    eds.evidence << Evidence{"Al", Seen::Present, {}};
    const Combined nr = combine({"LiFePO4", "Al"}, 2, {}, {&eds});
    check(!nr.composition.valid && nr.notes.join(" ").contains("not reportable"), "EDS amounts not reportable: no composition, told");
    Measurement two;   // two forms of TiO2, one without σ and mol%: their sum has a finite σ, and no mol%
    two.technique = Technique::XRD, two.weight = two.amountWeight = Weight::Full;
    two.shares = {PhaseShare{"TiO2", 30, 1, 25, 1, NAN, {}, {}}, PhaseShare{"TiO2", 30, NAN, NAN, NAN, NAN, {}, {}}, PhaseShare{"Al", 40, 1, 50, 1, NAN, {}, {}}};
    const Combined poly = combine({"TiO2", "Al"}, 2, {}, {&two});
    check(std::abs(row(poly, "TiO2").xrd.wt - 60) < 1e-9 && std::isfinite(row(poly, "TiO2").xrd.sWt) && std::abs(row(poly, "TiO2").xrd.sWt - std::hypot(1.0, 6.0)) < 1e-9 && !std::isfinite(row(poly, "TiO2").xrd.mol), "two forms: σ never NaN, mol% only when both give it");
    Measurement e1;   // review: two exports of one acquisition count once (not twice, with half the uncertainty)
    e1.technique = Technique::EDS, e1.weight = e1.amountWeight = Weight::Full, e1.file = "/x/map.emsa";
    e1.amounts.resize(4);
    const char *els[] = {"Fe", "P", "O", "Al"};
    const double ats[] = {12, 12, 48, 28};
    for (int i = 0; i < 4; ++i) e1.amounts[i].element = els[i], e1.amounts[i].at = ats[i];
    e1.evidence << Evidence{"Al", Seen::Present, {}} << Evidence{"FePO4", Seen::Possible, {}};
    Measurement x1;   // LiFePO4 shown by its phase
    x1.technique = Technique::XRD, x1.weight = Weight::Full, x1.evidence << Evidence{"LiFePO4", Seen::Present, {}} << Evidence{"Al", Seen::Present, {}};
    Measurement e2 = e1;
    e2.file = "/y/copy.txt";
    const Combined one = combine({"LiFePO4", "Al"}, 2, {}, {&x1, &e1}), dup = combine({"LiFePO4", "Al"}, 2, {}, {&x1, &e1, &e2});
    check(one.composition.valid && dup.composition.compounds.size() == one.composition.compounds.size() && std::abs(dup.composition.compounds[0].wt.s() - one.composition.compounds[0].wt.s()) < 1e-9
              && dup.notes.join(" ").contains("one acquisition; counted once"), "the same acquisition twice: counted once");
    const Combined bad = combine({"LiFePO4"}, 1, "LiFePO4 90, Unobtainium 10", {&n2});
    check(bad.notes.join(' ').contains("Unobtainium"), "the unknown name is in the notes");
    const Combined both = combine({"LiFePO4"}, 1, "LiFePO4 96, Na-CMC + SBR 4", {&n2});
    check(!row(both, "SBR").compound.isEmpty() && !std::isfinite(row(both, "SBR").expectedWt) && both.notes.join(' ').contains("together"), "both polymers are rows, their amount is for both");
    for (const Combined *c : {&cmc, &both}) for (const CompoundRow &r : c->compounds) check(!amountOf(r).startsWith("100"), "no 100 % by definition");
    Measurement none = n2;
    none.mass.atmosphere.clear();
    for (const CompoundRow &r : combine({"LiFePO4"}, 1, "LiFePO4 93, Na-CMC 7", {&none}).compounds) check(!r.amount.advice.contains("TGA in") , "gas not stated: no advice to measure again");
    Material m = Material::single("s"), back;
    m.structures = {"/data/x/own.cif"}, none.mass.atmosphere = "air", none.mass.typed = true;
    m.components[0].stages[0].specimens = {Specimen{"a", {}, {}, {none}}};
    back = fromJson(toJson(m, "/data"), "/data");
    check(back.structures == m.structures && back.components[0].stages[0].specimens[0].measurements[0].mass.typed, "own structures and the set gas are kept in the project");
    m.components[0].stages[0].specimens[0].measurements[0].mass.atmosphere.clear();   // review: a run whose gas is not stated keeps its numbers
    check(std::abs(fromJson(toJson(m, "/data"), "/data").components[0].stages[0].specimens[0].measurements[0].mass.loss - 4) < 1e-9, "gas not stated: the mass changes are saved");
    m.components[0].stages[0].specimens[0].measurements[0].mass.atmosphere = "air";
    QJsonObject old = toJson(m, "/data");
    old.remove("structures");
    check(fromJson(old, "/data").structures.isEmpty() && fromJson(old, "/data").name == "s", "an older project opens");
    {   // missing numbers stay missing; the gas is read whatever its case
        Measurement e;
        e.technique = Technique::EDS, e.weight = Weight::Full, e.amountWeight = Weight::Full;
        e.amounts = {Amount{"Fe", "K", 40, Weight::Full, {}, true, NAN}, Amount{"Al", "K", 5, Weight::Full, {}, true, NAN}};
        Measurement g = none;
        g.mass.water = 0;
        Material p = Material::single("s");
        p.components[0].stages[0].specimens = {Specimen{"a", {}, {}, {g, e}}};
        QByteArray t = QJsonDocument(toJson(p, "/data")).toJson(QJsonDocument::Compact);
        t.replace("\"at\":5", "\"at\":null").replace("\"atmosphere\":\"air\"", "\"atmosphere\":\"Air\"").replace(",\"water\":0", "");
        const Material q = fromJson(QJsonDocument::fromJson(t).object(), "/data");
        const QVector<Measurement> &ms = q.components[0].stages[0].specimens[0].measurements;
        check(ms.size() == 2 && ms[1].amounts.size() == 1 && ms[1].amounts[0].element == "Fe", "an element without a number is left out, not read as 0 at.%");
        check(ms[0].mass.atmosphere == "air" && !std::isfinite(ms[0].mass.water), "\"Air\" is air; missing water loss stays unknown");
    }
    QTemporaryDir d;
    QFile f(d.filePath("run.txt"));
    f.open(QIODevice::WriteOnly);
    f.write("Temperature (C)\tMass (mg)\n");
    for (int t = 30; t <= 800; ++t) f.write(QByteArray::number(t) + '\t' + QByteArray::number(10 - 0.5 / (1 + std::exp(-(t - 460) / 10.0)), 'f', 5) + '\n');
    f.close();
    Measurement x, y;
    QString err;
    check(measureTga(f.fileName(), &x, &err) && measureTga(f.fileName(), &y, &err, "air") && x.mass.atmosphere.isEmpty() && y.mass.atmosphere == "air" && y.mass.typed && !x.mass.typed, "gas of a TGA run set by the user");
    {   // synthetic run: 2 % water (peak 90 °C), 10 % of the weighed mass lost at 460 °C; the same run as a LibreThermal run file
        // whose masses are % of the mass at 120 °C (dry): the amounts count in shares of the weighed specimen all the same
        QJsonArray temp, mass;
        QByteArray txt = "Temperature (C)\tMass (mg)\n";
        for (int t = 30; t <= 800; ++t) {
            const double m = 10 - 0.2 / (1 + std::exp(-(t - 90) / 8.0)) - 1.0 / (1 + std::exp(-(t - 460) / 10.0));
            temp << t, mass << m, txt += QByteArray::number(t) + '\t' + QByteArray::number(m, 'f', 6) + '\n';
        }
        QFile a(d.filePath("weighed.txt"));
        a.open(QIODevice::WriteOnly), a.write(txt), a.close();
        const QJsonObject run{{"format", "librethermal-run"}, {"version", 1}, {"data", QJsonObject{{"temperature_C", temp}, {"mass", mass}, {"massUnit", "mg"}}},
                              {"segments", QJsonArray()}, {"settings", QJsonObject{{"tga", QJsonObject{{"reference", "temperature"}, {"referenceTemp_C", 120}}}}}};
        QFile b(d.filePath("dry.thermal.json"));
        b.open(QIODevice::WriteOnly), b.write(QJsonDocument(run).toJson(QJsonDocument::Indented)), b.close();
        Measurement w, r;
        check(measureTga(a.fileName(), &w, &err, "inert") && measureTga(b.fileName(), &r, &err, "inert"), "TGA: the same synthetic run as text and as a run file with a dry reference");
        check(std::abs(w.mass.water - 2) < 0.1 && std::abs(w.mass.loss - 10) < 0.2 && std::abs(w.mass.net + 10) < 0.2, "TGA: water and loss in % of the weighed mass");
        check(std::abs(r.mass.water - w.mass.water) < 0.02 && std::abs(r.mass.loss - w.mass.loss) < 0.02 && std::abs(r.mass.net - w.mass.net) < 0.02,
              "TGA run file with masses in % of the dry mass: water, loss and net change in % of the weighed mass, as from the text export");
    }
}

void touch(const QTemporaryDir &d, const QStringList &files) {
    for (const QString &f : files) {
        QDir().mkpath(QFileInfo(d.filePath(f)).path());
        QFile h(d.filePath(f));
        h.open(QIODevice::WriteOnly);
        h.write("x");
    }
}

void testOldProject() {   // stages, their names and parents as an earlier version wrote them
    QTemporaryDir d;
    QFile f(d.filePath("old.lmproj"));
    QStringList st;
    const QList<QPair<QString, int>> want{{"as made", -1}, {"cycled", 0}, {"dried", 1}, {"stored", 0}};
    for (const auto &w : want) st << QStringLiteral("{\"name\":\"%1\",\"parent\":%2,\"specimens\":[{\"name\":\"specimen\",\"measurements\":[]}]}").arg(w.first).arg(w.second);
    f.open(QIODevice::WriteOnly);
    f.write(QStringLiteral("{\"format\":\"LibreMaterials project\",\"version\":1,\"name\":\"powder\",\"components\":[{\"name\":\"material\",\"stages\":[%1]}]}").arg(st.join(QLatin1Char(','))).toUtf8());
    f.close();
    Material m;
    QString err;
    check(loadProject(f.fileName(), &m, &err) && m.components.size() == 1 && m.components[0].stages.size() == 4, "an older project opens");
    if (m.components.isEmpty()) return;
    for (int i = 0; i < m.components[0].stages.size(); ++i)
        check(m.components[0].stages[i].name == want[i].first && m.components[0].stages[i].parent == want[i].second, "its stages and parents unchanged");
}

void testImporter() {
    QTemporaryDir d;
    touch(d, {"study/top.xy", "study/batch 10/a.xy", "study/batch 2/XRD/a.xy", "study/batch 2/notes/read me.docx", "study/batch 1/Raman/s1.wdf",
              "study/batch 1/Raman/s1.txt", "study/batch 1/Raman/s1.jpg", "study/electrode A/IR/b.dpt", "study/electrode A/cycled/XRD data/c.xy",
              "study/electrode B/cycled/c.xy", "study/electrode B/d.csv", "study/stored in air 30 d/x.xy", "study/batch 3/NMR/10/fid", "study/batch 3/NMR/10/acqus",
              "study/batch 4/list.docx", "study/.hidden/x.xy"});
    const QVector<ImportRow> rows = scanFolder(d.filePath("study") + "/");
    check(rows.size() == 12, "sidecars attached, hidden skipped");
    QHash<QString, QString> of;
    for (const ImportRow &r : rows) {
        of[r.relative] = r.stage;
        if (r.relative.endsWith("s1.wdf")) check(r.sidecars.size() == 2, "Raman text and picture attached to the .wdf");
    }
    check(of["top.xy"] == "study", "a file in the chosen folder: the folder's name");
    {   // review 13: an EDS text export with the name of an XRD scan is a measurement of its own, not a side file
        QTemporaryDir e;
        touch(e, {"s/sample.brml"});
        QFile t(e.filePath("s/sample.txt"));
        t.open(QIODevice::WriteOnly), t.write("#FORMAT      : EMSA/MAS Spectral Data File\n#VERSION     : 1.0\n"), t.close();
        const QVector<ImportRow> two = scanFolder(e.filePath("s") + "/");
        check(two.size() == 2 && std::none_of(two.cbegin(), two.cend(), [](const ImportRow &r) { return !r.sidecars.isEmpty(); })
                  && std::any_of(two.cbegin(), two.cend(), [](const ImportRow &r) { return r.technique == Technique::EDS; }), "review 13: EDS export beside an XRD scan stays a measurement");
    }
    check(of["batch 2/XRD/a.xy"] == "batch 2" && of["electrode A/IR/b.dpt"] == "electrode A", "a technique's folder belongs to the one above");
    check(of["electrode A/cycled/XRD data/c.xy"] == "electrode A, cycled" && of["electrode B/cycled/c.xy"] == "electrode B, cycled", "two folders of one name: two samples");
    check(of["stored in air 30 d/x.xy"] == "stored in air 30 d", "a folder's name as it is written");
    check(of["batch 3/NMR/10/fid"] == "batch 3", "an NMR experiment's folder is not a sample");
    check(of["batch 2/notes/read me.docx"] == "batch 2" && of["batch 4/list.docx"] == "batch 4", "other files with the measurements above them");
    check(of["electrode B/d.csv"] == "electrode B", "a file of unknown method stays with its own folder");
    check(importStages(rows) == QStringList({"batch 1", "batch 2", "batch 3", "batch 4", "batch 10", "electrode A", "electrode A, cycled", "electrode B", "electrode B, cycled", "stored in air 30 d", "study"}),
          "samples in natural order");
    const QVector<ImportRow> one = scanFolder(d.filePath("study/batch 2/XRD"));
    check(one.size() == 1 && one[0].stage == "batch 2", "the technique's folder itself chosen");
    check(naturalLess("b 2", "B 10") && !naturalLess("b 10", "b 2") && naturalLess("b", "b 1") && !naturalLess("b 1", "b 1") && naturalLess("b 01", "b 1") != naturalLess("b 1", "b 01"), "natural order");
}

void testIr() {
    // a made-up absorbance spectrum: PVDF's two bands and four of LiFePO4's, on a sloping baseline with noise
    QTemporaryDir d;
    const QString f = d.filePath("film.csv");
    QFile h(f);
    h.open(QIODevice::WriteOnly);
    QTextStream t(&h);
    t << "wavenumber,absorbance\n";
    const double bands[][2] = {{1177, 0.5}, {880, 0.3}, {1139, 0.4}, {1056, 0.6}, {973, 0.35}, {637, 0.25}};
    unsigned seed = 7;
    for (double x = 4000; x >= 400; x -= 1) {
        double y = 0.05 + x * 1e-6;
        for (const auto &b : bands) y += b[1] / (1 + std::pow((x - b[0]) / 6, 2));
        seed = seed * 1103515245u + 12345u;
        y += (int((seed >> 16) % 1000) - 500) * 2e-6;   // ±1e-3
        t << x << "," << y << "\n";
    }
    h.close();
    Measurement m;
    QString err;
    check(measureIr(f, &m, &err), "IR spectrum read by LibreIR's reader");
    Seen pvdf = Seen::Absent, lfp = Seen::Absent;
    for (const Evidence &e : m.evidence) {
        if (e.compound == QStringLiteral("PVDF")) pvdf = e.seen;
        if (e.compound == QStringLiteral("LiFePO4")) lfp = e.seen;
    }
    check(pvdf == Seen::Present && lfp == Seen::Present, "IR: PVDF and LiFePO4 bands found");
    if (pvdf != Seen::Present || lfp != Seen::Present) {
        for (const Field &c : m.conditions) std::printf("  %s: %s\n", qPrintable(c.name), qPrintable(c.value));
        for (const Evidence &e : m.evidence) std::printf("  %s %d %s\n", qPrintable(e.compound), int(e.seen), qPrintable(e.detail));
    }
    check(m.weight == Weight::NotChecked, "IR: no checker yet, never decides");
    check(bandEvidence(Technique::IR, {1500.0}, 400, 4000).isEmpty(), "no band, no statement (never an absence)");
}

int seenOf(const Measurement &m, const char *compound) {   // -1: not mentioned
    for (const Evidence &e : m.evidence)
        if (e.compound == QLatin1String(compound)) return int(e.seen);
    return -1;
}

void testRaman() {
    // a made-up Raman spectrum (WiRE-style text export of a .wdf): LiFePO4's three PO4 bands, broad carbon D and G,
    // on a fluorescence slope with noise
    QTemporaryDir d;
    const QString wdf = d.filePath("spot1.wdf"), txt = d.filePath("spot1.txt");
    QFile w(wdf);
    w.open(QIODevice::WriteOnly);
    w.write("WDF1");   // not read: the text export is
    w.close();
    QFile h(txt);
    h.open(QIODevice::WriteOnly);
    QTextStream t(&h);
    t << "#Wave\t#Intensity\n";
    const double bands[][3] = {{949, 800, 8}, {995, 150, 8}, {1067, 200, 10}, {1345, 600, 120}, {1590, 700, 70}};
    unsigned seed = 11;
    for (double x = 3200; x >= 100; x -= 1) {   // descending, as such exports often are
        double y = 2000 + 0.3 * x;
        for (const auto &b : bands) y += b[1] / (1 + std::pow((x - b[0]) / (b[2] / 2), 2));
        seed = seed * 1103515245u + 12345u;
        y += (int((seed >> 16) % 1000) - 500) * 0.02;   // ±10 counts
        t << x << "\t" << y << "\n";
    }
    h.close();
    Measurement m;
    QString err;
    check(!measureRaman(wdf, {}, &m, &err) && err.contains("text export"), "Raman: .wdf without its text export: said so");
    check(measureRaman(wdf, {d.filePath("spot1.jpg"), txt}, &m, &err), "Raman: .wdf read through its text export by LibreRaman's reader");
    const bool ok = seenOf(m, "LiFePO4") == int(Seen::Present) && seenOf(m, "C") == int(Seen::Present);
    check(ok, "Raman: LiFePO4 PO4 bands and carbon D/G found");
    check(seenOf(m, "FePO4") == -1 && seenOf(m, "PVDF") == -1, "Raman: no FePO4 or PVDF statement (not seen says nothing)");
    bool idig = false;
    for (const Field &c : m.conditions) idig |= c.name.startsWith("I_D/I_G");
    check(idig, "Raman: I_D/I_G from LibreRaman's carbon fit");
    if (!ok || !idig) {
        for (const Field &c : m.conditions) std::printf("  %s: %s\n", qPrintable(c.name), qPrintable(c.value));
        for (const Evidence &e : m.evidence) std::printf("  %s %d %s\n", qPrintable(e.compound), int(e.seen), qPrintable(e.detail));
    }
    check(m.file == wdf && m.weight == Weight::NotChecked, "Raman: filed under the .wdf, never decides");
    {   // a series of two spectra (made up): the first shows nothing, the second carbon D and G; both are looked at
        const QString ser = d.filePath("series.csv");
        QFile f(ser);
        f.open(QIODevice::WriteOnly);
        QTextStream u(&f);
        u << "raman_shift_cm1,t=0,t=1\n";
        unsigned r = 7;
        for (double x = 100; x <= 3200; x += 1) {
            double a = 2000 + 0.3 * x, b = a;
            for (const auto &k : bands) if (k[0] > 1300) b += k[1] / (1 + std::pow((x - k[0]) / (k[2] / 2), 2));
            r = r * 1103515245u + 12345u;
            const double e = (int((r >> 16) % 1000) - 500) * 0.02;
            u << x << "," << a + e << "," << b + e << "\n";
        }
        f.close();
        Measurement s2;
        bool told = false;
        check(measureRaman(ser, {}, &s2, &err), "Raman: a series is read");
        for (const Field &c : s2.conditions) told |= c.name == "spectra" && c.value.startsWith("2, all used");
        bool counted = false;
        for (const Evidence &e : s2.evidence) counted |= e.compound == "C" && e.seen == Seen::Present && e.detail.contains("in 1 of 2 spectra");
        check(seenOf(s2, "C") == int(Seen::Present) && told && counted, "Raman: every spectrum of a series is used, carbon in 1 of 2 said");
    }
    // the two phosphates' nu1 bands: 949 is LiFePO4, 959 FePO4, never both
    const QVector<Evidence> fp = bandEvidence(Technique::Raman, {959.0, 1126.0}, 100, 3200);
    check(fp.size() == 1 && fp[0].compound == QLatin1String("FePO4") && fp[0].seen == Seen::Present, "Raman: FePO4 from 959 + 1126, not LiFePO4");
    const QVector<Evidence> pv = bandEvidence(Technique::Raman, {881.0, 1432.0, 2976.0}, 100, 3200);
    check(pv.size() == 1 && pv[0].compound == QLatin1String("PVDF") && pv[0].seen == Seen::Present, "Raman: PVDF from its phase-independent bands");
    check(bandEvidence(Technique::Raman, {1580.0}, 100, 3200).value(0).seen == Seen::Possible, "Raman: G alone: carbon possible");
    check(bandEvidence(Technique::Raman, {}, 100, 3200).isEmpty(), "Raman: no band, no statement (never an absence)");
}

const Evidence *said(const QVector<Evidence> &ev, const char *compound) {
    for (const Evidence &e : ev)
        if (e.compound == QLatin1String(compound)) return &e;
    return nullptr;
}

void testTga() {
    // the rules alone
    check(std::abs(lfpOxidationGainPct() - 5.07) < 0.01, "TGA: full LiFePO4 oxidation gains 5.07 %");
    TgaData d;
    d.atmosphere = TgaAtmosphere::Inert;
    d.steps << TgaStepData{80, 95, 110, 1.0} << TgaStepData{440, 470, 495, 4.0};
    QVector<Evidence> ev = tgaEvidence(d);
    check(said(ev, "H2O") && said(ev, "PVDF") && !said(ev, "C"), "TGA inert: water and PVDF possible, no carbon burn-off");
    bool allPossible = true;
    for (const Evidence &e : ev) allPossible &= e.seen == Seen::Possible && e.detail.contains("[");
    check(allPossible, "TGA: only ever possible, always with its source");
    d.atmosphere = TgaAtmosphere::Air;
    ev = tgaEvidence(d);
    check(said(ev, "PVDF") && said(ev, "C"), "TGA air: a step at 470 °C may be binder or carbon");
    d.steps.clear();
    check(tgaEvidence(d).isEmpty(), "TGA: no step, no statement (never an absence)");
    d.gainPct = 3.0, d.gainFromT = 300, d.gainToT = 400, d.gainMidT = 340;
    ev = tgaEvidence(d);   // kept: said() points into it
    const Evidence *g = said(ev, "LiFePO4");
    check(g && g->detail.contains("at least 59 %"), "TGA air: a gain at 300-400 °C: LiFePO4 possible, lower bound of its share");
    d.atmosphere = TgaAtmosphere::Inert;
    check(!said(tgaEvidence(d), "LiFePO4"), "TGA inert: a gain says nothing (buoyancy, not oxidation)");
    d.atmosphere = TgaAtmosphere::Unknown;
    check(!said(tgaEvidence(d), "LiFePO4") && !said(tgaEvidence(d), "C"), "TGA atmosphere not stated: no oxygen reactions");
    d.atmosphere = TgaAtmosphere::Air, d.gainMidT = 700;
    check(!said(tgaEvidence(d), "LiFePO4"), "TGA: a gain outside 300-600 °C says nothing");

    // the link: LibreThermal's own simulator and synthetic run through its analysis and checks
    const Measurement in = measureTgaExampleInert();
    check(in.technique == Technique::TGA && in.weight == Weight::Full, "TGA example inert: LibreThermal's checks pass");
    check(said(in.evidence, "H2O") && said(in.evidence, "PVDF") && !said(in.evidence, "C") && !said(in.evidence, "LiFePO4"),
          "TGA example inert: water + PVDF steps found by LibreThermal");
    const Measurement air = measureTgaExampleAir();
    check(said(air.evidence, "LiFePO4") && said(air.evidence, "C") && said(air.evidence, "H2O"), "TGA example air: gain + carbon burn-off");
    bool residue = false, step = false;
    for (const Field &f : air.conditions) residue |= f.name == "residue", step |= f.name == "step 1" && f.value.contains("onset");
    check(residue && step, "TGA: steps and residue in the conditions");

    // a text export (made up): nitrogen, 10 K/min, one step near 470 °C
    QTemporaryDir dir;
    const QString csv = dir.filePath("run.csv");
    {
        QFile f(csv);
        f.open(QIODevice::WriteOnly);
        QTextStream t(&f);
        t << "Sample mass: 10 mg\nAtmosphere: Nitrogen\nBuoyancy correction: applied\n\nTime (s),Temperature (°C),Weight (mg)\n";
        unsigned seed = 5;
        for (int s = 0; s <= 4620; ++s) {
            const double T = 30 + s / 6.0;
            seed = seed * 1103515245u + 12345u;
            const double m = 10 * (1 - 0.04 / (1 + std::exp(-(T - 470) / 10))) + (int((seed >> 16) % 100) - 50) * 2e-5;
            t << s << "," << T << "," << m << "\n";
        }
    }
    Measurement m;
    QString err;
    check(measureTga(csv, &m, &err), "TGA: text export read by LibreThermal's reader");
    check(m.file == csv && said(m.evidence, "PVDF") && !said(m.evidence, "C"), "TGA text export: PVDF step in nitrogen");
    {   // a DSC run only (made up): rejected with a plain reason
        const QString dsc = dir.filePath("dsc.csv");
        QFile f(dsc);
        f.open(QIODevice::WriteOnly);
        QTextStream t(&f);
        t << "Time (s),Temperature (°C),Heat flow (mW)\n";
        for (int s = 0; s < 3000; ++s) t << s << "," << 30 + s / 6.0 << "," << -0.1 << "\n";
        f.close();
        Measurement d;
        QString why;
        check(!measureTga(dsc, &d, &why) && why.contains("DSC adds no amounts yet; a TGA run does."), "a DSC run alone: told plainly why it adds no amounts");
    }
    if (!said(m.evidence, "PVDF")) {
        std::printf("  %s (%s)\n", qPrintable(weightName(m.weight)), qPrintable(m.weightReason));
        for (const Field &c : m.conditions) std::printf("  %s: %s\n", qPrintable(c.name), qPrintable(c.value));
    }
    // cooling only: LibreThermal stops, so no evidence
    const QString cool = dir.filePath("cool.csv");
    {
        QFile f(cool);
        f.open(QIODevice::WriteOnly);
        QTextStream t(&f);
        t << "Time (s),Temperature (°C),Weight (mg)\n";
        for (int s = 0; s <= 3000; ++s) t << s << "," << 600 - s / 6.0 << "," << 10 - s * 1e-4 << "\n";
    }
    check(measureTga(cool, &m, &err) && m.weight == Weight::NotReportable && m.evidence.isEmpty() && !m.weightReason.isEmpty(),
          "TGA: a Stop from LibreThermal's checks: not reportable, no evidence claims");
    check(!measureTga(dir.filePath("missing.csv"), &m, &err), "TGA: missing file reported");
    check(suggestFiling("TGA/a.txt").technique == Technique::TGA && suggestFiling("x/run.thermal.json").techniqueFromContent,
          "TGA: folder word and LibreThermal run file filed as TGA");
}

bool read_contains(const QString &path, const QByteArray &what) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) && f.readAll().contains(what);
}

void testTableAndSending() {
    check(prettyFormula("FeLiO4P") == QStringLiteral("LiFePO₄") && prettyFormula("CLi2O3") == QStringLiteral("Li₂CO₃") && prettyFormula("B6La") == QStringLiteral("LaB₆")
              && prettyFormula("C2H2F2") == "PVDF" && prettyFormula("CuO") == "CuO" && prettyFormula("HLiO") == "LiOH" && prettyFormula("H2NiO2") == QStringLiteral("Ni(OH)₂") && prettyFormula("Co0.333LiMn0.333Ni0.333O2") == "NMC" && prettyFormula("Graphite") == "Graphite" && prettyFormula("Ni(OH)2") == QStringLiteral("Ni(OH)₂"),
          "formulas as chemists write them");
    Measurement x;
    x.evidence << Evidence{"FeLiO4P", Seen::Present, {}} << Evidence{"SiO2", Seen::Absent, {}} << Evidence{"FePO4", Seen::Absent, {}};
    check(resultLine(x, {"FePO4"}) == QStringLiteral("Found LiFePO₄; no FePO₄"), "result line: found, and only the expected absences");
    check(safeName("a:b?.txt") == "a_b_.txt" && safeName("con.txt") == "_con.txt" && safeName("x. ") == "x" && safeName(QString(200, 'a') + ".brml").size() == 78
              && safeName(QString(200, 'a') + ".brml").endsWith(".brml") && safeName("..") == "_",
          "file names every system accepts");

    QTemporaryDir dir;
    QDir d(dir.path());
    d.mkpath("in/XRD");
    d.mkpath("in/other");
    auto put = [&](const QString &rel, const QByteArray &b) {
        QFile f(d.filePath(rel));
        f.open(QIODevice::WriteOnly);
        f.write(b);
        return d.filePath(rel);
    };
    QByteArray noise;
    for (int i = 0; i < 5000; ++i) noise += char((i * 7919) ^ (i >> 3));
    Material m = Material::single("Prov åäö: 1");
    Stage s = m.components[0].stages[0];
    if (s.specimens.isEmpty()) s.specimens << Specimen{};
    Measurement a, b, gone;
    a.technique = b.technique = Technique::XRD;
    a.file = put(QStringLiteral("in/XRD/mätning 1.xy"), QByteArray(20000, 'x'));   // same name in two folders
    a.sidecars << put("in/XRD/m.txt", "side");
    a.by = "XX", a.date = "2026-12-21", a.note = "first";
    b.file = put(QStringLiteral("in/other/mätning 1.xy"), noise);
    gone.file = d.filePath("in/private folder/missing.wdf");
    s.specimens[0].measurements << a << b << gone;
    m.components[0].stages[0] = s;
    Stage carbon = s, mix = s;
    carbon.name = "carbon", carbon.parent = -1, carbon.specimens.clear();
    mix.name = "electrode", mix.parent = 0, mix.mixedWith = {1}, mix.specimens.clear();
    m.components[0].stages << carbon << mix;
    QStringList missing;
    QString err, project;
    const QString pack = d.filePath("sample.lmsample");
    check(packSample(m, pack, &missing, &err) && missing.size() == 1, "one file to send: written, the missing file reported");
    check(unpackSample(pack, d.filePath("out"), &project, &err), "one file to send: unpacked");
    Material back;
    check(loadProject(project, &back, &err) && back.components[0].stages.size() == 3 && back.components[0].stages[2].mixedWith == QVector<int>{1}, "its project opens, with the mixture");
    if (!back.components[0].stages[0].specimens.isEmpty()) {
        const auto &ms = back.components[0].stages[0].specimens[0].measurements;
        auto read = [](const QString &p) {
            QFile f(p);
            f.open(QIODevice::ReadOnly);
            return f.readAll();
        };
        check(ms.size() == 3 && read(ms[0].file) == QByteArray(20000, 'x') && read(ms[1].file) == noise && ms[0].sidecars.size() == 1 && read(ms[0].sidecars[0]) == "side",
              "every file byte for byte, same names kept apart");
        check(ms[0].by == "XX" && ms[0].date == "2026-12-21" && ms[0].note == "first", "who, when and notes kept");
    }
    check(!read_contains(pack, "private folder"), "the sender's folders are not in the file");
    check(!unpackSample(pack, d.filePath("out"), &project, &err), "never over an existing copy");
    QByteArray bad;
    {
        QFile f(pack);
        f.open(QIODevice::ReadOnly);
        bad = f.readAll();
    }
    for (const char *name : {"data/con/", "data/a:1/", "data/ab./", "data/a\\1/"}) {   // names Windows would take differently
        QByteArray b = bad;
        b.replace("data/001/", name);
        check(!unpackSample(put("odd.lmsample", b), d.filePath("odd"), &project, &err) && !QFileInfo::exists(d.filePath("odd")), "an unsafe name is refused");
    }
    bad.replace("data/001/", "../../01/");
    check(!unpackSample(put("evil.lmsample", bad), d.filePath("evil"), &project, &err) && !QFileInfo::exists(d.filePath("evil")), "a name that leaves the folder is refused");
    {   // a sent project that names files on the receiver's computer: only names are left
        Material spy = back;
        auto &ms = spy.components[0].stages[0].specimens[0].measurements;
        ms[0].sidecars = {"../../secret.txt", "/etc/hostname", "C:\\Users\\x\\private.xlsx", "//server/share/y.txt"};
        const QString direct = d.filePath("spy.lmsample");
        // written as an attacker would: the project's text changed inside a file of the same length is hard to forge here, so the
        // cleaning is tested through a pack whose files are missing on disk
        QStringList miss;
        check(packSample(spy, direct, &miss, &err), "spy packed");
        check(unpackSample(direct, d.filePath("spyout"), &project, &err), "spy unpacked");
        Material got;
        loadProject(project, &got, &err);
        bool inside = true;
        for (const auto &x : got.components[0].stages[0].specimens[0].measurements) {
            inside &= x.file.isEmpty() || QDir::cleanPath(x.file).startsWith(d.filePath("spyout") + "/");
            for (const QString &q : x.sidecars) inside &= QDir::cleanPath(q).startsWith(d.filePath("spyout") + "/");
        }
        check(inside, "an opened sample names nothing outside its folder");
    }
    {   // the same file in several rows (an AZtec project) goes in once; long names alike after shortening stay apart
        Material two = Material::single("two");
        Stage st = two.components[0].stages[0];
        if (st.specimens.isEmpty()) st.specimens << Specimen{};
        Measurement a1, a2, longs;
        a1.file = a2.file = put("in/other/P.oip", QByteArray(100000, 'o'));
        a1.part = "5h", a2.part = "10h";
        a1.sidecars = a2.sidecars = QStringList{put("in/other/map.dat", noise)};
        longs.file = put(QStringLiteral("in/XRD/") + QString(90, 'n') + "1.xy", "1");
        longs.sidecars << put(QStringLiteral("in/XRD/") + QString(90, 'n') + "2.xy", "2");
        st.specimens[0].measurements << a1 << a2 << longs;
        two.components[0].stages[0] = st;
        QStringList notes, miss;
        check(packSample(two, d.filePath("two.lmsample"), &miss, &err, &notes) && notes.size() == 1, "an AZtec project: the sender is told");
        check(unpackSample(d.filePath("two.lmsample"), d.filePath("two"), &project, &err), "unpacked");
        Material got;
        loadProject(project, &got, &err);
        const auto &ms = got.components[0].stages[0].specimens[0].measurements;
        check(ms.size() == 3 && ms[0].file == ms[1].file && ms[0].part == "5h" && ms[1].part == "10h" && ms[0].sidecars.isEmpty(), "one copy for both rows, maps left out");
        check(ms[2].sidecars.size() == 1 && ms[2].sidecars[0] != ms[2].file && QFileInfo::exists(ms[2].sidecars[0]) && QFileInfo(ms[2].sidecars[0]).fileName().size() <= 80, "long names stay apart");
    }
    {
        Measurement ti;
        ti.evidence << Evidence{"TiO2", Seen::Absent, "rutile"} << Evidence{"TiO2", Seen::Present, "anatase"};
        check(resultLine(ti, {"TiO2"}) == QStringLiteral("Found TiO₂"), "two polymorphs: found, not also absent");
    }
    check(back.components[0].contains(1, 2) && back.components[0].contains(0, 2) && !back.components[0].contains(2, 0), "made from: through the mixture too");
}
// --- LibreXPS's two answers, from synthetic fit exports (one text file per region, as the facility's software writes)
struct Peak { const char *name; double centre, fwhm, height; };
void writeRegion(const QString &folder, const QString &sample, const QString &region, double lo, double hi, const QVector<Peak> &peaks, const QVector<Peak> &unfitted = {}) {
    QFile f(folder + QLatin1Char('/') + sample + QLatin1Char('_') + QString(region).remove(QLatin1Char(' ')) + QStringLiteral(".txt"));
    if (!f.open(QIODevice::WriteOnly)) return;
    QTextStream t(&f);
    t << "Dataset " << region << ":1(test)\nDwell Time (s)\t1\nNumber of sweeps\t1\nKinetic Energy(eV)\tBinding Energy(eV)\tIntensity(cps)\tTransmission Value\tBackground(cps)";
    for (const Peak &p : peaks) t << '\t' << p.name << "(cps)";
    t << "\tEnvelope(cps)\n";
    quint32 seed = 7;
    auto uniform = [&] { seed = seed * 1664525u + 1013904223u; return (seed + 0.5) / 4294967296.0; };
    const int n = int(std::lround((hi - lo) / 0.1)) + 1;
    for (int i = 0; i < n; ++i) {
        const double be = hi - 0.1 * i;
        double env = 0;
        QString comps;
        for (const Peak &p : peaks) {
            const double v = p.height * std::exp(-4 * std::log(2.0) * std::pow((be - p.centre) / p.fwhm, 2));
            env += v;
            comps += QLatin1Char('\t') + QString::number(v, 'f', 6);
        }
        double real = env;
        for (const Peak &p : unfitted) real += p.height * std::exp(-4 * std::log(2.0) * std::pow((be - p.centre) / p.fwhm, 2));
        const double noise = std::sqrt((1000 + real) * -2 * std::log(uniform())) * std::cos(6.283185307 * uniform());
        t << QString::number(1486.6 - be, 'f', 6) << '\t' << QString::number(be, 'f', 6) << '\t' << QString::number(1000 + real + noise, 'f', 6)
          << "\t0.5\t1000.000000" << comps << '\t' << QString::number(env, 'f', 6) << '\n';
    }
}
const Evidence *about(const Measurement &m, const QString &compound) {
    for (const Evidence &e : m.evidence) if (sameCompound(e.compound, compound)) return &e;
    return nullptr;
}
const Amount *amountOf(const Measurement &m, const QString &line) {
    for (const Amount &a : m.amounts) if (a.line == line) return &a;
    return nullptr;
}
Measurement xpsSample(const QString &folder) {
    QStringList errors;
    const QVector<Measurement> v = measureXps({folder}, &errors);
    if (v.size() != 1) return {};
    const Measurement &m = v[0];
    if (qEnvironmentVariableIsSet("LM_TEST_VERBOSE")) {
        std::printf("%s\n  species %s: %s %s\n  amounts %s: %s %s\n", qPrintable(folder.section('/', -1)), qPrintable(m.verdict), qPrintable(m.weightReason), qPrintable(m.todo),
                    qPrintable(m.amountVerdict), qPrintable(m.amountReason), qPrintable(m.amountTodo));
        for (const Amount &a : m.amounts) std::printf("  %s %.1f [%s] %s\n", qPrintable(a.line), a.at, qPrintable(weightName(a.weight)), qPrintable(a.reason));
        for (const Evidence &e : m.evidence) if (e.seen != Seen::Absent) std::printf("  %s %d %s\n", qPrintable(e.compound), int(e.seen), qPrintable(e.detail));
    }
    return m;
}

void testXpsAnswers() {
    QTemporaryDir d;
    auto folder = [&](const char *n) { QDir(d.path()).mkpath(n); return d.filePath(n); };
    const QVector<Peak> c1s{{"C-C", 284.8, 1.2, 4000}};

    const QString good = folder("good");   // LiF: Li 1s and F 1s in the formula's proportion, survey apart
    writeRegion(good, "good", "C 1s", 280, 294, c1s);
    writeRegion(good, "good", "F 1s", 680, 692, {{"LiF", 685.0, 1.6, 40000}});
    writeRegion(good, "good", "Li 1s", 50, 61, {{"LiF", 55.7, 1.6, 1000}});
    Measurement m = xpsSample(good);
    check(m.weight == Weight::Full && m.verdict == "Can be reported", "good sample: species can be reported");
    check(m.amountWeight == Weight::WithCare && !m.amountTodo.isEmpty(), "good sample without a survey: amounts to be checked first (Fe under Li 1s)");
    check(about(m, "LiF") && about(m, "LiF")->seen == Seen::Present, "good sample: LiF found by two lines that agree");

    const QString pvdf = folder("pvdf");
    writeRegion(pvdf, "pvdf", "C 1s", 280, 296, {{"C-C", 284.8, 1.3, 3000}, {"CH2", 286.4, 1.3, 6000}, {"CF2", 290.9, 1.3, 6000}});
    writeRegion(pvdf, "pvdf", "F 1s", 680, 696, {{"CF2", 687.9, 1.7, 36000}});
    m = xpsSample(pvdf);
    check(m.weight == Weight::Full && m.amountWeight == Weight::Full && m.amounts.size() == 2 && m.amounts[0].weight == Weight::Full, "good sample without Li: both answers can be reported");
    check(answer({m}, "PVDF") == lm::Answer::Present, "good sample: PVDF present");

    const QString cu = folder("cu");   // Al 2p that is mostly Cu 3p
    writeRegion(cu, "cu", "C 1s", 280, 294, c1s);
    writeRegion(cu, "cu", "O 1s", 526, 538, {{"oxide", 531.4, 1.8, 9000}});
    writeRegion(cu, "cu", "Al 2p", 70, 80, {{"Al2O3", 74.6, 2.0, 1500}});
    writeRegion(cu, "cu", "Cu 2p", 925, 960, {{"Cu 2p 3/2", 932.7, 1.5, 30000}, {"Cu 2p 1/2", 952.5, 1.9, 11800}});
    m = xpsSample(cu);
    const Amount *al = amountOf(m, "Al 2p");
    check(m.amountWeight == Weight::NotReportable && !m.amountReason.isEmpty() && !m.amountTodo.isEmpty(), "Cu 3p under Al 2p: amounts not to be reported, with reason and remedy");
    check(al && al->weight == Weight::NotReportable && al->reason.startsWith("Do not use") && al->reason.contains("may be Cu"), "Cu 3p under Al 2p: no Al amount, in LibreXPS's words");
    check(!about(m, "Al2O3"), "Cu 3p under Al 2p: no aluminium compound from that line, found or absent");
    check(m.weight != Weight::NotReportable, "Cu 3p under Al 2p: the species answer stays its own");

    const QString fe = folder("fe");   // Li 1s that is mostly Fe 3p
    writeRegion(fe, "fe", "C 1s", 280, 294, c1s);
    writeRegion(fe, "fe", "F 1s", 680, 692, {{"LiF", 685.0, 1.6, 40000}});
    writeRegion(fe, "fe", "Li 1s", 50, 61, {{"LiF", 55.7, 1.6, 1000}});
    writeRegion(fe, "fe", "Fe 2p", 704, 735, {{"Fe 2p 3/2", 710.8, 3.0, 30000}, {"Fe 2p 1/2", 724.4, 3.4, 13000}});
    m = xpsSample(fe);
    const Amount *li = amountOf(m, "Li 1s");
    check(li && li->weight == Weight::NotReportable && li->reason.contains("may be Fe"), "Fe 3p under Li 1s: no Li amount");
    check(about(m, "LiF") && about(m, "LiF")->seen == Seen::Possible && !about(m, "LiF")->detail.contains("Li 1s"), "Fe 3p under Li 1s: LiF only possible, from F 1s");
    check(answer({m}, "LiF") == lm::Answer::Open, "Fe 3p under Li 1s: LiF stays open");

    const QString poor = folder("poor");   // the Al 2p fit leaves out a clear peak: no absence can be read from it
    writeRegion(poor, "poor", "C 1s", 280, 294, c1s);
    writeRegion(poor, "poor", "Al 2p", 70, 82, {{"Al", 72.8, 1.2, 6000}});
    m = xpsSample(poor);
    check(about(m, "AlF3") && about(m, "AlF3")->seen == Seen::Absent, "a good Al 2p fit without AlF3: a measured absence");
    writeRegion(poor, "poor", "Al 2p", 70, 82, {{"Al", 72.8, 1.2, 6000}}, {{"left out", 79.0, 1.4, 5000}});
    m = xpsSample(poor);
    check(!about(m, "AlF3"), "an Al 2p fit that does not follow the data rules out no compound");

    const QString narrow = folder("narrow");   // the scan stops before AlF3's energy
    writeRegion(narrow, "narrow", "C 1s", 280, 294, c1s);
    writeRegion(narrow, "narrow", "Al 2p", 69, 75.5, {{"Al", 72.4, 1.2, 6000}});
    check(!about(xpsSample(narrow), "AlF3"), "outside the scan nothing is absent");

    const QString lad = folder("ladder");   // every line three times, 1.7 eV apart
    auto thrice = [](double be, double h) { return QVector<Peak>{{"A", be, 1.2, h}, {"B", be + 1.7, 1.2, 0.6 * h}, {"C", be + 3.4, 1.2, 0.35 * h}}; };
    writeRegion(lad, "ladder", "C 1s", 280, 294, thrice(284.8, 8000));
    writeRegion(lad, "ladder", "F 1s", 680, 694, thrice(685.0, 30000));
    writeRegion(lad, "ladder", "O 1s", 526, 540, thrice(531.5, 15000));
    m = xpsSample(lad);
    check(m.weight == Weight::NotReportable && m.weightReason.contains("charged unevenly") && m.todo == "Measure with the charge neutraliser on.", "laddering: no species, LibreXPS's reason and remedy");
    check(m.amountWeight != Weight::NotReportable && m.amountWeight != Weight::NotChecked, "laddering: the amounts keep their own answer");
    check(answer({m}, "LiF") == lm::Answer::NoData || conclude("LiF", {&m}).counted == 0, "laddering: decides nothing about a compound");
    check(resultLine(m).startsWith("Do not report: "), "laddering: the table says so");

    Measurement part;
    part.technique = Technique::XRD, part.verdict = "Phases identified in part", part.weight = Weight::WithCare;
    part.evidence << Evidence{"LiFePO4", Seen::Present, {}};
    check(resultLine(part) == QStringLiteral("Phases identified in part; Found LiFePO₄"), "phases identified in part: the table says so");

    // the two answers are kept in the project
    Material keep = Material::single("x");
    keep.components[0].stages[0].specimens << Specimen{"s", {}, {}, {m}};
    const Material got = fromJson(toJson(keep, {}), {});
    const Measurement &r = got.components[0].stages[0].specimens[0].measurements[0];
    check(r.verdict == m.verdict && r.todo == m.todo && r.amountWeight == m.amountWeight && r.amountVerdict == m.amountVerdict && r.amountReason == m.amountReason
              && r.amountTodo == m.amountTodo && r.amounts.size() == m.amounts.size() && !r.amounts.isEmpty() && r.amounts[0].line == m.amounts[0].line, "both answers saved and read back");
}

// a sample written by LibreMaterials 0.1.0 itself (synthetic data): it opens, with its old weights
// docs/conclusions.md, "Amounts and elements", row by row
void testCombine() {
    auto xrd = [](Seen s, double wt, double limit, Weight w = Weight::Full) {
        Measurement m;
        m.technique = Technique::XRD, m.weight = m.amountWeight = w, m.amountVerdict = QStringLiteral("Can be reported");
        m.evidence << Evidence{"LiF", s, {}};
        m.shares << PhaseShare{"LiF", wt, 1, wt, 1, limit, {}};
        m.amounts << Amount{"Li", {}, 50, w, {}, false, 1} << Amount{"F", {}, 50, w, {}, false, 1};
        return m;
    };
    auto of = [](const QVector<const Measurement *> &ms, const char *comp, int expected = 1) { return combine({"LiF"}, expected, QString::fromUtf8(comp), ms); };
    const Measurement found = xrd(Seen::Present, 40, NAN), none = xrd(Seen::Absent, NAN, 1.5), care = xrd(Seen::Absent, NAN, 1.5, Weight::WithCare);
    check(of({&found}, "LiF 40, Al 60").compounds[0].status == Status::Confirmed, "combine: found is confirmed");
    {   // review 7: XRD sees only crystals; a limit far below the expected amount says "amorphous or absent", not "contradicted"
        const CompoundRow r = of({&none}, "LiF 20, Al 80").compounds[0];
        check(r.status == Status::NotSeen && r.text.contains("if crystalline") && r.text.contains("amorphous"), "combine: expected far above the limit is not seen, maybe amorphous");
    }
    check(of({&none}, "LiF 2, Al 98").compounds[0].status == Status::NotSeen, "combine: expected near the limit is not seen");
    check(of({&care}, "LiF 20, Al 80").compounds[0].status == Status::NotSeen, "combine: a scan with care contradicts nothing");
    check(of({&none}, "", 0).compounds[0].status == Status::NotFound, "combine: not expected, not found");
    check(of({&found, &none}, "").compounds[0].status == Status::Contradicted, "combine: one method says both");
    const Combined nothing = of({}, "LiF 20, Al 80");
    check(nothing.compounds[0].status == Status::Unknown && nothing.compounds[0].text.contains("Could tell: XRD, XPS or Raman"), "combine: unknown names the methods");
    Measurement xps;
    xps.technique = Technique::XPS, xps.weight = xps.amountWeight = Weight::Full;
    xps.amounts << Amount{"Li", "Li 1s", 62, Weight::Full} << Amount{"F", "F 1s", 46, Weight::Full};
    const Combined both = of({&found, &xps}, "LiF 100");
    for (const ElementRow &r : both.elements)
        if (r.element == "Li") check(r.text.isEmpty(), "combine: 12 at.% within 2 x 6.2 says nothing");
    xps.amounts[0].s = 1;
    for (const ElementRow &r : of({&found, &xps}, "LiF 100").elements) if (r.element == "Li") check(r.sXps == 1, "combine: a given uncertainty is used");
    xps.amounts[0].s = NAN, xps.amounts[0].at = 70, xps.amounts[1].at = 30;
    const Combined far = of({&found, &xps}, "LiF 100");
    for (const ElementRow &r : far.elements)
        if (r.element == "Li") check(r.text == "Li: XPS 20 at.% more than expected: surface layer?", "combine: a difference is one question");
    QVector<Part> p;
    QString why;
    check(parseComposition("LiFePO4 90, PVDF 5; C 5%", &p) && p.size() == 3 && std::abs(p[0].wt - 90) < 1e-9 && !parseComposition("LiFePO4", &p, &why) && !why.isEmpty(), "combine: composition read");
    // the calculated example: LiFePO4 80, graphite 12, Al 8
    const Measurement ex = measureXrdExample();
    Measurement surface;
    surface.technique = Technique::XPS, surface.weight = surface.amountWeight = Weight::Full, surface.amountVerdict = QStringLiteral("Can be reported");
    surface.amounts << Amount{"C", "C 1s", 60, Weight::Full, {}} << Amount{"O", "O 1s", 40, Weight::Full, {}};
    const Combined e = combine({"LiFePO4", "Al", "Graphite"}, 1, {}, {&ex, &surface});
    std::printf("example: LiFePO4 %s, Al %s (%s)\n", qPrintable(wtCell(e.compounds[0].xrd)), qPrintable(wtCell(e.compounds[1].xrd)), qPrintable(e.xrdVerdict));
    check(std::abs(e.compounds[0].xrd.wt - 80) < 3 * e.compounds[0].xrd.sWt, "combine: LiFePO4 of the example within 3 sigma");
    check(combinedObject(e)["compounds"].toArray().size() == 4 && combinedText(e).contains(wtCell(e.compounds[0].xrd)), "combine: export and report have the same number");
    const CompoundRow &gr = e.compounds[2];
    std::printf("example: graphite %s: %s\n", qPrintable(wtCell(gr.xrd)), qPrintable(gr.text));
    check(gr.status == Status::Confirmed && std::abs(gr.xrd.wt - 12) < 3 * gr.xrd.sWt && gr.text.contains("Graphite"), "combine: graphite of the example confirmed, its amount within 3 sigma");
    for (const Evidence &x : ex.evidence) if (sameCompound(x.compound, "SiO2")) check(x.seen != Seen::Present, "example: graphite's line is not quartz");
    const CompoundRow &foil = e.compounds[1];
    check(foil.status != Status::Confirmed && foil.xrd.note.contains("or LiF") && foil.text.contains("Could tell: XPS or EDS") && foil.text.contains("lines are nearly the same"), "example: Al or LiF, not certain from XRD alone");
    bool carbon = false;
    for (const ElementRow &r : e.elements) carbon |= r.element == "C" && r.xrd > 10 && r.xps > 40;
    check(carbon, "combine: carbon of the graphite beside XPS");
    check(!e.xpsSigma.isEmpty() && combinedText(e).contains("assumed"), "combine: an assumed uncertainty is called so");

    Measurement two = found;   // a rough amount and two phases with the same lines
    two.evidence[0].seen = Seen::Possible, two.shares[0].mark = "1 line", two.shares[0].note = "or AlN";
    const Combined rough = of({&two}, "LiF 40, Al 60");
    check(rough.compounds[0].status != Status::Confirmed && wtCell(rough.compounds[0].xrd).endsWith("(1 line)"), "combine: a rough amount is marked");
    check(combinedText(rough).contains("LiF or AlN, their lines") && combinedText(rough).contains("(1 line)"), "combine: the report says A or B, and (1 line)");

    Measurement raman;   // nothing checks it: it agrees, it does not confirm
    raman.technique = Technique::Raman, raman.weight = Weight::NotChecked, raman.evidence << Evidence{"LiF", Seen::Present, {}};
    const Combined agree = of({&found, &raman}, "");
    check(agree.compounds[0].conclusion.foundBy == QVector<Technique>{Technique::XRD} && agree.compounds[0].text.startsWith("By XRD. Its bands are also in Raman (not checked)"), "combine: confirmed only by checked methods");
}

void testOldFile() {
    QTemporaryDir d;
    const QString old = d.filePath("old.lmsample");
    check(QFile::copy(QStringLiteral(TEST_DATA "/v0.1.0.lmsample"), old), "the 0.1.0 sample is there");
    QString project, err;
    Material m;
    check(unpackSample(old, d.filePath("out"), &project, &err) && loadProject(project, &m, &err), "a sample sent by 0.1.0 opens");
    int xps = 0, files = 0;
    for (const Component &c : m.components) for (const Stage &s : c.stages) for (const Measurement *x : stageMeasurements(s)) {
        files += QFileInfo::exists(x->file);
        if (x->technique != Technique::XPS) continue;
        ++xps;
        check(x->weight != Weight::NotChecked && !x->evidence.isEmpty(), "0.1.0: weight and evidence kept");
        check(x->amountWeight == Weight::NotChecked && x->verdict.isEmpty() && verdictText(*x) == weightName(x->weight), "0.1.0: no second answer is made up");
        QStringList e;
        QStringList again{x->file};
        again << x->sidecars;
        const QVector<Measurement> now = measureXps(again, &e);
        check(now.size() == 1 && now[0].amountWeight != Weight::NotChecked, "0.1.0: its data files give both answers when analysed again");
    }
    check(xps == 1 && files >= 1, "0.1.0: the XPS sample and its files are there");
}
}  // namespace

// regressions of the 0.2.0 review: made-up measurements, standard compounds
static Measurement edsOf(const QString &part, double fe, double al) {
    Measurement m;
    m.technique = Technique::EDS, m.weight = m.amountWeight = Weight::Full, m.part = part, m.file = "/x/project.oip";
    m.amounts << Amount{"Fe", {}, fe, Weight::Full, {}, false, NAN} << Amount{"Al", {}, al, Weight::Full, {}, false, NAN};
    m.evidence << Evidence{"Al", Seen::Present, {}};
    return m;
}
static Measurement xrdOf(const QVector<PhaseShare> &shares) {
    Measurement m;
    m.technique = Technique::XRD, m.weight = m.amountWeight = Weight::Full, m.amountVerdict = "Can be reported";
    for (const PhaseShare &p : shares) m.evidence << Evidence{p.compound, std::isfinite(p.wt) ? Seen::Present : Seen::Absent, {}}, m.shares << p;
    return m;
}
void testReview() {
    // 1: one AZtec project with two samples in one stage gives no composition, and says why
    const Measurement a = edsOf("A", 50, 50), b = edsOf("B", 5, 95), x = xrdOf({PhaseShare{"Al", 100, 1, NAN, NAN, NAN, {}, {}}});
    const Combined two = combine({"Al", "Fe"}, 0, "", {&x, &a, &b});
    check(!two.composition.valid && two.composition.why.contains("2 samples") && two.notes.join(' ').contains("2 samples"), "review 1: two samples of one file: no composition, why told");
    check(combinedText(two).contains("none") && combinedObject(two).value("all_methods_why").toString().contains("samples"), "review 1: text and JSON say why");
    // 2: every measurement counts, whatever its order; two that disagree are told as a clash
    const Measurement e1 = edsOf("A", 90, 10), e2 = edsOf("A", 10, 90);
    auto feOf = [](const Combined &k) { for (const CompoundAmount &a : k.composition.compounds) if (a.compound == "Fe") return a.wt.v; return double(NAN); };
    const Combined ab = combine({"Al", "Fe"}, 0, "Al 50, Fe 50", {&e1, &e2}), ba = combine({"Al", "Fe"}, 0, "Al 50, Fe 50", {&e2, &e1});
    check(std::abs(feOf(ab) - feOf(ba)) < 0.5 && ab.notes.join(' ').contains("contradict"), "review 2: two EDS, either order: same amounts, the clash told");
    // 6: an XPS label with its compound in brackets stands for that compound, not for the whole label read as a formula
    check(xpsSpeciesKey(QString::fromUtf8("Fe³⁺ (FePO₄)")) == "FePO4" && xpsSpeciesKey(QString::fromUtf8("Li₂CO₃")) == "Li2CO3"
              && xpsSpeciesKey(QString::fromUtf8("Ca(OH)₂")) == "Ca(OH)2" && xpsSpeciesKey(QString::fromUtf8("Co³⁺ (NMC, LiCoO₂)")).isEmpty()
              && xpsSpeciesKey(QString::fromUtf8("ROCO₂Li (alkyl carbonate)")).isEmpty(), "review 6: XPS species keys");
    // 8: what is expected does not change how XPS is read: shown only by XPS, it is a surface layer either way
    {
        Measurement xps;
        xps.technique = Technique::XPS, xps.weight = xps.amountWeight = Weight::Full;
        xps.evidence << Evidence{"LiF", Seen::Present, {}};
        const Measurement al = xrdOf({PhaseShare{"Al", 100, 1, NAN, NAN, NAN, {}, {}}});
        auto lif = [](const Combined &k) { for (const CompoundAmount &a : k.composition.compounds) if (a.compound == "LiF") return a.wt.hi2; return double(NAN); };
        const Combined plain = combine({"Al", "LiF"}, 0, "", {&al, &xps}), wanted = combine({"Al", "LiF"}, 0, "Al 90, LiF 10", {&al, &xps});
        check(lif(plain) < 6 && std::abs(lif(plain) - lif(wanted)) < 0.5, "review 8: an expected compound seen only by XPS is still a surface layer");
    }
    // 9: EDS spectra quantified with different elements are not averaged (the missing element is no zero)
    {
        eds::Spectrum s1, s2;
        s1.name = "Spectrum 1", s2.name = "Spectrum 2";
        eds::QuantRow fe, al50, al100;
        fe.element = "Fe", fe.weight = 50, al50.element = "Al", al50.weight = 50, al100.element = "Al", al100.weight = 100;
        s1.quant = {fe, al50}, s2.quant = {al100};
        const Measurement mixed = summariseEds("/x/a.oip", "A", {&s1, &s2});
        check(mixed.amounts.isEmpty() && mixed.amountReason.contains("different elements") && mixed.amountReason.contains("Fe"), "review 9: EDS of different element sets: no amounts, why");
        const Combined k = combine({"Al", "Fe"}, 0, "", {&mixed});
        check(!k.composition.valid && k.notes.join(' ').contains("not used for amounts"), "review 9: the composition says the EDS was left out");
        s2.quant = {fe, al50};
        check(!summariseEds("/x/a.oip", "A", {&s1, &s2}).amounts.isEmpty(), "review 9: same elements: amounts");
        // synthetic Fe/O spectra, 68 and 72 wt% Fe: mean 70 wt% = 40.07 at.% Fe (w/M normalised); each spectrum's at.% Fe is
        // 37.84 and 42.42, s = 3.239, u = s/sqrt(2) = 2.290 at.% (GUM 4.2.3), the same for O (they add up to 100)
        eds::QuantRow fa, oa, fb, ob;
        fa.element = fb.element = "Fe", oa.element = ob.element = "O", fa.weight = 68, oa.weight = 32, fb.weight = 72, ob.weight = 28;
        s1.quant = {fa, oa}, s2.quant = {fb, ob};
        const Measurement fo = summariseEds("/x/a.oip", "A", {&s1, &s2});
        double atFe = NAN, sFe = NAN, atO = NAN, sO = NAN;
        for (const Amount &a : fo.amounts) (a.element == "Fe" ? atFe : atO) = a.at, (a.element == "Fe" ? sFe : sO) = a.s;
        check(std::abs(atFe - 40.07) < 0.01 && std::abs(atO - 59.93) < 0.01 && std::abs(sFe - 2.290) < 0.005 && std::abs(sO - 2.290) < 0.005,
              "EDS: at.% from the mean wt%, u of the mean of two spectra s/sqrt(n)");
    }
    // 3: a measured phase whose amount cannot be calculated: no composition closed without it
    const Measurement ag = xrdOf({PhaseShare{"Al", 60, 2, NAN, NAN, NAN, {}, {}}, PhaseShare{"Ag", 40, 2, NAN, NAN, NAN, {}, {}}});
    const Combined withAg = combine({"Al", "Ag"}, 0, "", {&ag});
    double agWt = NAN;
    for (const CompoundAmount &a : withAg.composition.compounds) if (a.compound == "Ag") agWt = a.wt.v;
    check(withAg.composition.valid && std::abs(agWt - 40) < 2, "review 3: Ag has a mass: 40 wt% as measured");
    const Measurement lx = xrdOf({PhaseShare{"Al", 60, 2, NAN, NAN, NAN, {}, {}}, PhaseShare{"LixFePO4", 40, 2, NAN, NAN, NAN, {}, {}}});
    const Combined noLx = combine({"Al"}, 0, "", {&lx});
    check(!noLx.composition.valid && noLx.composition.why.contains("LixFePO4") && noLx.notes.join(' ').contains("cannot be calculated"), "review 3: a phase without a mass: no composition, why told");
    // 4: a run that no mixture of the compounds can explain: no composition, and no verdict against the expected amounts
    Measurement lost;
    lost.technique = Technique::TGA, lost.weight = lost.amountWeight = Weight::Full;
    lost.mass.atmosphere = "inert", lost.mass.loss = 10, lost.mass.net = -10, lost.mass.toT = 900;
    const Combined bad = combine({"Al"}, 0, "Al 100", {&lost});
    bool verdict = false;
    for (const CompoundRow &r : bad.compounds) verdict |= r.amountText.contains("as expected");
    check(!bad.composition.valid && bad.composition.why.contains("cannot be explained") && !verdict, "review 4: an impossible fit: no composition, why told");
    // 5: two forms of one compound are one amount, their sum; a form not found does not hold the found one at zero
    const Measurement ti = xrdOf({PhaseShare{"TiO2", 30, 1, NAN, NAN, NAN, {}, {}}, PhaseShare{"TiO2", 30, 1, NAN, NAN, NAN, {}, {}}, PhaseShare{"Al", 40, 1, NAN, NAN, NAN, {}, {}},
                                  PhaseShare{"TiO2", NAN, NAN, NAN, NAN, 1, {}, {}}});
    const Combined poly = combine({"TiO2", "Al"}, 0, "", {&ti});
    double tiWt = NAN, tiTable = NAN;
    for (const CompoundAmount &a : poly.composition.compounds) if (a.compound == "TiO2") tiWt = a.wt.v;
    for (const CompoundRow &r : poly.compounds) if (r.compound == "TiO2") tiTable = r.xrd.wt;
    check(std::abs(tiWt - 60) < 2 && std::abs(tiTable - 60) < 0.01, "review 5: anatase + rutile: 60 wt% TiO2 in the amounts and the XRD column");
}

// a zip with stored (uncompressed) entries, written as another program or a forger would
QByteArray storedZip(const QList<QPair<QString, QByteArray>> &files) {
    auto crc = [](const QByteArray &d) {
        quint32 c = 0xFFFFFFFFu;
        for (const char b : d) { c ^= quint8(b); for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; }
        return c ^ 0xFFFFFFFFu;
    };
    auto p16 = [](QByteArray &b, quint16 v) { b += char(v & 0xFF), b += char(v >> 8); };
    auto p32 = [&](QByteArray &b, quint32 v) { p16(b, quint16(v & 0xFFFF)), p16(b, quint16(v >> 16)); };
    QByteArray out, central;
    for (const auto &f : files) {
        const QByteArray n = f.first.toUtf8();
        QByteArray h;
        p16(h, 20), p16(h, 0x0800), p16(h, 0), p16(h, 0), p16(h, 0x0021), p32(h, crc(f.second)), p32(h, quint32(f.second.size())), p32(h, quint32(f.second.size())), p16(h, quint16(n.size())), p16(h, 0);
        QByteArray c("PK\x01\x02", 4);
        p16(c, 20), c += h, p16(c, 0), p16(c, 0), p16(c, 0), p32(c, 0), p32(c, quint32(out.size()));
        central += c + n;
        out += QByteArray("PK\x03\x04", 4) + h + n + f.second;
    }
    QByteArray e("PK\x05\x06", 4);
    p16(e, 0), p16(e, 0), p16(e, quint16(files.size())), p16(e, quint16(files.size())), p32(e, quint32(central.size())), p32(e, quint32(out.size())), p16(e, 0);
    return out + central + e;
}

// files check 2027-01-02: the project file, its round trip and the folder scan with awkward names, encodings and moved files
void testFilesCheck() {
    auto put = [](const QString &path, const QByteArray &data) {
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        f.open(QIODevice::WriteOnly), f.write(data), f.close();
    };
    auto read = [](const QString &path) { QFile f(path); f.open(QIODevice::ReadOnly); return f.readAll(); };
    QTemporaryDir d;
    const QString dir = d.filePath(QStringLiteral("prov mapp é/ü 1"));
    const QString scan = dir + QStringLiteral("/data/skan, 'A' å.xy"), side = dir + QStringLiteral("/data/skan, 'A' å.png"), cif = dir + QStringLiteral("/data/ref é.cif");
    put(scan, "10 1\n20 2\n"), put(side, "p"), put(cif, "data_x\n");
    Material m = Material::single(QStringLiteral("LFP \"blå\", 1; a\\b"));
    m.chemistry = QStringLiteral("LFP"), m.composition = QStringLiteral("LiFePO4 90, C 5, PVDF 5"), m.structures << cif;
    Stage &st = m.components[0].stages[0];
    st.treatment = QStringLiteral("heated, \"fast\""), st.parameters << Field{QStringLiteral("T"), QStringLiteral("550 °C")} << Field{QStringLiteral("gas"), kNotStated};
    Specimen sp;
    sp.name = QStringLiteral("piece ; 1"), sp.prep << QStringLiteral("on foil, dried") << QString();
    Measurement x;
    x.technique = Technique::XRD, x.file = scan, x.sidecars << side, x.weight = Weight::WithCare, x.weightReason = QStringLiteral("one line, \"weak\"");
    x.conditions << Field{QStringLiteral("λ"), QStringLiteral("1,5406 Å")} << Field{QStringLiteral("empty"), QString()};
    x.amountWeight = Weight::WithCare, x.amountVerdict = QStringLiteral("Check");
    x.amounts << Amount{QStringLiteral("Fe"), {}, 14.285714285714286, Weight::WithCare, QStringLiteral("r"), false, 0.1} << Amount{QStringLiteral("O"), {}, 0, Weight::NotReportable, {}, true, NAN};
    x.shares << PhaseShare{QStringLiteral("LiFePO4"), 95.123456789012, 1.5, 93.2, NAN, NAN, QStringLiteral("or FePO4"), QStringLiteral("1 line")}
             << PhaseShare{QStringLiteral("Li3PO4"), NAN, NAN, NAN, NAN, 0.7, {}, {}};
    x.evidence << Evidence{QStringLiteral("LiFePO4"), Seen::Present, QStringLiteral("all lines"), true} << Evidence{QStringLiteral("Li3PO4"), Seen::Absent, {}, false};
    x.by = QStringLiteral("XX"), x.date = QStringLiteral("2026-12-21"), x.note = QStringLiteral("line 1\nline 2, \"q\"\t;");
    sp.measurements << x;
    Measurement t;
    t.technique = Technique::TGA, t.file = scan, t.part = QStringLiteral("run 2"), t.mass = {QStringLiteral("air"), 1.25, 4.0, -13.6, 3.9, 900, true, 420.5};
    sp.measurements << t;
    st.specimens << sp;

    // save, open, save: the same file, the same paths
    const QString proj = dir + QStringLiteral("/sample é, 1.lmproj");
    QString err;
    check(saveProject(m, proj, &err), "files check: saved to a folder with spaces and non-ASCII");
    Material back;
    check(loadProject(proj, &back, &err), "files check: opened again");
    check(projectData(back, proj) == read(proj), "files check: save, open, save gives the same file");
    const Measurement *bx = back.components.value(0).stages.value(0).specimens.isEmpty() ? nullptr : &back.components[0].stages[0].specimens[0].measurements[0];
    check(bx && bx->file == scan && bx->sidecars == QStringList{side} && back.structures == QStringList{cif} && bx->stale.isEmpty(), "files check: the paths come back as they were");
    check(back.name == m.name && bx && bx->note == x.note && bx->conditions.size() == 2 && bx->conditions[1].value.isEmpty() && bx->shares.size() == 2 && bx->shares[0].wt == x.shares[0].wt
              && std::isnan(bx->shares[1].wt) && bx->amounts.size() == 2 && bx->amounts[0].at == x.amounts[0].at, "files check: names, notes and numbers exactly");

    // a project file with a byte-order mark opens as the same; a cut-off one is refused with a reason
    const QByteArray text = read(proj);
    put(dir + QStringLiteral("/bom.lmproj"), QByteArray("\xEF\xBB\xBF") + text);
    Material bom;
    check(loadProject(dir + QStringLiteral("/bom.lmproj"), &bom, &err) && projectData(bom, proj) == text, "files check: UTF-8 with a byte-order mark");
    for (const qsizetype cut : {qsizetype(10), text.size() / 3, text.size() / 2, text.size() - 3}) {
        put(dir + QStringLiteral("/cut.lmproj"), text.left(cut));
        Material c;
        err.clear();
        check(!loadProject(dir + QStringLiteral("/cut.lmproj"), &c, &err) && !err.isEmpty(), "files check: a cut-off project is refused with a reason");
    }
    {
        const QString u16 = QString::fromUtf8(text);
        QByteArray b("\xFF\xFE");
        b.append(reinterpret_cast<const char *>(u16.utf16()), u16.size() * 2);
        put(dir + QStringLiteral("/u16.lmproj"), b);
        Material u;
        err.clear();
        const bool ok = loadProject(dir + QStringLiteral("/u16.lmproj"), &u, &err);
        check(ok ? projectData(u, proj) == text : !err.isEmpty(), "files check: UTF-16 project: the same, or refused with a reason");
    }

    // a data file moved away: said, and its stored numbers count in no amounts
    check(QFile::rename(scan, scan + QStringLiteral(".moved")), "files check: moved");
    Material gone;
    check(loadProject(proj, &gone, &err), "files check: opens without its data file");
    const Stage &gs = gone.components[0].stages[0];
    check(gs.specimens[0].measurements[0].stale == QLatin1String("file missing") && gs.specimens[0].measurements[1].stale == QLatin1String("file missing"), "files check: a missing data file is marked");
    {
        const Preset p = presetFor("LFP");
        const auto ms = stageMeasurements(gs);
        const Combined c = combine(compoundRows(p, ms), int(p.compounds.size()), gone.composition, ms);
        check(std::any_of(c.notes.cbegin(), c.notes.cend(), [](const QString &n) { return n.contains(QLatin1String("file missing")); }), "files check: the results say the file is missing");
    }
    check(projectData(gone, proj) == text, "files check: saving it keeps the stored results and the path");
    check(QFile::rename(scan + QStringLiteral(".moved"), scan), "files check: moved back");
    check(loadProject(proj, &gone, &err) && gone.components[0].stages[0].specimens[0].measurements[0].stale.isEmpty(), "files check: found again, not marked");

    // text files recognised by their content in UTF-16, after a byte-order mark, in Latin-1
    auto utf16 = [](const QString &s, bool bom) {
        QByteArray b = bom ? QByteArray("\xFF\xFE") : QByteArray();
        return b.append(reinterpret_cast<const char *>(s.utf16()), s.size() * 2);
    };
    const QString emsa = QStringLiteral("#FORMAT      : EMSA/MAS Spectral Data File\r\n#VERSION     : 1.0\r\n#TITLE       : Spot é\r\n");
    put(d.filePath("c/a.txt"), utf16(emsa, true));
    put(d.filePath("c/b.txt"), utf16(emsa, false));
    put(d.filePath("c/c.txt"), emsa.toLatin1());
    put(d.filePath("c/d.txt"), QByteArray("\xEF\xBB\xBF") + "Dataset\tregion 1\r\nBinding Energy (eV)\tCounts\r\n");
    put(d.filePath("c/e.txt"), "Dataset\nBinding Energy\n");
    put(d.filePath("c/f.txt"), utf16(QStringLiteral("2theta\tI\r\n10,0\t1\r\n"), true));
    check(suggestFilingFor(d.filePath("c/a.txt"), "c/a.txt").technique == Technique::EDS, "files check: EMSA in UTF-16 with a byte-order mark");
    check(suggestFilingFor(d.filePath("c/b.txt"), "c/b.txt").technique == Technique::EDS, "files check: EMSA in UTF-16 without one");
    check(suggestFilingFor(d.filePath("c/c.txt"), "c/c.txt").technique == Technique::EDS, "files check: EMSA in Latin-1");
    check(suggestFilingFor(d.filePath("c/d.txt"), "c/d.txt").technique == Technique::XPS, "files check: an XPS export after a byte-order mark");
    check(suggestFilingFor(d.filePath("c/e.txt"), "c/e.txt").technique == Technique::XPS, "files check: an XPS export as before");
    check(suggestFilingFor(d.filePath("c/f.txt"), "c/f.txt").technique == Technique::Other, "files check: other UTF-16 text: nothing made up");

    // a sent sample may name only files that came with it: its reference structures too
    {
        const QString outside = d.filePath(QStringLiteral("receiver's own.cif"));
        put(outside, "data_own\n");
        const QByteArray json = QStringLiteral("{\"format\":\"LibreMaterials project\",\"version\":1,\"name\":\"x\",\"structures\":[\"%1\",\"../../up.cif\",\"structures/1 a.cif\"],"
                                               "\"components\":[{\"name\":\"material\",\"stages\":[{\"name\":\"s\",\"specimens\":[{\"name\":\"p\",\"measurements\":[{\"technique\":\"XRD\",\"file\":\"data/001/a.xy\"}]}]}]}]}")
                                    .arg(outside).toUtf8();
        put(d.filePath("forged.lmsample"), storedZip({{QStringLiteral("data/001/a.xy"), QByteArray("10 1\n")}, {QStringLiteral("structures/1 a.cif"), QByteArray("data_a\n")}, {QStringLiteral("sample.lmproj"), json}}));
        QString project;
        Material got;
        check(unpackSample(d.filePath("forged.lmsample"), d.filePath("forged"), &project, &err) && loadProject(project, &got, &err), "files check: a sent sample written by another program opens");
        bool inside = got.structures.size() == 3;
        for (const QString &f : got.structures) inside &= QDir::cleanPath(f).startsWith(d.filePath("forged") + "/");
        check(inside && got.structures.value(2) == d.filePath("forged/structures/1 a.cif"), "files check: its structures name nothing outside its folder");
    }

    // the folder scan: a UTF-16 EMSA export beside an XRD scan is its own measurement; a project file in capitals is no measurement
    touch(d, {"s/sample.brml", "s/OLD.LMPROJ", "s/copy.LmSample"});
    put(d.filePath("s/sample.txt"), utf16(emsa, true));
    const QVector<ImportRow> rows = scanFolder(d.filePath("s"));
    check(rows.size() == 2 && std::none_of(rows.cbegin(), rows.cend(), [](const ImportRow &r) { return !r.sidecars.isEmpty(); })
              && std::any_of(rows.cbegin(), rows.cend(), [](const ImportRow &r) { return r.technique == Technique::EDS; }), "files check: UTF-16 EMSA beside an XRD scan; project files in capitals skipped");

    // codex 01-02: a missing measurement counts in nothing (amounts, evidence, sample count) and is named
    {
        Measurement gone = x;
        gone.stale = QStringLiteral("file missing");
        gone.part = QStringLiteral("B");
        Measurement here = x;
        here.part = QStringLiteral("A");
        const Combined with = combine({QStringLiteral("LiFePO4")}, 1, QString(), {&here, &gone});
        const Combined alone = combine({QStringLiteral("LiFePO4")}, 1, QString(), {&here});
        check(with.composition.valid == alone.composition.valid && with.composition.why == alone.composition.why, "files check: a missing measurement of another part does not stop the amounts");
        check(with.notes.join(' ').contains(QStringLiteral("file missing")), "files check: the missing file is named");
        const Combined none = combine({QStringLiteral("LiFePO4")}, 1, QString(), {&gone});
        check(none.compounds.value(0).status != Status::Confirmed && combinedText(none).contains(QStringLiteral("file missing")), "files check: its evidence is not used, and the text says so");
    }
    // an EMSA spectrum saved as UTF-16 (LE, BE, with a byte-order mark) gives the same result as the plain text
    {
        const QString spec = QStringLiteral("#FORMAT      : EMSA/MAS Spectral Data File\r\n#VERSION     : 1.0\r\n#TITLE       : Spot 1\r\n#XUNITS      : keV\r\n"
                                            "#DATATYPE    : XY\r\n#XPERCHAN    : 0.01\r\n#OFFSET      : 0.0\r\n##OXINSTLABEL: 26, 6.398, Fe\r\n#SPECTRUM    : Spectral Data Starts Here\r\n"
                                            "0.00000, 1.0\r\n0.01000, 2.0\r\n0.02000, 3.0\r\n#ENDOFDATA   : \r\n");
        auto be = [](const QString &s) {
            QByteArray b("\xFE\xFF");
            for (QChar c : s) b.append(char(c.unicode() >> 8)).append(char(c.unicode() & 0xFF));
            return b;
        };
        put(d.filePath("u/plain.txt"), spec.toUtf8());
        put(d.filePath("u/le.txt"), utf16(spec, true));
        put(d.filePath("u/be.txt"), be(spec));
        QString e1, e2, e3;
        const QVector<Measurement> p = measureEds(d.filePath("u/plain.txt"), &e1), l = measureEds(d.filePath("u/le.txt"), &e2), b = measureEds(d.filePath("u/be.txt"), &e3);
        check(p.size() == 1 && l.size() == 1 && b.size() == 1 && e2.isEmpty() && e3.isEmpty(), "files check: EMSA in UTF-16 LE and BE read");
        check(p.size() == 1 && l.size() == 1 && b.size() == 1 && p[0].summary == l[0].summary && p[0].summary == b[0].summary && p[0].conditions.size() == l[0].conditions.size(), "files check: UTF-16 EMSA gives the same result as plain text");
        check(suggestFilingFor(d.filePath("u/be.txt"), "u/be.txt").technique == Technique::EDS, "files check: EMSA in UTF-16 BE recognised");
    }
    // .dta: a Gamry file only by its header; another program's .dta is said not to be read, whatever its folder says
    {
        const QByteArray gamry = "EXPLAIN\r\nTAG\tCV\r\nTITLE\tLABEL\tCyclic Voltammetry\tTest &Identifier\r\n";
        put(d.filePath("g/cv/run.dta"), gamry);
        put(d.filePath("g/cv/RUN2.DTA"), "\r\n" + gamry);
        put(d.filePath("g/cv/named.dta"), "My experiment\r\nTAG\tEISPOT\r\n");
        put(d.filePath("g/cv/u16.dta"), utf16(QString::fromLatin1(gamry), true));
        put(d.filePath("g/cv/lower.dta"), "EXPLAIN\r\ntag\tCV\r\n");
        put(d.filePath("g/cv/fields.dta"), "EXPLAIN\tExperiment\r\nTAG\tCV\r\n");
        put(d.filePath("g/cv/bom.dta"), "\xEF\xBB\xBF \r\n\r\nexplain \r\n TAG \tCV\n");
        put(d.filePath("g/cv/other.dta"), "X\tY\r\n1\t2\r\n");
        put(d.filePath("g/cv/bin.dta"), QByteArray("\x00\x01\x02\x03TAG\tCV", 10));
        put(d.filePath("g/cv/tag.dta"), "TAG\tCV\r\nEXPLAIN\r\n");
        for (const char *f : {"g/cv/run.dta", "g/cv/RUN2.DTA", "g/cv/named.dta", "g/cv/u16.dta", "g/cv/lower.dta", "g/cv/fields.dta", "g/cv/bom.dta"}) {
            const FileSuggestion s = suggestFilingFor(d.filePath(f), f);
            check(s.technique == Technique::Echem && s.techniqueFromContent && s.note.isEmpty() && isGamryDta(d.filePath(f)), "files check: a Gamry .dta by its header");
        }
        for (const char *f : {"g/cv/other.dta", "g/cv/bin.dta", "g/cv/tag.dta"}) {
            const FileSuggestion s = suggestFilingFor(d.filePath(f), f);
            check(s.technique == Technique::Other && s.note.contains(QLatin1String("not a Gamry data file")) && !isGamryDta(d.filePath(f)), "files check: another .dta is not read, and says so");
        }
        check(suggestFiling("g/cv/run.dta").technique == Technique::Echem && !suggestFiling("g/cv/run.dta").techniqueFromContent, "files check: .dta by name alone decides nothing");
        check(!isGamryDta(d.filePath("g/cv/none.dta")), "files check: no file, no Gamry file");
    }
    // a binary file with UTF-16 "EMSA/MAS" inside is not an EDS export
    put(d.filePath("b/bin"), QByteArray("\x01\x00\x02\x00", 4) + utf16(QStringLiteral("x EMSA/MAS"), false));
    check(suggestFilingFor(d.filePath("b/bin"), "b/bin").technique != Technique::EDS, "files check: binary with UTF-16 words is no EMSA");
}

// 01-02: a saved example works like the original; a newer version's project keeps what this one does not know
void testSavedExampleAndNewer() {
    QTemporaryDir q;
    QString err;
    const Material full = exampleMaterial(measureXrdExample(), measureXrdExample(true), measureTgaExampleInert(), measureTgaExampleAir(), measureTgaExampleCycled());
    const Preset p = presetFor("LFP");
    auto amounts = [&](const Material &m) {
        QStringList out;
        for (int k = 0; k < m.components[0].stages.size(); ++k) {
            const auto s = stageMeasurements(m.components[0].stages[k]);
            for (const CompoundRow &r : combine(compoundRows(p, s), int(p.compounds.size()), m.composition, s).compounds) out << r.compound + ": " + amountOf(r) + " " + r.amountText;
        }
        return out;
    };
    const QString file = q.filePath("example copy.lmproj");   // no data files beside it: the example has none
    Material back;
    check(full.simulated && saveProject(full, file, &err) && loadProject(file, &back, &err), "saved example: written and read");
    bool stale = false;
    for (const Stage &s : back.components[0].stages) for (const Specimen &sp : s.specimens) for (const Measurement &x : sp.measurements) stale |= !x.stale.isEmpty();
    check(back.simulated && !stale, "saved example: still simulated, no file missing");
    check(amounts(back) == amounts(full) && !amounts(back).filter(QRegularExpression("\\d")).isEmpty(), "saved example: the same amounts as the original");
    check(projectData(back, file) == projectData(full, file), "saved example: saved again the same");

    // a newer version's file: unknown entries and values are named, kept and written back unchanged
    QJsonObject o = QJsonDocument::fromJson(projectData(full, file)).object();
    o["version"] = 3;
    o.remove("simulated");
    o["future_sample"] = QJsonObject{{"kind", "new"}};
    QJsonArray comps = o["components"].toArray();
    QJsonObject c0 = comps[0].toObject();
    QJsonArray stages = c0["stages"].toArray();
    QJsonObject s0 = stages[0].toObject();
    s0["future_stage"] = 7;
    QJsonArray specs = s0["specimens"].toArray();
    QJsonObject sp0 = specs[0].toObject();
    QJsonArray meas = sp0["measurements"].toArray();
    QJsonObject m0 = meas[0].toObject();
    m0["future_measurement"] = QJsonArray{1, 2};
    m0["technique"] = "XRF";
    QJsonArray ev = m0["evidence"].toArray();
    if (!ev.isEmpty()) {
        QJsonObject e0 = ev[0].toObject();
        e0["future_evidence"] = "x", e0["seen"] = "traces";
        ev[0] = e0, m0["evidence"] = ev;
    }
    meas[0] = m0, sp0["measurements"] = meas, specs[0] = sp0, s0["specimens"] = specs, stages[0] = s0, c0["stages"] = stages, comps[0] = c0, o["components"] = comps;
    const QString newer = q.filePath("newer.lmproj");
    {
        QFile f(newer);
        f.open(QIODevice::WriteOnly), f.write(QJsonDocument(o).toJson()), f.close();
    }
    Material n;
    check(loadProject(newer, &n, &err) && !n.simulated, "newer file: opens");
    const QString all = n.notShown.join('|');
    check(all.contains("future_sample") && all.contains("future_stage") && all.contains("future_measurement") && all.contains("XRF") && (ev.isEmpty() || (all.contains("future_evidence") && all.contains("traces"))),
          ("newer file: what is not shown is named: " + all.toUtf8()).constData());
    check(n.components[0].stages[0].specimens[0].measurements[0].technique == Technique::Other && notShownText(n).contains("newer version"), "newer file: an unknown method shows as Other, and the note says why");
    const QString again = q.filePath("newer again.lmproj");
    check(saveProject(n, again, &err), "newer file: saved");
    QFile a(again);
    a.open(QIODevice::ReadOnly);
    check(QJsonDocument::fromJson(a.readAll()).object() == o, "newer file: saved back with every entry unchanged");
    Material plain;
    check(loadProject(file, &plain, &err) && plain.notShown.isEmpty() && notShownText(plain).isEmpty(), "a file of this version: nothing to say");
}

// codex 01-02: the example sent without files; nothing read is dropped, on saving or on analysing again
void testKeptEverywhere() {
    QTemporaryDir q;
    QString err;
    const Material full = exampleMaterial(measureXrdExample(), measureXrdExample(true), measureTgaExampleInert(), measureTgaExampleAir(), measureTgaExampleCycled());
    // 1. a saved example sent: a real file where a made-up name points is not packed; the copy stays simulated
    QDir().mkpath(q.filePath("study/as made/XRD"));
    {
        QFile f(q.filePath("study/as made/XRD/electrode.xy"));
        f.open(QIODevice::WriteOnly), f.write("private numbers 1 2 3\n"), f.close();
    }
    const QString saved = q.filePath("study/example.lmproj");
    Material ex;
    check(saveProject(full, saved, &err) && loadProject(saved, &ex, &err) && ex.simulated, "send example: saved and opened");
    QString firstFile;
    for (const Stage &s : ex.components[0].stages) for (const Specimen &sp : s.specimens) for (const Measurement &x : sp.measurements) if (firstFile.isEmpty()) firstFile = x.file;
    check(QFileInfo(firstFile).isRelative(), ("send example: made-up names stay as written: " + firstFile.toUtf8()).constData());
    QStringList missing;
    const QString sent = q.filePath("example.lmsample");
    check(packSample(ex, sent, &missing, &err) && missing.isEmpty(), "send example: made, no file said missing");
    QString proj;
    check(unpackSample(sent, q.filePath("got"), &proj, &err), "send example: unpacked");
    check(!QDir(q.filePath("got/data")).exists(), "send example: no data files packed (not even one at a made-up name)");
    Material got;
    check(loadProject(proj, &got, &err) && got.simulated && projectData(got, proj) == projectData(ex, proj), "send example: the copy is the example, still simulated");

    // a file to read: every kind of entry this version cannot use
    QJsonObject m0{{"technique", "TGA"}, {"weight", "full"},
                   {"conditions", QJsonArray{QJsonObject{{"name", "gas"}, {"value", "air"}, {"future_unit", "mL/min"}}}},
                   {"evidence", QJsonArray{QJsonObject{{"compound", "PVDF"}, {"seen", "present"}, {"detail", ""}, {"clear", false}, {"future_score", 0.9}}}},
                   {"mass_changes", QJsonObject{{"atmosphere", "air"}, {"water", 0.1}, {"loss", 5.0}, {"net", -5.0}, {"gain", 0.0}, {"to_T", 800.0}, {"gas_typed", false}, {"gain_mid_T", QJsonValue()}, {"future_calibration", 42}}},
                   {"amounts", QJsonObject{{"weight", "not checked"}, {"verdict", ""}, {"reason", ""}, {"todo", ""},
                                           {"lines", QJsonArray{QJsonObject{{"element", "Fe"}, {"line", ""}, {"at", 3.0}, {"weight", "full"}, {"reason", ""}, {"mixed", false}, {"s", QJsonValue()}, {"future_line", true}},
                                                                QJsonObject{{"element", "Fe"}, {"at", QJsonValue()}, {"upper_limit", 2.5}}}}}},
                   {"phase_amounts", QJsonArray{QJsonObject{{"compound", "LiFePO4"}, {"wt", 80.0}, {"wt_s", 1.0}, {"mol", QJsonValue()}, {"mol_s", QJsonValue()}, {"limit", QJsonValue()}, {"note", ""}, {"mark", ""}, {"future_share", "x"}}}}};
    QJsonObject m1{{"technique", 42}, {"weight", "not checked"}, {"conditions", QJsonArray{}}, {"evidence", QJsonArray{}}};
    QJsonObject o{{"format", "LibreMaterials project"}, {"version", 2}, {"name", "n"}, {"type", "solid-state cell"}, {"maker", ""}, {"chemistry", ""}, {"composition", ""}, {"structures", QJsonArray{}},
                  {"components", QJsonArray{QJsonObject{{"name", "c"}, {"stages", QJsonArray{QJsonObject{{"name", "s"}, {"treatment", ""}, {"parameters", QJsonArray{}}, {"parent", -1},
                                                                                                          {"specimens", QJsonArray{QJsonObject{{"name", "p"}, {"prep", QJsonArray{}}, {"measurements", QJsonArray{m0, m1}}}}}}}}},
                                            QJsonObject{{"name", "future part"}, {"future_parts", QJsonArray{1}}}}}};
    const QString in = q.filePath("kept.lmproj"), out = q.filePath("kept again.lmproj");
    {
        QFile f(in);
        f.open(QIODevice::WriteOnly), f.write(QJsonDocument(o).toJson()), f.close();
    }
    Material n;
    check(loadProject(in, &n, &err) && n.components.size() == 1, "kept: opens");
    const QString all = n.notShown.join('|');
    check(all.contains("upper_limit") && all.contains("future part") && all.contains("solid-state cell") && all.contains("42"), ("kept: named on opening: " + all.toUtf8()).constData());
    auto reread = [&](const Material &m) {
        saveProject(m, out, &err);
        QFile f(out);
        f.open(QIODevice::ReadOnly);
        return QJsonDocument::fromJson(f.readAll()).object();
    };
    // 3 and 5: open and save: the line without a value, phase shares under an unchecked weight, a component without stages,
    // an unknown type in a version-2 file and a technique that is not a string all come back as written
    check(reread(n) == o, ("kept: saved back unchanged: " + QJsonDocument(reread(n)).toJson(QJsonDocument::Compact)).constData());
    Material old1 = n;
    QJsonObject o1 = o;
    o1["version"] = 1;
    {
        QFile f(in);
        f.open(QIODevice::WriteOnly), f.write(QJsonDocument(o1).toJson()), f.close();
    }
    check(loadProject(in, &old1, &err) && old1.type == SampleType::Cell, "kept: an older file's \"... cell\" is still a cell");
    check(!notShownText(old1).contains("newer version") && notShownText(old1).contains("not shown here"), ("kept: a version-1 file is not called newer: " + notShownText(old1).toUtf8()).constData());
    {   // kept entries go back where they stood; a non-object entry stays as it was
        QJsonObject o2 = o;
        QJsonObject mm = m0, am = mm["amounts"].toObject();
        QJsonArray ls = am["lines"].toArray();
        ls.prepend(ls.takeAt(1));   // the line without a value first
        am["lines"] = ls, mm["amounts"] = am;
        QJsonObject c0 = o["components"].toArray()[0].toObject(), st = c0["stages"].toArray()[0].toObject(), sp = st["specimens"].toArray()[0].toObject();
        sp["measurements"] = QJsonArray{mm, m1}, st["specimens"] = QJsonArray{sp}, c0["stages"] = QJsonArray{st};
        o2["components"] = QJsonArray{QJsonObject{{"name", "future part"}, {"future_parts", QJsonArray{1}}}, c0, QJsonValue("odd entry")};
        QFile f(in);
        f.open(QIODevice::WriteOnly), f.write(QJsonDocument(o2).toJson()), f.close();
        Material n2;
        check(loadProject(in, &n2, &err) && reread(n2) == o2, ("kept: places kept, a text entry kept: " + QJsonDocument(reread(n2)).toJson(QJsonDocument::Compact)).constData());
        // every component without stages: the sample's own entries stay, no made-up component is saved
        QJsonObject o3 = o2;
        o3["components"] = QJsonArray{QJsonObject{{"name", "future part"}, {"future_parts", QJsonArray{1}}}};
        o3["maker"] = "Lab", o3["chemistry"] = "LFP", o3["composition"] = "LiFePO4 90, C 10", o3["type"] = "powder";
        f.open(QIODevice::WriteOnly | QIODevice::Truncate), f.write(QJsonDocument(o3).toJson()), f.close();
        Material n3;
        check(loadProject(in, &n3, &err) && n3.components.size() == 1 && reread(n3) == o3, ("kept: only stage-less components: saved unchanged: " + QJsonDocument(reread(n3)).toJson(QJsonDocument::Compact)).constData());
    }

    // 2. analysed again: a fresh result keeps the unknown entries of the old one, inside too
    const Measurement &was = n.components[0].stages[0].specimens[0].measurements[0];
    Measurement fresh;
    fresh.technique = Technique::TGA, fresh.weight = Weight::WithCare;
    fresh.conditions << Field{"gas", "air", {}};
    fresh.evidence << Evidence{"PVDF", Seen::Present, "new", false, {}};
    fresh.mass.atmosphere = "air", fresh.mass.loss = 5.5, fresh.mass.net = -5.5;
    fresh.amounts << Amount{"Fe", "", 3.1, Weight::Full, {}, false};
    fresh.shares << PhaseShare{"LiFePO4", 81, 1, NAN, NAN, NAN, {}, {}, {}};
    keepUnknown(was, &fresh);
    Material again = n;
    again.components[0].stages[0].specimens[0].measurements[0] = fresh;
    const QJsonObject a = reread(again)["components"].toArray()[0].toObject()["stages"].toArray()[0].toObject()["specimens"].toArray()[0].toObject()["measurements"].toArray()[0].toObject();
    check(a["mass_changes"].toObject()["future_calibration"].toInt() == 42 && a["mass_changes"].toObject()["loss"].toDouble() == 5.5, "analysed again: mass changes keep an unknown entry");
    check(a["conditions"].toArray()[0].toObject()["future_unit"] == QJsonValue("mL/min") && a["evidence"].toArray()[0].toObject()["future_score"] == QJsonValue(0.9), "analysed again: conditions and evidence keep theirs");
    const QJsonArray lines = a["amounts"].toObject()["lines"].toArray();
    check(lines.size() == 2 && lines[0].toObject()["future_line"] == QJsonValue(true) && lines[1].toObject() == QJsonObject{{"element", "Fe"}, {"at", QJsonValue()}, {"upper_limit", 2.5}},
          "analysed again: amount lines keep theirs, and the line without a value stays");
    check(a["phase_amounts"].toArray()[0].toObject()["future_share"] == QJsonValue("x") && a["weight"] == QJsonValue("with care"), "analysed again: phase shares keep theirs; the new weight is written");
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    testModel();
    testRule();
    testConclusionTable();
    testFiling();
    testLinkedCores();
    testFormula();
    testExampleAndProject();
    testImporter();
    testOldProject();
    testEntered();
    testIr();
    testRaman();
    testTga();
    testTableAndSending();
    testXpsAnswers();
    testCombine();
    testOldFile();
    testReview();
    testFilesCheck();
    testSavedExampleAndNewer();
    testKeptEverywhere();
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
