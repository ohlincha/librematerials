#include "core/polymers.h"
#include "core/formula.h"

namespace lm {

PolymerLoss polymerLoss(const QString &compound) {
    static const PolymerLoss known[] = {
        {QStringLiteral("PVDF"), 0.75, 0.15, 1, 0.03},
        {QStringLiteral("Na-CMC"), 0.61, 0.08, 0.72, 0.08},   // in air Na₂CO₃ stays: calculated 22-28 %
        {QStringLiteral("SBR"), 0.95, 0.1, 1, 0.03},
        {QStringLiteral("PTFE"), 0.95, 0.1, 1, 0.03},
        {QStringLiteral("PAA"), 0.85, 0.1, 1, 0.03}};
    for (const PolymerLoss &p : known) if (sameCompound(p.name, compound)) return p;
    return {QString(), 0.8, 0.2, 1, 0.03};
}

QString polymerNote(const QString &compound) {
    const PolymerLoss p = polymerLoss(compound);
    if (p.name.isEmpty()) return {};
    QString t = QStringLiteral("Assumed: %1 loses %2 ± %3 % of its mass in N₂ and %4 ± %5 % in air").arg(p.name).arg(100 * p.inert, 0, 'f', 0).arg(100 * p.sInert, 0, 'f', 0).arg(100 * p.air, 0, 'f', 0).arg(100 * p.sAir, 0, 'f', 0);
    if (p.name == QLatin1String("Na-CMC")) t += QStringLiteral("; one carboxymethyl group per sugar unit");
    if (p.name == QLatin1String("SBR")) t += QStringLiteral("; 25 wt% styrene");
    return t + QLatin1Char('.');
}

}  // namespace lm
