#pragma once
// Battery-cycler files (Neware .nda, .ndax) read and analysed by LibreCycler's core: capacity, retention and
// coulombic efficiency as the measurement's one-line result. It says nothing about compounds.
#include "core/samplemodel.h"

namespace lm {

bool measureCycling(const QString &path, Measurement *out, QString *error);

}  // namespace lm
