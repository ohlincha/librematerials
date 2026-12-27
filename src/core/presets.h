#pragma once
// Chemistry presets: the compounds expected in a sample of that chemistry (rows of the grid, in this order) and
// the questions asked of each stage, each answered from one compound's conclusion. Further presets (NMC grades)
// wait for their compound lists (open question).
#include "core/evidence.h"

namespace lm {

struct Question {
    QString text;       // "Delithiated (FePO₄)?"
    QString compound;   // answered from this compound's conclusion
    bool yesWhenAbsent; // true: the answer is yes when the compound is ruled out
};

struct Preset {
    QString chemistry;          // "LFP"
    QString title;              // "LiFePO₄ cathode"
    QStringList compounds;      // formula keys, the same as the adapters use
    QVector<Question> questions;
};

QVector<Preset> presets();
Preset presetFor(const QString &chemistry);   // empty compounds: no preset (the rows come from the evidence)

// The question's answer for a conclusion: "yes", "no", "not seen"/"none seen" (looked for, not found), "not known" (open, no data) or "measurements disagree".
QString answerQuestion(const Question &q, Answer a);
inline QString answerQuestion(const Question &q, const Conclusion &c) { return answerQuestion(q, c.certain ? c.answer : Answer::Open); }   // an uncertain absence answers no question

// Rows for a stage: the preset's compounds first, then any other compound the evidence finds or suspects
// (unexpected findings stand out at the bottom); measured absences of unexpected compounds add no row.
QStringList compoundRows(const Preset &p, const QVector<const Measurement *> &measurements);

}  // namespace lm
