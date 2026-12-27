#pragma once
// Polymers a user can enter as compounds (formulas: core/formula.cpp): what each loses in a TGA run to 650 °C, as a share of
// its mass. All values are assumed typical ones, not measured here (docs/combined.md).
#include <QString>

namespace lm {

struct PolymerLoss { QString name; double inert, sInert, air, sAir; };   // shares lost, 1 σ
PolymerLoss polymerLoss(const QString &compound);   // name empty: another polymer, wide values
QString polymerNote(const QString &compound);       // "Assumed: ..." for the evidence; empty: not one of these

}  // namespace lm
