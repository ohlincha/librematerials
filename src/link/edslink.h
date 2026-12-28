#pragma once
// EDS files through LibreEDS: an AZtec project (.oip) gives one measurement per AZtec sample, an EMSA text file one.
// Elements only: the result line has the percentages; it makes no statement about compounds.
#include "core/samplemodel.h"

namespace eds { struct Spectrum; }

namespace lm {

// one EDS result from the spectra of one sample (an AZtec project or one EMSA file)
Measurement summariseEds(const QString &path, const QString &sample, const QVector<const eds::Spectrum *> &all);

QVector<Measurement> measureEds(const QString &path, QString *error);
bool isEmsaFile(const QString &path);   // a .txt that is an EDS spectrum

}  // namespace lm
