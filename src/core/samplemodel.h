#pragma once
// LibreMaterials data model: material → components → stages (a tree) → specimens → measurements → evidence.
// A sample without a history is one material with one component and one stage; nothing else is asked for.
// Header names are unique across the linked program cores on purpose (they all use core/<name>.h).
#include <cmath>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace lm {

enum class Technique { XRD, XPS, EDS, Raman, IR, TGA, Echem, Cycling, NMR, SEM, Other };
QString techniqueName(Technique t);

// What a measurement's own program said about it, used as its weight.
enum class Weight {
    Full,           // "Usable": can settle a question alone
    WithCare,       // "Usable, with care": weaker; cannot settle alone
    NotReportable,  // shown greyed with its reason; no weight
    NotChecked      // no checker for this technique yet: shown, never decisive
};
Weight weightFromVerdict(const QString &verdict);   // the programs' verdict strings; empty → NotChecked
QString weightName(Weight w);
Weight weaker(Weight a, Weight b);   // the one that decides less

enum class Redo { None, Refit, Remeasure };   // bad fit on good data vs a bad measurement

// A name/value read from a file (conditions) or entered once (prep, stage parameters).
struct Field {
    QString name, value;   // value "not stated" when the file does not say
    QJsonObject extra;     // entries of a newer version's project file: not shown, written back unchanged (the same in every struct below)
};
inline const QString kNotStated = QStringLiteral("not stated");

// What one measurement says about one compound.
enum class Seen {
    Present,   // found
    Possible,  // lines/peaks consistent but not conclusive
    Hidden,    // could be present under another compound's signal (e.g. LiF lines under Al)
    Absent     // looked for, within what the technique sees, and not found (a measured absence)
};
struct Evidence {
    QString compound;   // key, e.g. "LiFePO4", "PVDF", "LiF"
    Seen seen = Seen::Possible;
    QString detail;     // the program's reason, short
    bool clear = false; // found beyond doubt: what else needs care in this measurement does not concern it
    QJsonObject extra;
};

// How much of an element one line gives (XPS): kept apart from the compounds, with its own weight and reason.
struct Amount {
    QString element, line;   // "Al", "Al 2p"
    double at = 0;           // at.%
    Weight weight = Weight::NotChecked;
    QString reason;          // the program's own words on this line
    bool mixed = false;      // the signal may be another element's: it does not show that this one is there (nor does a file that does not say)
    double s = NAN;          // 1 σ, where the program gives one (XRD; LibreXPS gives none for its at.%)
    QJsonObject extra;
};

// The amount of one compound among the crystalline phases found (XRD).
struct PhaseShare {
    QString compound;
    double wt = NAN, sWt = NAN, mol = NAN, sMol = NAN;   // %, 1 σ
    double limit = NAN;      // not found: less than this wt%
    QString note;            // "or B": a phase with nearly the same lines, the amount is that of one of them
    QString mark;            // "1 line": what makes this amount a rough one; empty: nothing
    QJsonObject extra;
};

// The mass changes of a TGA run, % of the initial mass (losses and gains positive).
struct MassChanges {
    QString atmosphere;          // "air", "inert"; empty: not stated, no amounts from it
    double water = 0;            // lost below 150 °C
    double loss = NAN;           // the steps between 200 and 650 °C
    double net = NAN;            // change from 150 °C to the end: gain > 0, loss < 0
    double gain = 0;             // the largest rise
    double toT = NAN;            // °C, the end of the run
    bool typed = false;          // the gas was set by the user: kept when the file is analysed again
    double gainMidT = NAN;       // °C, where the rise is half done; NAN: not known (files before 0.2.1)
    QJsonObject extra;
};

struct Measurement {
    QString file;                 // path of the main file (sidecars stay next to it)
    Technique technique = Technique::Other;
    QVector<Field> conditions;    // read from the file
    Weight weight = Weight::NotChecked;
    QString weightReason;         // why with care / not reportable
    QString verdict;              // the program's own answer ("Do not report", "Phases not identified"); empty: weightName(weight)
    QString todo;                 // the program's own remedy
    // a second answer, for "how much" (XPS: the at.%); weight above is then for "which compound"
    Weight amountWeight = Weight::NotChecked;   // NotChecked: no such answer
    QString amountVerdict, amountReason, amountTodo;
    QVector<Amount> amounts;     // XRD: line empty, at.% of the crystalline part; EDS: line empty, at.% of the elements counted
    QVector<PhaseShare> shares;  // XRD
    MassChanges mass;            // TGA
    Redo redo = Redo::None;
    QString part;                 // which sample within a file that holds several (an AZtec project, an XPS export)
    QString summary;              // a result that is not about compounds: capacity, element percentages
    QVector<Evidence> evidence;
    QStringList sidecars;         // files that belong to it (pictures, text exports)
    QString date, by, note;       // typed in the table; the date also from the file when it states one
    QString stale;                // not saved: why the file could not be analysed again (missing, unreadable, ...); its result then enters no amounts
    QJsonObject extra, amountsExtra;   // a newer version's entries of the measurement and of its "amounts"
    QJsonArray amountsKept;            // amount lines this version cannot use (no value): written back unchanged
    QList<int> amountsKeptAt;          // where each stood among the lines read (written back there)
};
bool hasResult(const Measurement &m);   // it holds some answer: evidence, a summary, amounts, phase shares or mass changes
QString verdictText(const Measurement &m);   // its program's own answer, else the weight in words
// one line for the table: what it found, or why it says nothing; absences only of the compounds asked about
QString resultLine(const Measurement &m, const QStringList &expected = {});

// One piece of a stage prepared for a technique: prep entered once by whoever made it.
struct Specimen {
    QString name;
    QStringList prep;             // e.g. "on foil", "dried in vacuum", "Ar transfer", "sputtered"
    QString recipe;               // electrodes made from a stage: e.g. "active : CMC = 9 : 1"
    QVector<Measurement> measurements;
    QJsonObject extra;
};

// A step in the material's history. parent < 0: the first stage (as received / pristine).
struct Stage {
    QString name;                 // "as received", "as made", "after 100 cycles", ...
    QString treatment;            // what was done to the parent
    QVector<Field> parameters;    // temperature, atmosphere, time ... (typed by the user)
    int parent = -1;              // index into Component::stages; branches share a parent
    QVector<int> mixedWith;       // further samples it was made from (an electrode: active material + carbon + binder); all earlier in the list
    QVector<Specimen> specimens;
    QJsonObject extra;
};

struct Component {
    QString name;                 // "cathode", "anode", "separator", "electrolyte extract"; "material" when single
    QVector<Stage> stages;
    QJsonObject extra;
    bool placeholder = false;     // made on opening a file whose components all lack stages: not saved while it holds nothing
    QVector<int> children(int stage) const;   // stages whose parent is `stage`
    QVector<int> path(int stage) const;       // from the first stage to `stage`
    bool contains(int ancestor, int stage) const;   // ancestor is stage, or stage was made from it
};

enum class SampleType { Cell, ReferenceSheet, Other };

struct Material {
    QString name;
    SampleType type = SampleType::Other;
    QString maker;                // for cells
    QString chemistry;            // "LFP", "NMC", ... : selects the preset (expected compounds per technique)
    QString composition;          // what the user expects, weight %: "LiFePO4 90, PVDF 5, C 5"
    QStringList structures;       // the user's own reference structures for the XRD scans of this sample (CIF or card)
    QVector<Component> components;
    bool simulated = false;       // the example sample, or a saved copy of it: made-up data, no files to look for
    QJsonObject extra;            // a newer version's entries (and its format version)
    QJsonArray componentsKept;    // components without a stage (a newer version's?): not shown, written back unchanged
    QList<int> componentsKeptAt;  // where each stood among the components read
    QStringList notShown;         // not saved: what a newer version wrote that this one does not show (kept in extra)
    static Material single(const QString &name);   // one component, one stage: a sample without history
};

}  // namespace lm
