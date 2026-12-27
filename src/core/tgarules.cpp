#include "core/tgarules.h"

#include <algorithm>

namespace lm {

const QVector<TgaRule> &tgaRules() {
    // Sources (checked 2026-12-21; DOIs resolved at Crossref):
    //  [Ni]  J. Ni, Y. Wang, Temperature-driven structural evolution of carbon modified LiFePO4 in air, RSC Adv. 5
    //        (2015) 30537-30541, doi:10.1039/C5RA04744G: TGA in air, 10 K/min: 0.4 wt% lost below 150 °C is
    //        adsorbed water; the mass is constant from 150 to 250 °C; full oxidation
    //        6 LiFePO4 + 3/2 O2 → 2 Li3Fe2(PO4)3 + Fe2O3 gains 5.1 wt%.
    //  [Delaporte] N. Delaporte, M. L. Trudeau, D. Bélanger, K. Zaghib, Protection of LiFePO4 against moisture,
    //        Materials 13 (2020) 942, doi:10.3390/ma13040942: TGA in air, 10 K/min: LFP/C gains 2.5 % at
    //        300-400 °C (oxidation to Li3Fe2(PO4)3 and Fe2O3), loses ~0.6 % at 430-600 °C; TGA-MS: the carbon
    //        coating burns at 350-600 °C in air (CO2).
    //  [Tawalbeh] T. Tawalbeh, Y. Sun, H. Wang, Y. Jing, H. Liu, Y. Wang, J. Hazard. Mater. 517 (2026) 143403,
    //        doi:10.1016/j.jhazmat.2026.143403: TGA-MS in O2 and N2, 5 K/min: PVDF degradation begins around
    //        380 °C, significant mass loss 380-600 °C; LiFePO4 with PVDF in O2 gains mass at 400-600 °C (Fe²⁺ → Fe³⁺).
    // Ranges are for 5-10 K/min; faster heating moves steps up.
    static const QVector<TgaRule> rules{
        {"H2O", false, false, 0, 150, "adsorbed water", "Ni and Wang, RSC Adv. 5 (2015) 30537"},
        {"PVDF", false, false, 380, 600, "PVDF decomposition", "Tawalbeh et al., J. Hazard. Mater. 517 (2026) 143403"},
        {"C", false, true, 350, 600, "carbon burn-off", "Delaporte et al., Materials 13 (2020) 942"},
        {"LiFePO4", true, true, 300, 600, "oxidation of LiFePO₄ to Li₃Fe₂(PO₄)₃ + Fe₂O₃",
         "Delaporte et al., Materials 13 (2020) 942; Tawalbeh et al., J. Hazard. Mater. 517 (2026) 143403"},
    };
    return rules;
}

double lfpOxidationGainPct() {
    // IUPAC standard atomic weights (abridged): Li 6.94, Fe 55.845, P 30.974, O 15.999
    const double lfp = 6.94 + 55.845 + 30.974 + 4 * 15.999;
    return 100 * (15.999 / 2) / lfp;   // ≈ 5.07 %
}

QString tgaAtmosphereName(TgaAtmosphere a) {
    switch (a) {
    case TgaAtmosphere::Inert: return QStringLiteral("inert");
    case TgaAtmosphere::Air: return QStringLiteral("air");
    case TgaAtmosphere::Unknown: break;
    }
    return kNotStated;
}

QVector<Evidence> tgaEvidence(const TgaData &d) {
    QVector<Evidence> ev;
    const bool air = d.atmosphere == TgaAtmosphere::Air;
    for (const TgaRule &r : tgaRules()) {
        if (r.airOnly && !air) continue;   // no oxygen (or not stated): this reaction says nothing
        QString detail;
        if (r.gain) {
            if (!(d.gainPct >= kMinGainPct) || !(d.gainMidT >= r.lo && d.gainMidT <= r.hi)) continue;
            const double full = lfpOxidationGainPct();
            detail = QStringLiteral("mass gain %1 % at %2–%3 °C in air, in the range of %4 (%5–%6 °C); full oxidation "
                                    "gains %7 % of the LiFePO₄ mass, so at least %8 % of the specimen if the gain is "
                                    "all LiFePO₄ (burning carbon or binder at the same time lowers it)")
                         .arg(d.gainPct, 0, 'f', 1).arg(d.gainFromT, 0, 'f', 0).arg(d.gainToT, 0, 'f', 0)
                         .arg(QString::fromUtf8(r.what)).arg(r.lo, 0, 'f', 0).arg(r.hi, 0, 'f', 0)
                         .arg(full, 0, 'f', 2).arg(std::min(100.0, 100 * d.gainPct / full), 0, 'f', 0);
        } else {
            QStringList hit;
            for (const TgaStepData &s : d.steps)
                if (s.peak >= r.lo && s.peak <= r.hi)
                    hit << QStringLiteral("−%1 % with its DTG peak at %2 °C").arg(s.lossPct, 0, 'f', 1).arg(s.peak, 0, 'f', 0);
            if (hit.isEmpty()) continue;   // no step: says nothing (see the header)
            detail = QStringLiteral("%1, in the range of %2 (%3)")
                         .arg(hit.join(QStringLiteral("; ")), QString::fromUtf8(r.what),
                              r.lo > 0 ? QStringLiteral("%1–%2 °C").arg(r.lo, 0, 'f', 0).arg(r.hi, 0, 'f', 0)
                                       : QStringLiteral("below %1 °C").arg(r.hi, 0, 'f', 0));
            if (QLatin1String(r.compound) == QLatin1String("PVDF"))
                detail += air ? QStringLiteral("; in air carbon burns in the same range")
                              : d.atmosphere == TgaAtmosphere::Inert ? QStringLiteral("; inert gas: not carbon burning")
                                                                     : QStringLiteral("; atmosphere not stated");
        }
        ev << Evidence{QString::fromUtf8(r.compound), Seen::Possible,
                       QStringLiteral("%1 [%2]").arg(detail, QString::fromUtf8(r.source))};
    }
    return ev;
}

}  // namespace lm
