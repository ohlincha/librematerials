#include "core/presets.h"
#include "core/formula.h"

namespace lm {

QVector<Preset> presets() {
    QVector<Preset> v;
    Preset lfp;
    lfp.chemistry = QStringLiteral("LFP");
    lfp.title = QStringLiteral("LiFePO₄ cathode");
    lfp.compounds = {"LiFePO4", "FePO4", "Graphite", "LiF", "Li2CO3", "Fe2O3", "Al"};
    lfp.questions = {{"LiFePO₄ present?", "LiFePO4", false},
                     {"Delithiated (FePO₄)?", "FePO4", false},
                     {"Fluoride formed?", "LiF", false},
                     {"Oxidised (Fe₂O₃)?", "Fe2O3", false}};
    v << lfp;
    return v;
}

Preset presetFor(const QString &chemistry) {
    for (const Preset &p : presets())
        if (p.chemistry.compare(chemistry, Qt::CaseInsensitive) == 0) return p;
    return {};
}

QString answerQuestion(const Question &q, Answer a) {
    switch (a) {
    case Answer::Present: return q.yesWhenAbsent ? QStringLiteral("no") : QStringLiteral("yes");
    case Answer::RuledOut: return q.yesWhenAbsent ? QStringLiteral("none seen") : QStringLiteral("not seen");   // not seeing it is no proof: see the compound's reasons
    case Answer::Disagree: return QStringLiteral("measurements disagree");
    case Answer::Undecided:
    case Answer::Open:
    case Answer::NoData: break;
    }
    return QStringLiteral("not known");
}

QStringList compoundRows(const Preset &p, const QVector<const Measurement *> &measurements) {
    QStringList rows = p.compounds, keys;
    for (const QString &r : rows) keys << canonicalFormula(r);
    for (const Measurement *m : measurements)   // a measured absence of something nobody expected adds no row
        for (const Evidence &e : m->evidence)
            if (e.seen != Seen::Absent && !keys.contains(canonicalFormula(e.compound))) {
                rows << e.compound;
                keys << canonicalFormula(e.compound);
            }
    return rows;
}

}  // namespace lm
