#pragma once
// ONE composition of a sample from all its measurements: weighted least squares over the weight fractions of the compounds, each
// method with its own basis and blind spots. docs/combined.md. The expected composition's numbers never enter.
#include "core/samplemodel.h"

#include <QMap>

namespace lm {

QMap<QString, double> atomsOf(const QString &compound);   // per formula unit
double massOfAtoms(const QMap<QString, double> &n);        // g/mol; NaN: an element without a mass here
bool isPolymer(const QString &compound);
bool isCarbon(const QString &compound);

// One unknown: a compound, or one of the two forms of carbon.
struct Unknown {
    QString compound, name;    // key; as shown ("amorphous carbon")
    bool crystalline = true;
    bool surface = false;      // only XPS shows it: a layer
    bool shown = false;        // some measurement shows that it is there (not how much)
};
// What one method says about the composition; the plain numbers, so the study can make them without the programs.
struct Observation {
    enum Kind { Xrd, TgaInert, TgaAir, Elements } kind = Xrd;
    Technique technique = Technique::XRD;
    bool care = false;
    QVector<PhaseShare> shares;               // Xrd: % among the crystalline phases, and limits
    MassChanges mass;                         // TGA
    QVector<Amount> elements;                 // Elements: at.% among those measured
    QString name() const;
};

struct Range { double v = NAN, lo1 = NAN, hi1 = NAN, lo2 = NAN, hi2 = NAN; bool decided = false; double s() const { return (hi1 - lo1) / 2; } };
struct CompoundAmount {
    QString compound, name;
    Range wt, mol;             // %
    bool bySum = false;        // decided only if nothing else is in the sample
    bool conflict = false;     // two methods contradict each other here: wt is the range of both
    QStringList from;          // the methods that decide it
    bool shown = true;         // false: no measurement shows it
    QStringList without;       // undecided, but decided as `ifWt` when these one or two unknowns, which nothing shows, are not there
    Range ifWt;
    bool ifBySum = false;
    QString advice;            // undecided: the measurement that would decide it; empty: none of those known here
};
struct Together { QStringList compounds, names; Range wt; QString advice; bool bySum = false; };   // undecided one by one, decided as a sum
struct ElementTotal { QString element; Range at; };                            // at.% without H
struct Clash { QString a, b, compound, text; };
struct Composition {
    bool valid = false;        // some method gives amounts
    QString why;               // not valid although measurements give amounts: why, in plain words, and what to do
    QVector<CompoundAmount> compounds;   // one per compound (carbon: both forms together)
    QVector<CompoundAmount> forms;       // graphite and amorphous carbon, when both are considered
    QVector<Together> together;
    QVector<ElementTotal> elements;
    QVector<Clash> clashes;
    Range unseen;              // the part no method sees; v finite only when the measurements ask for it
    double chi2 = 0;
};
Composition solveComposition(const QVector<Unknown> &unknowns, const QVector<Observation> &observations);

QString rangeCell(const Range &r);   // "76 ± 2", "< 3.1", "0–23"

}  // namespace lm
