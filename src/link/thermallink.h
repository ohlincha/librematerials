#pragma once
// LibreThermal's readers, TGA step analysis and checks as LibreMaterials evidence. Only this library sees
// LibreThermal's headers.
#include "core/samplemodel.h"

namespace lm {

// Reads one TGA run: LibreThermal's own run file (.thermal.json, with its settings) or a text/CSV export. The steps
// on the main heating segment (tangent onset, DTG peak, mass loss), the residue, the largest mass gain and the
// atmosphere go into the conditions; the steps are interpreted by tgarules.h. Weight from LibreThermal's checks:
// a Stop finding makes it Not reportable and it then claims nothing; warnings make it "Usable, with care".
bool measureTga(const QString &path, Measurement *out, QString *error, const QString &gas = {});   // gas: "air" or "inert", set by the user; empty: what the file says

// For the example sample (synthetic, not measured), analysed exactly as a file would be: an LFP electrode as made in
// inert gas and in air (to 900 °C: water, LiFePO₄ oxidation gain, carbon burn-off), and after cycling in inert gas.
Measurement measureTgaExampleInert();
Measurement measureTgaExampleAir();
Measurement measureTgaExampleCycled();

}  // namespace lm
