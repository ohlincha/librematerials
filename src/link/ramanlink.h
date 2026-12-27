#pragma once
// LibreRaman's file readers, baseline and peak picking as LibreMaterials evidence. Only this library sees
// LibreRaman's headers; its instrument code is not linked.
#include "core/samplemodel.h"

namespace lm {

// Reads one Raman spectrum (CSV/TXT, SPC, JCAMP-DX, two-column text). A .wdf file is read through its text export
// (a sidecar with the same name, .txt). The baseline is removed (ALS), bands are picked at S/N 5 by LibreRaman's
// code and matched against bands.h; when D and G are found, LibreRaman's carbon fit gives I_D/I_G. No checker for
// Raman files yet: weight Not checked (shown, never decides).
bool measureRaman(const QString &path, const QStringList &sidecars, Measurement *out, QString *error);

}  // namespace lm
