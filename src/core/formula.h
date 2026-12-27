#pragma once
// Compound keys: the programs name compounds differently (LibreXRD in Hill order, "FeLiO4P"; presets as
// chemists write them, "LiFePO4"). canonicalFormula() brings both to one key (Hill order: C, H, then the other
// elements alphabetically; without C all alphabetically). Common names map to formulas (PVDF, graphite).
// A name that is not a formula stays as it is (lower case), so it still matches itself.
#include <QString>
#include <QStringList>

namespace lm {

QString canonicalFormula(const QString &nameOrFormula);
inline bool sameCompound(const QString &a, const QString &b) { return canonicalFormula(a) == canonicalFormula(b); }
QString prettyFormula(const QString &formula);   // as chemists write it: LiFePO₄ (also from FeLiO4P), PVDF, carbon
QString plainFormula(const QString &shown);      // back: subscript digits as digits, charges (³⁺) dropped
QStringList elementsOf(const QString &nameOrFormula);   // the elements of a compound; empty for a name that is no formula
bool isFormula(const QString &nameOrFormula);    // a formula or a known common name (PVDF, graphite)

}  // namespace lm
