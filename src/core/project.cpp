#include "core/project.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

namespace lm {
namespace {

const QStringList kTechniques{"XRD", "XPS", "EDS", "Raman", "IR", "TGA", "Echem", "Cycling", "NMR", "SEM", "Other"};
const QStringList kWeights{"full", "with care", "not reportable", "not checked"};
const QStringList kRedo{"none", "refit", "remeasure"};
const QStringList kSeen{"present", "possible", "hidden", "absent"};
const QStringList kTypes{"cell", "reference sheet", "other"};

template <typename E> QString key(const QStringList &names, E e) { return names.value(int(e), names.last()); }
template <typename E> E fromKey(const QStringList &names, const QString &s, E fallback) {
    const int i = names.indexOf(s);
    return i < 0 ? fallback : E(i);
}

QJsonArray fields(const QVector<Field> &fs) {
    QJsonArray a;
    for (const Field &f : fs) a << QJsonObject{{"name", f.name}, {"value", f.value}};
    return a;
}
QVector<Field> fields(const QJsonArray &a) {
    QVector<Field> fs;
    for (const auto &v : a) fs << Field{v.toObject()["name"].toString(), v.toObject()["value"].toString(kNotStated)};
    return fs;
}
QJsonArray strings(const QStringList &l) { return QJsonArray::fromStringList(l); }
QStringList strings(const QJsonArray &a) {
    QStringList l;
    for (const auto &v : a) l << v.toString();
    return l;
}

}  // namespace

QJsonObject toJson(const Material &m, const QString &projectDir) {
    const QDir dir(projectDir);
    QJsonArray comps;
    for (const Component &c : m.components) {
        QJsonArray stages;
        for (const Stage &s : c.stages) {
            QJsonArray specs;
            for (const Specimen &sp : s.specimens) {
                QJsonArray meas;
                for (const Measurement &x : sp.measurements) {
                    QJsonArray ev;
                    for (const Evidence &e : x.evidence)
                        ev << QJsonObject{{"compound", e.compound}, {"seen", key(kSeen, e.seen)}, {"detail", e.detail}, {"clear", e.clear}};
                    QJsonObject o{{"technique", key(kTechniques, x.technique)}, {"weight", key(kWeights, x.weight)},
                                  {"conditions", fields(x.conditions)}, {"evidence", ev}};
                    if (!x.file.isEmpty())
                        o["file"] = projectDir.isEmpty() || QFileInfo(x.file).isRelative() ? x.file : dir.relativeFilePath(x.file);
                    if (!x.weightReason.isEmpty()) o["weight_reason"] = x.weightReason;
                    if (!x.verdict.isEmpty()) o["verdict"] = x.verdict;
                    if (!x.todo.isEmpty()) o["todo"] = x.todo;
                    if (x.amountWeight != Weight::NotChecked) {
                        QJsonArray am;
                        for (const Amount &a : x.amounts)
                            am << QJsonObject{{"element", a.element}, {"line", a.line}, {"at", a.at}, {"weight", key(kWeights, a.weight)}, {"reason", a.reason}, {"mixed", a.mixed}, {"s", std::isfinite(a.s) ? QJsonValue(a.s) : QJsonValue()}};
                        o["amounts"] = QJsonObject{{"weight", key(kWeights, x.amountWeight)}, {"verdict", x.amountVerdict},
                                                   {"reason", x.amountReason}, {"todo", x.amountTodo}, {"lines", am}};
                        QJsonArray sh;
                        auto n = [](double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(); };
                        for (const PhaseShare &p : x.shares)
                            sh << QJsonObject{{"compound", p.compound}, {"wt", n(p.wt)}, {"wt_s", n(p.sWt)}, {"mol", n(p.mol)}, {"mol_s", n(p.sMol)}, {"limit", n(p.limit)}, {"note", p.note}, {"mark", p.mark}};
                        if (!sh.isEmpty()) o["phase_amounts"] = sh;
                    }
                    if (const MassChanges &c = x.mass; !c.atmosphere.isEmpty() || std::isfinite(c.loss) || std::isfinite(c.net)) {   // a run whose gas is not stated keeps its numbers
                        auto n = [](double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(); };
                        o["mass_changes"] = QJsonObject{{"atmosphere", c.atmosphere}, {"water", n(c.water)}, {"loss", n(c.loss)}, {"net", n(c.net)}, {"gain", n(c.gain)}, {"to_T", n(c.toT)}, {"gas_typed", c.typed}, {"gain_mid_T", n(c.gainMidT)}};
                    }
                    if (x.redo != Redo::None) o["redo"] = key(kRedo, x.redo);
                    if (!x.summary.isEmpty()) o["summary"] = x.summary;
                    if (!x.part.isEmpty()) o["part"] = x.part;
                    if (!x.date.isEmpty()) o["date"] = x.date;
                    if (!x.by.isEmpty()) o["by"] = x.by;
                    if (!x.note.isEmpty()) o["note"] = x.note;
                    QStringList side;
                    for (const QString &f : x.sidecars) side << (projectDir.isEmpty() || QFileInfo(f).isRelative() ? f : dir.relativeFilePath(f));
                    if (!side.isEmpty()) o["sidecars"] = strings(side);
                    meas << o;
                }
                QJsonObject o{{"name", sp.name}, {"prep", strings(sp.prep)}, {"measurements", meas}};
                if (!sp.recipe.isEmpty()) o["recipe"] = sp.recipe;
                specs << o;
            }
            QJsonObject so{{"name", s.name}, {"treatment", s.treatment}, {"parameters", fields(s.parameters)},
                           {"parent", s.parent}, {"specimens", specs}};
            if (!s.mixedWith.isEmpty()) {
                QJsonArray mix;
                for (int k : s.mixedWith) mix << k;
                so["mixed_with"] = mix;
            }
            stages << so;
        }
        comps << QJsonObject{{"name", c.name}, {"stages", stages}};
    }
    QJsonArray structures;
    for (const QString &f : m.structures) structures << (projectDir.isEmpty() || QFileInfo(f).isRelative() ? f : dir.relativeFilePath(f));
    return QJsonObject{{"format", "LibreMaterials project"}, {"version", 1}, {"name", m.name},
                       {"type", key(kTypes, m.type)}, {"maker", m.maker}, {"chemistry", m.chemistry}, {"composition", m.composition}, {"structures", structures},
                       {"components", comps}};
}

Material fromJson(const QJsonObject &o, const QString &projectDir) {
    const QDir dir(projectDir);
    Material m;
    m.name = o["name"].toString();
    m.type = fromKey(kTypes, o["type"].toString().endsWith(QLatin1String(" cell")) ? QStringLiteral("cell") : o["type"].toString(), SampleType::Other);   // (older files)
    m.maker = o["maker"].toString();
    m.chemistry = o["chemistry"].toString();
    m.composition = o["composition"].toString();
    for (const QJsonValue &v : o["structures"].toArray()) {
        const QString f = v.toString();
        m.structures << (projectDir.isEmpty() || QFileInfo(f).isAbsolute() ? f : QDir::cleanPath(QDir(projectDir).filePath(f)));
    }
    for (const auto &cv_ : o["components"].toArray()) {
            const QJsonObject cv = cv_.toObject();
        Component c;
        c.name = cv["name"].toString();
        for (const auto &sv_ : cv["stages"].toArray()) {
            const QJsonObject sv = sv_.toObject();
            Stage s;
            s.name = sv["name"].toString();
            s.treatment = sv["treatment"].toString();
            s.parameters = fields(sv["parameters"].toArray());
            s.parent = sv["parent"].toInt(-1);
            for (const auto &pv_ : sv["specimens"].toArray()) {
            const QJsonObject pv = pv_.toObject();
                Specimen sp;
                sp.name = pv["name"].toString();
                sp.prep = strings(pv["prep"].toArray());
                sp.recipe = pv["recipe"].toString();
                for (const auto &xv_ : pv["measurements"].toArray()) {
            const QJsonObject xv = xv_.toObject();
                    Measurement x;
                    const QString f = xv["file"].toString();
                    x.file = f.isEmpty() || projectDir.isEmpty() || QFileInfo(f).isAbsolute() ? f : QDir::cleanPath(dir.filePath(f));
                    x.technique = fromKey(kTechniques, xv["technique"].toString(), Technique::Other);
                    x.weight = fromKey(kWeights, xv["weight"].toString(), Weight::NotChecked);
                    x.weightReason = xv["weight_reason"].toString();
                    x.verdict = xv["verdict"].toString(), x.todo = xv["todo"].toString();   // files of 0.1.0 have neither these nor "amounts"
                    const QJsonObject am = xv["amounts"].toObject();
                    x.amountWeight = fromKey(kWeights, am["weight"].toString(), Weight::NotChecked);
                    x.amountVerdict = am["verdict"].toString(), x.amountReason = am["reason"].toString(), x.amountTodo = am["todo"].toString();
                    for (const auto &av_ : am["lines"].toArray()) {
                        const QJsonObject av = av_.toObject();
                        if (!av["at"].isDouble() || !(av["at"].toDouble() >= 0 && av["at"].toDouble() <= 100)) continue;   // missing (or impossible) stays missing, not a measured zero
                        x.amounts << Amount{av["element"].toString(), av["line"].toString(), av["at"].toDouble(),
                                            fromKey(kWeights, av["weight"].toString(), Weight::NotChecked), av["reason"].toString(), av["mixed"].toBool(true), av["s"].toDouble(NAN)};
                    }
                    for (const auto &p_ : xv["phase_amounts"].toArray()) {
                        const QJsonObject p = p_.toObject();
                        auto pct = [&](const char *k) { const double v = p[k].toDouble(NAN); return v >= 0 && v <= 100 ? v : NAN; };   // an impossible share stays missing
                        x.shares << PhaseShare{p["compound"].toString(), pct("wt"), p["wt_s"].toDouble(NAN), p["mol"].toDouble(NAN), p["mol_s"].toDouble(NAN), p["limit"].toDouble(NAN), p["note"].toString(), p["mark"].toString()};
                    }
                    const QJsonObject mc = xv["mass_changes"].toObject();
                    x.mass = {mc["atmosphere"].toString().trimmed().toLower(), mc["water"].toDouble(NAN), mc["loss"].toDouble(NAN), mc["net"].toDouble(NAN), mc["gain"].toDouble(NAN), mc["to_T"].toDouble(NAN), mc["gas_typed"].toBool(), mc["gain_mid_T"].toDouble(NAN)};
                    x.redo = fromKey(kRedo, xv["redo"].toString(), Redo::None);
                    x.conditions = fields(xv["conditions"].toArray());
                    x.summary = xv["summary"].toString(), x.part = xv["part"].toString();
                    x.date = xv["date"].toString(), x.by = xv["by"].toString(), x.note = xv["note"].toString();
                    for (const QString &g : strings(xv["sidecars"].toArray()))
                        x.sidecars << (projectDir.isEmpty() || QFileInfo(g).isAbsolute() ? g : QDir::cleanPath(dir.filePath(g)));
                    for (const auto &ev_ : xv["evidence"].toArray()) {
                        const QJsonObject ev = ev_.toObject();
                        x.evidence << Evidence{ev["compound"].toString(), fromKey(kSeen, ev["seen"].toString(), Seen::Possible),
                                               ev["detail"].toString(), ev["clear"].toBool()};
                    }
                    sp.measurements << x;
                }
                s.specimens << sp;
            }
            if (s.parent >= c.stages.size() || s.parent < -1) s.parent = -1;   // a parent must come first
            for (const auto &k : sv["mixed_with"].toArray())
                if (const int q = k.toInt(-1); q >= 0 && q < c.stages.size() && q != s.parent && !s.mixedWith.contains(q)) s.mixedWith << q;
            c.stages << s;
        }
        if (!c.stages.isEmpty()) m.components << c;   // nothing in it, and the window needs a stage
    }
    if (m.components.isEmpty()) m = Material::single(m.name);
    return m;
}

QByteArray projectData(const Material &m, const QString &path) {
    return QJsonDocument(toJson(m, QFileInfo(path).absolutePath())).toJson(QJsonDocument::Indented);
}

bool saveProject(const Material &m, const QString &path, QString *error) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write(projectData(m, path));
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

bool loadProject(const QString &path, Material *m, QString *error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &pe);
    if (!d.isObject() || d.object()["format"].toString() != QLatin1String("LibreMaterials project")) {
        if (error) *error = d.isNull() ? pe.errorString() : QStringLiteral("not a LibreMaterials project");
        return false;
    }
    *m = fromJson(d.object(), QFileInfo(path).absolutePath());
    // a data file moved or deleted since: its stored result is kept, told, and counts in no amounts until it is found again
    for (Component &c : m->components)
        for (Stage &s : c.stages)
            for (Specimen &sp : s.specimens)
                for (Measurement &x : sp.measurements)
                    if (!x.file.isEmpty() && !QFileInfo::exists(x.file)) x.stale = QStringLiteral("file missing");
    return true;
}

}  // namespace lm
