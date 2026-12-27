#pragma once
// Vibrational bands that identify a compound (IR and Raman), each with its source. A compound counts as found
// when two or more of its bands have a peak within the tolerance, possible with one; a missing band rules nothing
// out (overlaps, weak bands, ATR depth, fluorescence), so IR and Raman never give a measured absence here.
#include "core/samplemodel.h"

namespace lm {

struct Band {
    double cm;          // cm⁻¹
    const char *what;   // the vibration, short
};
struct BandSet {
    const char *compound;   // key (formula or common name)
    Technique technique;
    QVector<Band> bands;
    double tolerance;       // cm⁻¹
    const char *source;     // short citation
};
const QVector<BandSet> &bandLibrary();

// evidence from the peaks of one spectrum (positions in cm⁻¹) measured over [lo, hi]
QVector<Evidence> bandEvidence(Technique t, const QVector<double> &peaks, double lo, double hi);

}  // namespace lm
