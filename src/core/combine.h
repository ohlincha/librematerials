#pragma once
// All methods beside each other for one sample: per compound the amounts and what the methods together say, per element the
// at.% of XRD (bulk, crystalline part), of XPS (surface) and of the composition the user expects. No average of finished
// answers: a value stays with its method, and a difference is a question. docs/conclusions.md, "Amounts and elements".
#include "core/amounts.h"
#include "core/evidence.h"

#include <QJsonObject>

namespace lm {

struct Part {
    QString compound;
    double wt = 0;
    QString group;      // entered with others: "Na-CMC + SBR" or "PVDF or PTFE"; wt is then an equal share, only for the elements
    double groupWt = 0;
};
// "LiFePO4 90, PVDF 5, C 5", also "Na-CMC + SBR 4" (both, 4 together) and "PVDF or PTFE 5" (one of them): weight parts, brought to 100. false: `why` names the entry that cannot be read
bool parseComposition(const QString &text, QVector<Part> *parts, QString *why = nullptr, bool keep = false);   // keep: the entries that can be read stay

enum class Status { Confirmed, Contradicted, NotSeen, Unknown, NotFound };   // NotSeen: expected; NotFound: nobody expected it
QString statusName(Status s);

struct CompoundRow {
    QString compound;
    bool expected = false;
    double expectedWt = NAN;
    PhaseShare xrd;          // compound empty: XRD says nothing about it
    Conclusion conclusion;
    Status status = Status::Unknown;
    CompoundAmount amount;   // of the whole sample, from all methods together (core/amounts.h); compound empty: not considered
    QString group;           // expected together with others or instead of them (Part::group)
    QString amountText;      // what decides it, what would, and how it compares with the expected amount
    QString text;            // one or two sentences: by which method, the limit, or which method could tell
};
struct ElementRow {
    QString element;
    double expected = NAN, xrd = NAN, sXrd = NAN, xps = NAN, sXps = NAN;   // at.%, without H
    QString text;            // the difference, only where it is larger than the uncertainties
};
struct Combined {
    QVector<CompoundRow> compounds;
    Composition composition;         // from all measurements together; valid: some method gives amounts
    QStringList notes;               // sums that are decided, contradictions, a part no method sees
    QVector<ElementRow> elements;    // empty when no method gives amounts
    QStringList cannotSee;           // one line per method used
    QString xrdVerdict, xrdReason, xpsVerdict, xpsReason;
    QString xpsSigma;                // where the ± of XPS comes from; empty: from its program, or no XPS
    bool hasXrd() const { return !xrdVerdict.isEmpty(); }
};
// rows: the compounds of the table, the first `expected` of them those of the chemistry; composition: may be empty
Combined combine(const QStringList &rows, int expected, const QString &composition, const QVector<const Measurement *> &ms);

QString amountOf(const CompoundRow &r);              // "80 ± 2 *", "< 3.1", "0–23"; empty: nothing
QString amountCell(double v, double s);             // "38.2 ± 2.9"
QString wtCell(const PhaseShare &p);                 // the same with "< 1.2" for a phase not found and "(1 line)" for a rough one; empty: nothing
QJsonObject combinedObject(const Combined &c);
QString combinedText(const Combined &c);             // plain text, the same numbers and words

}  // namespace lm
