#include "link/edslink.h"
#include "core/amounts.h"

#include "core/aztec.h"

#include <QMap>
#include <cmath>

namespace lm {
namespace {

QString pct(double v) { return v <= 0 ? QStringLiteral("0") : QString::number(v, 'f', v < 9.95 ? 1 : 0); }

Measurement summarise(const QString &path, const QString &sample, const QVector<const eds::Spectrum *> &all) {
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
    if (moles > 0) {
        m.amountWeight = Weight::WithCare, m.amountVerdict = QStringLiteral("Not checked");
        for (auto it = w.cbegin(); it != w.cend(); ++it) {
            const double at = 100 * it->sum / quantified / massOfAtoms({{it.key(), 1.0}}) / moles;
            // several spectra: half their range is what one place differs from another
            m.amounts << Amount{it.key(), {}, at, Weight::Full, {}, false, it->n > 1 && it->sum > 0 ? at * (it->hi - it->lo) / 2 / (it->sum / it->n) / std::sqrt(it->n) : NAN};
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

}  // namespace

bool isEmsaFile(const QString &path) { return eds::looksLikeEmsa(path); }

QVector<Measurement> measureEds(const QString &path, QString *error) {
    QVector<Measurement> out;
    if (eds::looksLikeEmsa(path)) {
        eds::Spectrum s;
        if (eds::readEmsa(path, &s, error)) out << summarise(path, {}, {&s});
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
        out << summarise(path, name, in);
    }
    return out;
}

}  // namespace lm
