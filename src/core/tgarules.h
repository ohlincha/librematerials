#pragma once
// What a TGA run's steps say about the compounds of a battery electrode, each rule with its source. TGA does not
// identify a compound: a step in a compound's temperature range only says it could be there (Possible), several
// compounds can share a range, and a missing step rules nothing out (a small amount, an overlapping step, a
// compound already gone). So TGA never gives a measured absence. Atmosphere matters: carbon burns and LiFePO₄
// gains mass only with oxygen.
#include "core/samplemodel.h"

#include <cmath>

namespace lm {

enum class TgaAtmosphere { Unknown, Inert, Air };

struct TgaStepData {
    double onset = NAN, peak = NAN, endset = NAN;   // °C: tangent onset, DTG peak, endset
    double lossPct = NAN;                           // % of the reference mass (positive: loss)
};

// One TGA run as LibreThermal analysed it (filled by thermallink; plain numbers so the rules are testable alone).
struct TgaData {
    TgaAtmosphere atmosphere = TgaAtmosphere::Unknown;
    QVector<TgaStepData> steps;    // mass-loss steps on the main heating segment
    double gainPct = 0;            // the largest mass rise on that segment (% of the reference mass)
    double gainFromT = NAN, gainToT = NAN, gainMidT = NAN;   // °C: where it starts, ends, reaches half
    double fromT = NAN, toT = NAN; // °C: the heating segment
    double residuePct = NAN;
};

struct TgaRule {
    const char *compound;
    bool gain;                     // a mass gain (true) or a mass-loss step's DTG peak (false)
    bool airOnly;                  // needs oxygen
    double lo, hi;                 // °C
    const char *what;
    const char *source;            // short citation
};
const QVector<TgaRule> &tgaRules();

// Full oxidation of LiFePO₄ to Li₃Fe₂(PO₄)₃ + ½ Fe₂O₃ (one O per two LiFePO₄): mass gain in % of LiFePO₄,
// from standard atomic weights.
double lfpOxidationGainPct();

// the smallest mass gain counted (as LibreThermal's smallest step, 0.5 %)
constexpr double kMinGainPct = 0.5;

QVector<Evidence> tgaEvidence(const TgaData &d);

QString tgaAtmosphereName(TgaAtmosphere a);

}  // namespace lm
