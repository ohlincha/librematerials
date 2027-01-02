#include "core/example.h"

#include <QFileInfo>
#include <tuple>

namespace lm {
namespace {

struct Says {
    const char *compound;
    Seen seen;
    const char *detail;
};

Measurement made(Technique t, Weight w, const char *file, std::initializer_list<Says> says, const char *reason = "",
                 Redo redo = Redo::None) {
    Measurement m;
    m.technique = t;
    m.weight = w;
    m.file = QString::fromUtf8(file);
    m.weightReason = QString::fromUtf8(reason);
    m.redo = redo;
    m.conditions << Field{QStringLiteral("source"), QStringLiteral("example (simulated)")};
    for (const Says &s : says) m.evidence << Evidence{QString::fromUtf8(s.compound), s.seen, QString::fromUtf8(s.detail)};
    return m;
}

// a Raman measurement as LibreRaman's analysis reports it (ramanlink.h): read from the .wdf's text export
Measurement raman(Measurement m, const char *idig) {
    m.conditions << Field{QStringLiteral("read from"), QFileInfo(m.file).completeBaseName() + QStringLiteral(".txt")}
                 << Field{QStringLiteral("range (cm⁻¹)"), QStringLiteral("100–3200")}
                 << Field{QStringLiteral("I_D/I_G (area)"), QString::fromUtf8(idig)};
    return m;
}

Specimen specimen(const char *name, QStringList prep, QVector<Measurement> ms) {
    Specimen s;
    s.name = QString::fromUtf8(name);
    s.prep = std::move(prep);
    s.measurements = std::move(ms);
    return s;
}

Stage stage(const char *name, const char *treatment, int parent, QVector<Field> params) {
    Stage s;
    s.name = QString::fromUtf8(name);
    s.treatment = QString::fromUtf8(treatment);
    s.parent = parent;
    s.parameters = std::move(params);
    return s;
}

}  // namespace

Material exampleMaterial(const Measurement &madeXrd, const Measurement &cycledXrd, const Measurement &madeTga, const Measurement &madeAir, const Measurement &cycledTga) {
    Material m;
    m.name = QStringLiteral("Example: LFP electrode");
    m.maker = QStringLiteral("example");
    m.simulated = true;   // kept in a saved copy: it opens the same, marked as simulated
    m.chemistry = QStringLiteral("LFP");
    m.composition = QStringLiteral("LiFePO4 80, C 15, PVDF 5");
    Component c;
    c.name = QStringLiteral("cathode");
    auto with = [](Stage *s, Measurement x, const char *file) {
        if (x.technique != Technique::TGA && x.technique != Technique::XRD) return;
        x.file = QString::fromUtf8(file);
        s->specimens[0].measurements << x;
    };

    Stage s0 = stage("as made", "cast on Al foil, dried", -1, {});
    s0.specimens << specimen("electrode", {"on foil", "dried in vacuum"}, {});
    s0.specimens[0].recipe = QStringLiteral("LiFePO4 : carbon : PVDF = 80 : 15 : 5");
    with(&s0, madeXrd, "as made/XRD/electrode.xy");
    Measurement xps = made(Technique::XPS, Weight::Full, "as made/XPS/electrode C1s F1s.csv",
                           {{"PVDF", Seen::Present, "C–F at 290.8 eV (C 1s) and 687.9 eV (F 1s)"},
                            {"LiF", Seen::Absent, "no F 1s near 685 eV"},
                            {"Li2CO3", Seen::Possible, "a C 1s shoulder at 290.0 eV, under C–F"}});
    xps.amountWeight = Weight::Full, xps.amountVerdict = QStringLiteral("Can be reported");   // invented numbers: binder on top
    for (const auto &[el, line, at] : {std::tuple{"C", "C 1s", 45.0}, {"O", "O 1s", 25.0}, {"F", "F 1s", 12.0}, {"Li", "Li 1s", 9.0}, {"P", "P 2p", 5.0}, {"Fe", "Fe 2p", 4.0}})
        xps.amounts << Amount{QString::fromLatin1(el), QString::fromLatin1(line), at, Weight::Full, {}, false};
    s0.specimens[0].measurements
        << xps
        << made(Technique::IR, Weight::NotChecked, "as made/IR/electrode.csv",
                {{"PVDF", Seen::Present, "2 of 2 bands: 1178 cm⁻¹ (CF₂ stretching), 881 cm⁻¹ (C-C, CF₂ (all phases)) [Cai et al., RSC Adv. 7 (2017) 15382]"},
                 {"LiFePO4", Seen::Present, "5 of 6 bands: 1139, 1096, 1057, 973, 637 cm⁻¹ (PO₄) [Ni and Wang, RSC Adv. 5 (2015) 30537]"}})
        << raman(made(Technique::Raman, Weight::NotChecked, "as made/Raman/electrode.wdf",
                      {{"LiFePO4", Seen::Present, "3 of 3 bands: 950 cm⁻¹ (PO₄ ν1), 996 cm⁻¹ (PO₄ ν3), 1068 cm⁻¹ (PO₄ ν3) [Wu et al., Nanotechnology 24 (2013) 424009]"},
                       {"C", Seen::Present, "2 of 2 bands: 1346 cm⁻¹ (D), 1592 cm⁻¹ (G) [Sadezky et al., Carbon 43 (2005) 1731]"}}),
                 "1.12 ± 0.04");
    with(&s0, madeTga, "as made/TGA/electrode N2.txt");
    with(&s0, madeAir, "as made/TGA/electrode air.txt");

    Stage s1 = stage("after 100 cycles", "100 cycles at C/2, discharged", 0, {{"cycles", "100"}, {"rate", "C/2"}, {"voltage", "2.5–3.8 V"}});
    s1.specimens << specimen("electrode", {"on foil", "rinsed with DMC", "dried in Ar"}, {});
    with(&s1, cycledXrd, "after 100 cycles/XRD/electrode.xy");
    s1.specimens[0].measurements
        << made(Technique::XPS, Weight::Full, "after 100 cycles/XPS/electrode C1s F1s.csv",
                {{"PVDF", Seen::Present, "C–F at 290.8 eV (C 1s) and 687.9 eV (F 1s)"},
                 {"LiF", Seen::Present, "F 1s at 685.0 eV"},
                 {"Li2CO3", Seen::Present, "CO₃ at 290.0 eV, Li 1s at 55.2 eV"}})
        << made(Technique::XPS, Weight::NotReportable, "after 100 cycles/XPS/electrode Fe2p.csv",
                {{"Fe2O3", Seen::Possible, "Fe 2p near 711 eV"}},
                "Fe 2p shifted by 4 eV (charging): refit with a charge correction", Redo::Refit)
        << raman(made(Technique::Raman, Weight::NotChecked, "after 100 cycles/Raman/electrode.wdf",
                      {{"LiFePO4", Seen::Present, "2 of 3 bands: 949 cm⁻¹ (PO₄ ν1), 1066 cm⁻¹ (PO₄ ν3) [Wu et al., Nanotechnology 24 (2013) 424009]"},
                       {"C", Seen::Present, "2 of 2 bands: 1350 cm⁻¹ (D), 1594 cm⁻¹ (G) [Sadezky et al., Carbon 43 (2005) 1731]"}}),
                 "1.31 ± 0.05");
    with(&s1, cycledTga, "after 100 cycles/TGA/electrode N2.txt");
    s1.specimens[0].measurements << made(Technique::Cycling, Weight::NotChecked, "after 100 cycles/cycling/coin cell 1.ndax",
                                         {{"LiFePO4", Seen::Present, "plateau at 3.43 V; 151 mAh/g at the start, 142 mAh/g after 100 cycles"}});
    c.stages << s0 << s1;
    m.components << c;
    return m;
}

}  // namespace lm
