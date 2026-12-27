#pragma once
// LibreXRD's analysis as LibreMaterials evidence. Only this library sees LibreXRD's headers.
#include "core/samplemodel.h"

namespace lm {

// Reads and analyses one scan with LibreXRD's core against its built-in references plus `referenceFiles`
// (CIFs, cards). false + error when the file cannot be read.
bool measureXrd(const QString &path, const QStringList &referenceFiles, Measurement *out, QString *error);

// LibreXRD's calculated example scan, analysed the same way (for the simulator and the tests).
Measurement measureXrdExample(bool cycled = false);

}  // namespace lm
