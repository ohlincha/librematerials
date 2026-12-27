#include <QMap>
// The XRD link against calculated patterns: LiₓFePO₄, a phase that does not last in air, lines no reference explains.
#include "core/evidence.h"
#include "core/formula.h"
#include "core/phase.h"   // LibreXRD's
#include "link/xrdlink.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QTextStream>
#include <cmath>
#include <cstdio>

using namespace lm;

static QVector<xrd::Phase> references() {   // LibreXRD's standards and the battery materials of this program
    Q_INIT_RESOURCE(lmphases);
    return xrd::builtInPhases() + xrd::phasesIn(QStringLiteral(":/lm-phases"));
}

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) std::printf("FAIL %s\n", what), ++failures;
}
const Evidence *about(const Measurement &m, const QString &compound) {
    for (const Evidence &e : m.evidence) if (sameCompound(e.compound, compound)) return &e;
    return nullptr;
}
struct Tube { const char *name; double a1, a2; };   // Kα1, Kα2 (Å)
const Tube kCu{"Cu", 1.540593, 1.544427}, kCo{"Co", 1.788996, 1.792835}, kMo{"Mo", 0.709317, 0.713607}, kNi{"Ni", 1.657930, 1.661756}, kFe{"Fe", 1.936041, 1.939973};
Measurement scanOf(const QVector<QPair<double, double>> &lines, const QString &path, const Tube &tube = kCu, bool say = true) {   // 2θ, height; the file names no wavelength
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    QTextStream t(&f);
    for (int i = 0; i <= 3500; ++i) {
        const double x = 10 + 0.02 * i;
        double y = 200;
        for (const auto &l : lines) {
            const double hi = 2 * 57.29577951 * std::asin(std::min(1.0, std::sin(l.first / 114.591559) * tube.a2 / tube.a1));
            for (const auto &k : {qMakePair(l.first, 1.0), qMakePair(hi, 0.5)}) y += l.second * k.second * std::exp(-2.7725887 * std::pow((x - k.first) / 0.12, 2));
        }
        y += std::sqrt(y) * std::sin(12.9898 * i * i);   // a fixed ripple of about the counting noise
        t << QString::number(x, 'f', 3) << ' ' << QString::number(y, 'f', 1) << '\n';
    }
    f.close();
    Measurement m;
    QString e;
    check(measureXrd(path, {}, &m, &e), "calculated scan read");
    if (say) std::printf("%s: %s: %s\n", qPrintable(path.section('/', -1)), qPrintable(verdictText(m)), qPrintable(resultLine(m, {"LiFePO4", "FePO4"})));
    return m;
}
QVector<QPair<double, double>> linesOf(const xrd::Phase &p, const Tube &tube = kCu) {
    QVector<QPair<double, double>> l;
    for (const xrd::Reflection &r : xrd::powderPattern(p, tube.a1, 80, 10)) l << qMakePair(r.tth, 60 * r.intensity);
    return l;
}
}  // namespace

// A phase the library does not have, from the user's own CIF: KCl, its pattern calculated here from the formula of the rock salt structure
static bool ownStructure() {
    QTemporaryDir dir;
    QFile cif(dir.filePath("KCl.cif")), xy(dir.filePath("scan.xy"));
    if (!cif.open(QIODevice::WriteOnly) || !xy.open(QIODevice::WriteOnly)) return false;
    cif.write("data_KCl\n_chemical_formula_sum 'Cl K'\n_chemical_name_mineral Sylvite\n_cell_length_a 6.293\n_cell_length_b 6.293\n_cell_length_c 6.293\n_cell_angle_alpha 90\n_cell_angle_beta 90\n_cell_angle_gamma 90\n"
              "_symmetry_space_group_name_H-M 'F m -3 m'\n_symmetry_Int_Tables_number 225\n_cell_formula_units_Z 4\nloop_\n_atom_site_label\n_atom_site_type_symbol\n_atom_site_fract_x\n_atom_site_fract_y\n_atom_site_fract_z\n_atom_site_occupancy\nK1 K 0 0 0 1\nCl1 Cl 0.5 0.5 0.5 1\n"
              "loop_\n_symmetry_equiv_pos_as_xyz\n");
    // the 192 operations of F m -3 m: permutations, signs, centring
    const char *const perm[6] = {"xyz", "yzx", "zxy", "xzy", "zyx", "yxz"}, *const cent[4][3] = {{"", "", ""}, {"", "+1/2", "+1/2"}, {"+1/2", "", "+1/2"}, {"+1/2", "+1/2", ""}};
    for (const char *q : perm) for (int g = 0; g < 8; ++g) for (const auto &t : cent) {
        QByteArray l;
        for (int k = 0; k < 3; ++k) l += (k ? "," : "") + QByteArray(g >> k & 1 ? "-" : "") + q[k] + t[k];
        cif.write("'" + l + "'\n");
    }
    cif.close();
    QMap<int, int> mult;   // h² + k² + l² of the even reflections (K+ and Cl- have the same electrons: the odd ones vanish nearly)
    for (int h = -8; h <= 8; h += 2) for (int k = -8; k <= 8; k += 2) for (int l = -8; l <= 8; l += 2) ++mult[h * h + k * k + l * l];
    for (double t = 10; t <= 90.001; t += 0.02) {
        double y = 200 + 5 * std::sin(t * 977);
        for (auto it = mult.cbegin(); it != mult.cend(); ++it) for (const auto &[lam, part] : {std::pair(1.540598, 1.0), std::pair(1.544426, 0.5)}) {
            const double sn = lam * std::sqrt(it.key()) / 2 / 6.293;
            if (it.key() == 0 || sn > 0.75) continue;
            const double th = std::asin(sn), f = 18 * std::exp(-7 * sn * sn / lam / lam), lp = (1 + std::pow(std::cos(2 * th), 2)) / (sn * sn * std::cos(th));
            y += part * 0.045 * it.value() * f * f * lp * std::exp(-0.5 * std::pow((t - 2 * th * 57.29578) / 0.045, 2));
        }
        xy.write(QByteArray::number(t, 'f', 3) + ' ' + QByteArray::number(y, 'f', 1) + '\n');
    }
    xy.close();
    Measurement without, with;
    QString err;
    if (!measureXrd(xy.fileName(), {}, &without, &err) || !measureXrd(xy.fileName(), {cif.fileName()}, &with, &err)) return std::printf("not read: %s\n", qPrintable(err)), false;
    auto there = [](const Measurement &m) { for (const Evidence &e : m.evidence) if (sameCompound(e.compound, QStringLiteral("KCl")) && e.seen == Seen::Present) return true; return false; };
    for (const Evidence &e : with.evidence) if (e.seen == Seen::Present) std::printf("own structure: %s %s\n", qPrintable(e.compound), qPrintable(e.detail));
    return !there(without) && there(with);
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    check(ownStructure(), "a phase from the user's own CIF");
    QTemporaryDir d;
    xrd::Phase mix, lfp, lic6;
    for (const xrd::Phase &p : references()) {
        if (!p.ends.isEmpty()) mix = p;
        else if (p.name.startsWith(QStringLiteral("LiC₆"))) lic6 = p;
        else if (p.name.startsWith(QStringLiteral("LiFePO₄"))) lfp = p;
    }
    check(!mix.ends.isEmpty() && !lfp.name.isEmpty() && lic6.airSensitive, "LibreXRD's references: LixFePO4, LiFePO4, LiC6");

    Measurement m = scanOf(linesOf(mix), d.filePath("between.xy"));
    const Evidence *e = about(m, "LixFePO4");
    check(e && e->seen == Seen::Present && e->detail.contains("per formula unit"), "LixFePO4 found, with its Li content");
    for (const char *end : {"LiFePO4", "FePO4"}) check(about(m, end) && about(m, end)->seen == Seen::Possible && conclude(end, {&m}).answer == Answer::Open, "LixFePO4 found: its end members are neither found nor ruled out");

    m = scanOf(linesOf(lfp), d.filePath("lfp.xy"));
    check(about(m, "LiFePO4") && about(m, "LiFePO4")->seen == Seen::Present, "LiFePO4 found");
    check(!about(m, "LixFePO4") || about(m, "LixFePO4")->seen != Seen::Present, "LiFePO4 with its own cell: not LixFePO4");
    check(about(m, "FePO4") && about(m, "FePO4")->seen == Seen::Absent, "LiFePO4 with its own cell: no FePO4");
    check(!about(m, "Cu2O") || about(m, "Cu2O")->seen == Seen::Absent, "LiFePO4 alone: Cu2O is not offered for its lines when a strong one is missing");

    // the file names no wavelength and LibreXRD assumes Cu Kα: right for Cu, and only then
    check(m.weight == Weight::Full && m.verdict == "Usable" && m.todo.isEmpty() && m.weightReason.contains("lines of LiFePO₄ and its cell"), "LiFePO4 with Cu Kα: its lines and cell support the assumed wavelength");
    check(conclude("LiFePO4", {&m}).answer == Answer::Present && conclude("FePO4", {&m}).answer == Answer::RuledOut, "so LiFePO4 is present and FePO4 not found");
    std::printf("  %s\n", qPrintable(m.weightReason));
    for (const Tube &t : {kCo, kMo, kNi, kFe}) {
        const Measurement w = scanOf(linesOf(lfp, t), d.filePath(QStringLiteral("lfp-%1.xy").arg(t.name)), t);
        check(w.weight != Weight::Full && conclude("LiFePO4", {&w}).answer != Answer::Present, "LiFePO4 with another tube: the assumed Cu Kα does not pass");
    }
    xrd::Phase al, big;
    int tried = 0;
    for (const xrd::Phase &p : references()) {   // every reference that could support a wavelength, measured with Co or Mo: never good
        if (p.formula == "Al") al = p;
        if (p.system == "cubic" || p.system == "hexagonal" || p.system == "rhombohedral" || p.system == "trigonal" || p.system == "tetragonal") continue;
        for (const Tube &t : {kCo, kMo}) {
            const Measurement w = scanOf(linesOf(p, t), d.filePath("other.xy"), t, false);
            if (w.weight == Weight::Full) std::printf("FAIL %s with %s Kα passes as Cu Kα: %s\n", qPrintable(p.name), t.name, qPrintable(w.weightReason)), ++failures;
            ++tried;
        }
    }
    std::printf("%d scans with Co or Mo\n", tried);
    check(tried >= 20 && !al.name.isEmpty(), "references tried");
    m = scanOf(linesOf(al), d.filePath("al.xy"));
    check(about(m, "Al") && m.weight == Weight::WithCare, "Al: a cubic pattern fits at any wavelength with another cell");
    big = al, big.a *= kCo.a1 / kCu.a1, big.b = big.c = big.a;
    m = scanOf(linesOf(big, kCo), d.filePath("not-al.xy"), kCo);
    check(about(m, "Al") && about(m, "Al")->seen == Seen::Present && m.weight == Weight::WithCare && conclude("Al", {&m}).answer == Answer::Open, "a larger cubic cell with Co looks like Al: not settled");
    // the wavelength was not the only fault: lines nothing explains stay a fault
    auto more = linesOf(lfp);
    for (double x : {12.4, 14.9, 21.7, 27.4, 31.2, 45.1, 48.3, 57.7, 63.9, 69.8}) more << qMakePair(x, 6000.0);
    m = scanOf(more, d.filePath("lfp-and-more.xy"));
    check(m.weight == Weight::WithCare && !m.weightReason.contains("wavelength"), "LiFePO4 and unknown lines: needs care, and not for the wavelength");

    auto one = linesOf(lfp);
    one << qMakePair(12.4, 1500.0);
    m = scanOf(one, d.filePath("lfp-and-one.xy"));
    check(m.weight == Weight::WithCare && about(m, "LiFePO4") && about(m, "LiFePO4")->clear && conclude("LiFePO4", {&m}).answer == Answer::Present, "one peak of something else: LiFePO4 is clear all the same");
    check(!conclude("FePO4", {&m}).certain, "and what was not found is not certain");
    one = linesOf(lfp);   // a foil at its own height: only its lines are off
    for (const auto &l : linesOf(al)) one << qMakePair(l.first - 0.15, l.second);
    m = scanOf(one, d.filePath("lfp-and-foil.xy"));
    std::printf("  foil: %s\n", qPrintable(m.weightReason));
    check(about(m, "LiFePO4") && conclude("LiFePO4", {&m}).answer == Answer::Present, "an offset of the foil alone: LiFePO4 is present");
    check(m.weight == Weight::WithCare && about(m, "Al") && !about(m, "Al")->clear, "the foil itself keeps its care");
    one = linesOf(lfp);
    for (auto &l : one) l.first -= 0.15;
    m = scanOf(one, d.filePath("lfp-off.xy"));
    check(!about(m, "LiFePO4") || !about(m, "LiFePO4")->clear, "LiFePO4 itself offset: its care stays");
    one = linesOf(lfp, kCo);
    one << qMakePair(14.4, 1500.0);
    m = scanOf(one, d.filePath("lfp-and-one-co.xy"), kCo);
    check(conclude("LiFePO4", {&m}).answer != Answer::Present, "the same with Co");
    one = linesOf(al);
    one << qMakePair(12.4, 1500.0);
    m = scanOf(one, d.filePath("al-and-one.xy"));
    check(conclude("Al", {&m}).answer == Answer::Open, "Al without a wavelength: not settled");

    m = scanOf(linesOf(lic6), d.filePath("lic6.xy"));
    e = about(m, "LiC6");
    check(!e || e->seen == Seen::Possible, "a phase that does not last in air is never settled by XRD alone");
    check(!e || e->detail.contains("air"), "and the reason is given");

    m = scanOf({{13.3, 5000}, {19.9, 3500}, {27.1, 4500}, {36.9, 3000}, {41.3, 2500}, {53.2, 2000}, {61.7, 1500}}, d.filePath("unknown.xy"));
    check(m.verdict == "Phases not identified" && m.weight == Weight::WithCare && !m.weightReason.isEmpty() && !m.todo.isEmpty(), "unknown lines: phases not identified, with reason and remedy");
    check(resultLine(m).startsWith("Phases not identified"), "unknown lines: the table says so");
    {
        const Conclusion c = conclude("LiFePO4", {&m});
        check(c.answer == Answer::RuledOut && !c.certain && c.why.contains("the scan needs care: phases not identified"), "unknown lines: LiFePO4 not found, and that is not certain");
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
