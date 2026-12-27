#pragma once
// LibreIR's file readers and peak picking as LibreMaterials evidence. Only this library sees LibreIR's headers.
#include "core/samplemodel.h"

namespace lm {

// Reads one IR spectrum (JCAMP-DX, CSV/DPT, the spectrometer's own files), picks its bands with LibreIR's peak
// picking and matches them against bands.h. No checker for IR files yet: weight Not checked (shown, never decides).
bool measureIr(const QString &path, Measurement *out, QString *error);

}  // namespace lm
