#pragma once
// The weighting rule: one answer per compound and stage from every measurement that speaks about it.
//  - No data, no conclusion. A technique that did not look says nothing.
//  - Not reportable measurements carry no weight (shown greyed with the reason).
//  - Not checked (no checker yet) measurements are shown but never decide.
//  - Present is settled by one Usable measurement, or by Usable-with-care ones from two different techniques.
//    A phase that is clear on its own (Evidence::clear) settles it although its scan needs care for something else.
//  - Only a measured absence rules out, and only within what the technique sees (EDS never rules out Li);
//    the same settling rule applies.
//  - An absence that is not settled (a scan that needs care) is still "Not found" when nobody saw a sign of the compound;
//    the reason says that it is not certain. "Could be present" needs a sign of the compound itself.
//  - An absence does not reach shallower than its method. When a method that sees less deep (XPS) shows the elements of the
//    compound but cannot tell the compound, the answer is "Not determined".
//  Every combination is in docs/conclusions.md, and tests/test_materials.cpp goes through it row by row.
//  - Techniques see different things. Found by one and not by another is no contradiction: a surface layer shows in
//    XPS and not in XRD, a buried or crystalline phase the other way round. It is present, and the answer says where.
//    Only the same technique saying both is Disagree (compare the specimens first).
//  - A settled absence outweighs "possible" and "hidden", except that XRD alone (blind to thin and amorphous layers)
//    does not outweigh another method's own signal.
#include "core/samplemodel.h"

namespace lm {

enum class Answer {
    NoData,      // nothing measured that could speak about it
    Open,        // signs of it that do not settle it (possible, hidden, found with care or unchecked): could be present
    Present,
    RuledOut,    // looked for and not found; Conclusion::certain says whether that is settled
    Disagree,
    Undecided    // not found, but a method that sees less deep shows its elements and cannot tell the compound
};
QString answerName(Answer a);

// What a technique sees (depth, phases), shown next to its statements: a surface finding and a bulk absence
// can both be right.
QString techniqueScope(Technique t);

// How deep a technique sees, roughly, in nm (only the order matters).
double techniqueDepth(Technique t);

// Whether `t` can rule out `compound` by not seeing it (light elements are outside EDS).
bool canRuleOut(Technique t, const QString &compound);

struct Conclusion {
    QString compound;
    Answer answer = Answer::NoData;
    bool certain = true;   // false: not found, but only by measurements that cannot settle it
    int counted = 0;    // measurements that carried weight
    int ignored = 0;    // not reportable ones (shown greyed)
    QVector<Technique> foundBy, absentBy;   // the checked measurements that found it; those that did not
    QVector<Technique> alsoBy;              // found by a method nothing here checks (Raman, IR): it agrees, it confirms nothing
    QString why;        // the answer in words: who found it, who did not, and what that can mean
};

// All measurements of one stage (any specimen); the caller decides which specimens are comparable.
Conclusion conclude(const QString &compound, const QVector<const Measurement *> &measurements);

}  // namespace lm
