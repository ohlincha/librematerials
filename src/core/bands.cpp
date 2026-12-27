#include "core/bands.h"

#include <cmath>

namespace lm {

const QVector<BandSet> &bandLibrary() {
    // Sources (checked 2026-12-21):
    //  [Cai] X. Cai, T. Lei, D. Sun, L. Lin, A critical analysis of the α, β and γ phases in poly(vinylidene
    //        fluoride) using FTIR, RSC Adv. 7 (2017) 15382, doi:10.1039/C7RA01267E: bands at 1171-1182 and
    //        876-885 cm⁻¹ in all three phases (so PVDF whatever its phase).
    //  [Ni]  J. Ni, Y. Wang, Temperature-driven structural evolution of carbon modified LiFePO4 in air, RSC Adv. 5
    //        (2015) 30537, doi:10.1039/C5RA04744G: PO₄ stretching 1139, 1095, 1056, 973; bending 637, 578, 551,
    //        502, 471 cm⁻¹.
    // Raman:
    //  [Wu]  J. Wu, G. K. P. Dathar, C. Sun, M. G. Theivanayagam, D. Applestone, A. G. Dylla, A. Manthiram,
    //        G. Henkelman, J. B. Goodenough, K. J. Stevenson, In situ Raman spectroscopy of LiFePO4: size and
    //        morphology dependence during charge and self-discharge, Nanotechnology 24 (2013) 424009,
    //        doi:10.1088/0957-4484/24/42/424009 (514.5 nm): LiFePO₄ PO₄ ν1 949, ν3 995 and 1067 cm⁻¹; FePO₄
    //        stretching 908, 959, 1068, 1126 cm⁻¹ (1068 left out: it cannot be told from LiFePO₄'s 1067). The
    //        two phosphates' ν1 bands are 10 cm⁻¹ apart, hence the 5 cm⁻¹ tolerance.
    //  [Sadezky] A. Sadezky, H. Muckenhuber, H. Grothe, R. Niessner, U. Pöschl, Raman microspectroscopy of soot
    //        and related carbonaceous materials: spectral analysis and structural information, Carbon 43 (2005)
    //        1731, doi:10.1016/j.carbon.2005.02.018: D1 ~1350 and G ~1580 cm⁻¹. Disordered carbons put G up to
    //        ~1600 and D between ~1335 and ~1370 (and D shifts with the laser), hence 30 cm⁻¹. D and G do not
    //        tell graphite from conductive carbon, so the key is carbon (C).
    //  [Gryshkov] O. Gryshkov et al., PVDF and P(VDF-TrFE) electrospun scaffolds for nerve graft engineering,
    //        Int. J. Mol. Sci. 22 (2021) 11373, doi:10.3390/ijms222111373, Table 1: bands in both the α-rich
    //        pellet and the β-rich fibre mat: 878/881, 1404, 1431/1432, 2971-2980 cm⁻¹ (so PVDF whatever its
    //        phase).
    static const QVector<BandSet> lib{
        {"PVDF", Technique::IR, {{1177, "CF₂ stretching"}, {880, "C-C, CF₂ (all phases)"}}, 8, "Cai et al., RSC Adv. 7 (2017) 15382"},
        {"LiFePO4", Technique::IR,
         {{1139, "PO₄ stretching"}, {1095, "PO₄ stretching"}, {1056, "PO₄ stretching"}, {973, "PO₄ stretching"},
          {637, "PO₄ bending"}, {551, "PO₄ bending"}},
         8, "Ni and Wang, RSC Adv. 5 (2015) 30537"},
        {"LiFePO4", Technique::Raman,
         {{949, "PO₄ ν1"}, {995, "PO₄ ν3"}, {1067, "PO₄ ν3"}}, 5, "Wu et al., Nanotechnology 24 (2013) 424009"},
        {"FePO4", Technique::Raman,
         {{908, "PO₄ stretching"}, {959, "PO₄ ν1"}, {1126, "PO₄ stretching"}}, 5, "Wu et al., Nanotechnology 24 (2013) 424009"},
        {"C", Technique::Raman, {{1350, "D"}, {1580, "G"}}, 30, "Sadezky et al., Carbon 43 (2005) 1731"},
        {"PVDF", Technique::Raman,
         {{880, "C-C, CF₂ stretching"}, {1404, "CH₂ wagging"}, {1431, "CH₂ scissoring"}, {2975, "CH₂ stretching"}},
         8, "Gryshkov et al., Int. J. Mol. Sci. 22 (2021) 11373"},
    };
    return lib;
}

QVector<Evidence> bandEvidence(Technique t, const QVector<double> &peaks, double lo, double hi) {
    QVector<Evidence> ev;
    for (const BandSet &b : bandLibrary()) {
        if (b.technique != t) continue;
        QStringList hit;
        int inRange = 0;
        for (const Band &band : b.bands) {
            if (band.cm < lo || band.cm > hi) continue;
            ++inRange;
            for (double p : peaks)
                if (std::abs(p - band.cm) <= b.tolerance) {
                    hit << QStringLiteral("%1 cm⁻¹ (%2)").arg(p, 0, 'f', 0).arg(QString::fromUtf8(band.what));
                    break;
                }
        }
        if (hit.isEmpty()) continue;   // not seen: says nothing (see the header)
        ev << Evidence{QString::fromUtf8(b.compound), hit.size() >= 2 ? Seen::Present : Seen::Possible,
                       QStringLiteral("%1 of %2 bands: %3 [%4]").arg(hit.size()).arg(inRange).arg(hit.join(QStringLiteral(", ")),
                                                                                    QString::fromUtf8(b.source))};
    }
    return ev;
}

}  // namespace lm
