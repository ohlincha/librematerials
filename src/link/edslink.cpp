#include "link/edslink.h"
#include "core/amounts.h"

#include "core/aztec.h"

#include <QFile>
#include <QMap>
#include <cmath>

namespace lm {
namespace {

QString pct(double v) { return v <= 0 ? QStringLiteral("0") : QString::number(v, 'f', v < 9.95 ? 1 : 0); }

}  // namespace

Measurement summariseEds(const QString &path, const QString &sample, const QVector<const eds::Spectrum *> &all) {
    Measurement m;
    m.file = path;
    m.technique = Technique::EDS;
    m.part = sample;
    QVector<const eds::Spectrum *> v;   // the quick previews AZtec takes with each image are left out when there are others
    for (const auto *s : all) if (s->name != QLatin1String("Preview spectrum")) v << s;
    if (v.isEmpty()) v = all;
    struct Range { double lo = INFINITY, hi = -INFINITY, sum = 0; int n = 0; };
    QMap<QString, Range> w;
    QStringList labelled;
    int quantified = 0;
    for (const auto *s : v) {
        for (const QString &e : s->elements()) if (!labelled.contains(e)) labelled << e;
        quantified += !s->quant.isEmpty();
        for (const auto &q : s->quant) {
            Range &r = w[q.element];
            r.lo = std::min(r.lo, q.weight), r.hi = std::max(r.hi, q.weight), r.sum += q.weight, ++r.n;
        }
    }
    QStringList order = w.keys(), text;
    std::sort(order.begin(), order.end(), [&](const QString &a, const QString &b) { return w[a].sum > w[b].sum; });
    for (const QString &e : order) {
        const Range &r = w[e];
        if (r.hi < 0.05) continue;   // quantified and found to be zero
        const double lo = r.lo;
        const QString some = r.n < quantified ? QStringLiteral(" (%1 of %2)").arg(r.n).arg(quantified) : QString();   // reported in some spectra only
        text << (pct(lo) == pct(r.hi) ? QStringLiteral("%1 %2").arg(e, pct(r.hi)) : QStringLiteral("%1 %2–%3").arg(e, pct(lo), pct(r.hi)));
        text.last() += some;
    }
    double moles = 0;   // at.% among the elements counted, from the mean weight % of all spectra; without a mass here: none
    for (auto it = w.cbegin(); it != w.cend(); ++it) moles += it->sum / quantified / massOfAtoms({{it.key(), 1.0}});
    QStringList partly;   // quantified in some spectra only: the mean would take "not quantified" as zero
    for (auto it = w.cbegin(); it != w.cend(); ++it) if (it->n < quantified) partly << it.key();
    if (!partly.isEmpty()) {
        m.amountWeight = Weight::NotReportable, m.amountVerdict = QStringLiteral("Not reportable");
        m.amountReason = QStringLiteral("The spectra were quantified with different elements (%1 not in all of them), so their percentages cannot be averaged.").arg(partly.join(QStringLiteral(", ")));
        m.amountTodo = QStringLiteral("Quantify every spectrum with the same elements, or open the spectra one by one.");
    } else if (moles > 0) {
        m.amountWeight = Weight::WithCare, m.amountVerdict = QStringLiteral("Not checked");
        // several spectra: the standard uncertainty of the mean, s/sqrt(n) (GUM, JCGM 100:2008, 4.2.3), of each spectrum's own
        // at.% (its normalisation varies too, so a binary's two at.% get the same uncertainty)
        QMap<QString, QVector<double>> atOf;
        for (const auto *s : v) {
            if (s->quant.isEmpty()) continue;
            double sm = 0;
            for (const auto &q : s->quant) sm += q.weight / massOfAtoms({{q.element, 1.0}});
            if (sm > 0) for (const auto &q : s->quant) atOf[q.element] << 100 * q.weight / massOfAtoms({{q.element, 1.0}}) / sm;
        }
        for (auto it = w.cbegin(); it != w.cend(); ++it) {
            const double at = 100 * it->sum / quantified / massOfAtoms({{it.key(), 1.0}}) / moles;
            const QVector<double> &x = atOf[it.key()];
            double u = NAN;
            if (x.size() > 1) {
                double mean = 0, ss = 0;
                for (double a : x) mean += a;
                mean /= x.size();
                for (double a : x) ss += (a - mean) * (a - mean);
                u = std::sqrt(ss / (x.size() - 1) / x.size());
            }
            m.amounts << Amount{it.key(), {}, at, Weight::Full, {}, false, u};
        }
    }
    const QString where = (sample.isEmpty() ? QString() : sample + QStringLiteral(": "))
                          + (v.size() > 1 ? QStringLiteral("%1 spectra, ").arg(v.size()) : QString());
    if (!text.isEmpty()) {
        m.summary = where + text.mid(0, 6).join(QStringLiteral(", ")) + (text.size() > 6 ? QStringLiteral(" …") : QString()) + QStringLiteral(" wt%");
        QStringList left;
        for (const QString &e : labelled) if (!w.contains(e)) left << e;
        bool hundred = true;
        for (const auto *s : v) {
            double t = 0;
            for (const auto &q : s->quant) t += q.weight;
            hundred &= s->quant.isEmpty() || std::abs(t - 100) < 0.5;
        }
        QString why = hundred ? QStringLiteral("The percentages count only these elements and are scaled to 100") : QStringLiteral("The percentages count only these elements");
        if (!left.isEmpty()) why += QStringLiteral("; %1 seen but not counted").arg(left.join(QStringLiteral(", ")));
        m.weightReason = why + QStringLiteral(". Standard EDS does not detect H, Li or Be.");
    } else {
        m.summary = where + (labelled.isEmpty() ? QStringLiteral("No elements labelled") : QStringLiteral("Elements labelled: ") + labelled.join(QStringLiteral(", ")));
        m.weightReason = QStringLiteral("No percentages in this file. Standard EDS does not detect H, Li or Be.");
    }
    if (text.join(QString()).contains(QLatin1String(" of "))) m.weightReason += QStringLiteral(" (m of %1): reported in m of the %1 spectra; the sample is uneven there, or, for a single one, a line was misidentified.").arg(quantified);
    if (text.size() > 6) m.conditions << Field{QStringLiteral("all elements (wt%)"), text.join(QStringLiteral(", "))};
    if (v.size() == 1) {
        if (v[0]->live > 0) m.conditions << Field{QStringLiteral("live time"), QStringLiteral("%1 s").arg(v[0]->live, 0, 'f', 0)};
        if (v[0]->beamKv > 0) m.conditions << Field{QStringLiteral("beam"), QStringLiteral("%1 kV").arg(v[0]->beamKv, 0, 'g', 3)};
        if (v[0]->date.isValid()) m.date = v[0]->date.toString(Qt::ISODate);
    }
    return m;
}

bool isEmsaFile(const QString &path) { return eds::looksLikeEmsa(path); }

QVector<Measurement> measureEds(const QString &path, QString *error) {
    QVector<Measurement> out;
    {   // EMSA saved as UTF-16 (Windows "Unicode"): the EDS reader takes plain text; say so instead of trying AZtec
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray h = f.read(1200);   // (UTF-16: two bytes a character)
            const bool u16 = h.startsWith("\xFF\xFE") || h.startsWith("\xFE\xFF") || (h.size() >= 4 && ((h[1] == 0 && h[3] == 0 && h[0] != 0) || (h[0] == 0 && h[2] == 0 && h[1] != 0)));
            if (u16 && QByteArray(h).replace('\0', QByteArray()).toUpper().contains("#FORMAT")) {
                if (error) *error = QStringLiteral("EMSA file saved as UTF-16: save it again as plain text (UTF-8 or ANSI) to read it");
                return out;
            }
        }
    }
    if (eds::looksLikeEmsa(path)) {
        eds::Spectrum s;
        if (eds::readEmsa(path, &s, error)) out << summariseEds(path, {}, {&s});
        return out;
    }
    QVector<eds::Spectrum> v;
    if (!eds::readAztec(path, &v, nullptr, error)) return out;
    QStringList samples;
    auto sampleOf = [](const eds::Spectrum &s) { return s.path.value(1); };   // project, sample, site, ...
    for (const auto &s : v) if (!samples.contains(sampleOf(s))) samples << sampleOf(s);
    for (const QString &name : samples) {
        QVector<const eds::Spectrum *> in;
        for (const auto &s : v) if (sampleOf(s) == name) in << &s;
        out << summariseEds(path, name, in);
    }
    return out;
}

}  // namespace lm
