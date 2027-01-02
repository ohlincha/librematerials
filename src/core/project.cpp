#include "core/project.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <algorithm>

namespace lm {
namespace {

const QStringList kTechniques{"XRD", "XPS", "EDS", "Raman", "IR", "TGA", "Echem", "Cycling", "NMR", "SEM", "Other"};
const QStringList kWeights{"full", "with care", "not reportable", "not checked"};
const QStringList kRedo{"none", "refit", "remeasure"};

// entries kept unread go back where they stood among those read (at: their places, in order)
QJsonArray withKept(QJsonArray shown, const QJsonArray &kept, const QList<int> &at) {
    for (int i = 0; i < kept.size(); ++i) shown.insert(std::min<qsizetype>(at.value(i, shown.size()), shown.size()), kept[i]);
    return shown;
}
const QStringList kSeen{"present", "possible", "hidden", "absent"};
const QStringList kTypes{"cell", "reference sheet", "other"};

template <typename E> QString key(const QStringList &names, E e) { return names.value(int(e), names.last()); }

// A newer version's project file: the entries this version does not know are kept in `extra` and written back unchanged.
// `unknown` collects their names for the note on opening.
struct Reader {
    QStringList *unknown;
    QJsonObject rest(const QJsonObject &o, std::initializer_list<const char *> known, const char *where) const {
        QJsonObject r;
        for (auto it = o.begin(); it != o.end(); ++it) {
            bool k = false;
            for (const char *n : known) k |= it.key() == QLatin1String(n);
            if (k) continue;
            r.insert(it.key(), it.value());
            const QString what = QString::fromLatin1(where) + QLatin1Char(' ') + it.key();
            if (unknown && !unknown->contains(what)) *unknown << what;
        }
        return r;
    }
    void note(const QString &what) const {
        if (unknown && !unknown->contains(what)) *unknown << what;
    }
    // an enum value this version does not know: kept as it was written, string or not (absent, null or "": the fallback)
    template <typename E> E pick(const QStringList &names, const QJsonObject &o, const char *k, E fallback, QJsonObject *extra, const char *where) const {
        const QJsonValue v = o[QLatin1String(k)];
        const int i = v.isString() ? int(names.indexOf(v.toString())) : -1;
        if (i >= 0) return E(i);
        if (!v.isUndefined() && !v.isNull() && !(v.isString() && v.toString().isEmpty())) {
            extra->insert(QLatin1String(k), v);
            QString shown = QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact));
            note(QStringLiteral("%1 %2 %3").arg(QLatin1String(where), QLatin1String(k), shown.mid(1, shown.size() - 2)));
        }
        return fallback;
    }
};
template <typename E> QJsonValue put(const QStringList &names, E e, E fallback, const QJsonObject &extra, const char *k) {
    return e == fallback && extra.contains(QLatin1String(k)) ? extra[QLatin1String(k)] : QJsonValue(key(names, e));
}
QJsonObject withExtra(QJsonObject o, const QJsonObject &extra) {   // what this version wrote wins
    for (auto it = extra.begin(); it != extra.end(); ++it) if (!o.contains(it.key())) o.insert(it.key(), it.value());
    return o;
}

QJsonArray fields(const QVector<Field> &fs) {
    QJsonArray a;
    for (const Field &f : fs) a << withExtra(QJsonObject{{"name", f.name}, {"value", f.value}}, f.extra);
    return a;
}
QVector<Field> fields(const QJsonArray &a, const Reader &r) {
    QVector<Field> fs;
    for (const auto &v : a) fs << Field{v.toObject()["name"].toString(), v.toObject()["value"].toString(kNotStated), r.rest(v.toObject(), {"name", "value"}, "field")};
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
        if (c.placeholder && c.stages.size() == 1 && c.stages[0].specimens.isEmpty()) continue;   // made on opening, still empty
        QJsonArray stages;
        for (const Stage &s : c.stages) {
            QJsonArray specs;
            for (const Specimen &sp : s.specimens) {
                QJsonArray meas;
                for (const Measurement &x : sp.measurements) {
                    QJsonArray ev;
                    for (const Evidence &e : x.evidence)
                        ev << withExtra(QJsonObject{{"compound", e.compound}, {"seen", put(kSeen, e.seen, Seen::Possible, e.extra, "seen")}, {"detail", e.detail}, {"clear", e.clear}}, e.extra);
                    QJsonObject o{{"technique", put(kTechniques, x.technique, Technique::Other, x.extra, "technique")}, {"weight", put(kWeights, x.weight, Weight::NotChecked, x.extra, "weight")},
                                  {"conditions", fields(x.conditions)}, {"evidence", ev}};
                    if (!x.file.isEmpty())
                        o["file"] = projectDir.isEmpty() || QFileInfo(x.file).isRelative() ? x.file : dir.relativeFilePath(x.file);
                    if (!x.weightReason.isEmpty()) o["weight_reason"] = x.weightReason;
                    if (!x.verdict.isEmpty()) o["verdict"] = x.verdict;
                    if (!x.todo.isEmpty()) o["todo"] = x.todo;
                    // lines and phase shares are written whatever the weight: nothing read is dropped on saving
                    if (x.amountWeight != Weight::NotChecked || !x.amounts.isEmpty() || !x.amountsExtra.isEmpty() || !x.amountsKept.isEmpty()) {
                        QJsonArray am;
                        for (const Amount &a : x.amounts)
                            am << withExtra(QJsonObject{{"element", a.element}, {"line", a.line}, {"at", a.at}, {"weight", put(kWeights, a.weight, Weight::NotChecked, a.extra, "weight")}, {"reason", a.reason}, {"mixed", a.mixed}, {"s", std::isfinite(a.s) ? QJsonValue(a.s) : QJsonValue()}}, a.extra);
                        am = withKept(am, x.amountsKept, x.amountsKeptAt);
                        o["amounts"] = withExtra(QJsonObject{{"weight", put(kWeights, x.amountWeight, Weight::NotChecked, x.amountsExtra, "weight")}, {"verdict", x.amountVerdict},
                                                             {"reason", x.amountReason}, {"todo", x.amountTodo}, {"lines", am}}, x.amountsExtra);
                    }
                    if (!x.shares.isEmpty()) {
                        QJsonArray sh;
                        auto n = [](double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(); };
                        for (const PhaseShare &p : x.shares)
                            sh << withExtra(QJsonObject{{"compound", p.compound}, {"wt", n(p.wt)}, {"wt_s", n(p.sWt)}, {"mol", n(p.mol)}, {"mol_s", n(p.sMol)}, {"limit", n(p.limit)}, {"note", p.note}, {"mark", p.mark}}, p.extra);
                        o["phase_amounts"] = sh;
                    }
                    if (const MassChanges &c = x.mass; !c.atmosphere.isEmpty() || std::isfinite(c.loss) || std::isfinite(c.net) || !c.extra.isEmpty()) {   // a run whose gas is not stated keeps its numbers
                        auto n = [](double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(); };
                        o["mass_changes"] = withExtra(QJsonObject{{"atmosphere", c.atmosphere}, {"water", n(c.water)}, {"loss", n(c.loss)}, {"net", n(c.net)}, {"gain", n(c.gain)}, {"to_T", n(c.toT)}, {"gas_typed", c.typed}, {"gain_mid_T", n(c.gainMidT)}}, c.extra);
                    }
                    if (x.redo != Redo::None || x.extra.contains(QLatin1String("redo"))) o["redo"] = put(kRedo, x.redo, Redo::None, x.extra, "redo");
                    if (!x.summary.isEmpty()) o["summary"] = x.summary;
                    if (!x.part.isEmpty()) o["part"] = x.part;
                    if (!x.date.isEmpty()) o["date"] = x.date;
                    if (!x.by.isEmpty()) o["by"] = x.by;
                    if (!x.note.isEmpty()) o["note"] = x.note;
                    QStringList side;
                    for (const QString &f : x.sidecars) side << (projectDir.isEmpty() || QFileInfo(f).isRelative() ? f : dir.relativeFilePath(f));
                    if (!side.isEmpty()) o["sidecars"] = strings(side);
                    meas << withExtra(o, x.extra);
                }
                QJsonObject o{{"name", sp.name}, {"prep", strings(sp.prep)}, {"measurements", meas}};
                if (!sp.recipe.isEmpty()) o["recipe"] = sp.recipe;
                specs << withExtra(o, sp.extra);
            }
            QJsonObject so{{"name", s.name}, {"treatment", s.treatment}, {"parameters", fields(s.parameters)},
                           {"parent", s.parent}, {"specimens", specs}};
            if (!s.mixedWith.isEmpty()) {
                QJsonArray mix;
                for (int k : s.mixedWith) mix << k;
                so["mixed_with"] = mix;
            }
            stages << withExtra(so, s.extra);
        }
        comps << withExtra(QJsonObject{{"name", c.name}, {"stages", stages}}, c.extra);
    }
    comps = withKept(comps, m.componentsKept, m.componentsKeptAt);
    QJsonArray structures;
    for (const QString &f : m.structures) structures << (projectDir.isEmpty() || QFileInfo(f).isRelative() ? f : dir.relativeFilePath(f));
    QJsonObject o{{"format", "LibreMaterials project"}, {"version", std::max(1, m.extra["version"].toInt(1))}, {"name", m.name},   // a newer file keeps its number
                  {"type", put(kTypes, m.type, SampleType::Other, m.extra, "type")}, {"maker", m.maker}, {"chemistry", m.chemistry}, {"composition", m.composition}, {"structures", structures},
                  {"components", comps}};
    if (m.simulated) o["simulated"] = true;
    return withExtra(o, m.extra);
}

Material fromJson(const QJsonObject &o, const QString &projectDir) {
    const QDir dir(projectDir);
    Material m;
    const Reader r{&m.notShown};
    m.extra = r.rest(o, {"format", "version", "name", "type", "maker", "chemistry", "composition", "structures", "components", "simulated"}, "sample");
    if (o["version"].toInt(1) > 1) m.extra["version"] = o["version"];
    m.simulated = o["simulated"].toBool();
    m.name = o["name"].toString();
    if (o["version"].toInt(1) <= 1 && o["type"].toString().endsWith(QLatin1String(" cell"))) m.type = SampleType::Cell;   // (older files only)
    else m.type = r.pick(kTypes, o, "type", SampleType::Other, &m.extra, "sample");
    m.maker = o["maker"].toString();
    m.chemistry = o["chemistry"].toString();
    m.composition = o["composition"].toString();
    for (const QJsonValue &v : o["structures"].toArray()) {
        const QString f = v.toString();
        m.structures << (projectDir.isEmpty() || QFileInfo(f).isAbsolute() ? f : QDir::cleanPath(QDir(projectDir).filePath(f)));
    }
    const QJsonArray compsRead = o["components"].toArray();
    for (int ci = 0; ci < compsRead.size(); ++ci) {
            const QJsonValue cv_ = compsRead[ci];
            const QJsonObject cv = cv_.toObject();
        Component c;
        c.extra = r.rest(cv, {"name", "stages"}, "component");
        c.name = cv["name"].toString();
        for (const auto &sv_ : cv["stages"].toArray()) {
            const QJsonObject sv = sv_.toObject();
            Stage s;
            s.extra = r.rest(sv, {"name", "treatment", "parameters", "parent", "specimens", "mixed_with"}, "sample stage");
            s.name = sv["name"].toString();
            s.treatment = sv["treatment"].toString();
            s.parameters = fields(sv["parameters"].toArray(), r);
            s.parent = sv["parent"].toInt(-1);
            for (const auto &pv_ : sv["specimens"].toArray()) {
            const QJsonObject pv = pv_.toObject();
                Specimen sp;
                sp.extra = r.rest(pv, {"name", "prep", "measurements", "recipe"}, "specimen");
                sp.name = pv["name"].toString();
                sp.prep = strings(pv["prep"].toArray());
                sp.recipe = pv["recipe"].toString();
                for (const auto &xv_ : pv["measurements"].toArray()) {
            const QJsonObject xv = xv_.toObject();
                    Measurement x;
                    x.extra = r.rest(xv, {"technique", "weight", "conditions", "evidence", "file", "weight_reason", "verdict", "todo", "amounts", "phase_amounts",
                                          "mass_changes", "redo", "summary", "part", "date", "by", "note", "sidecars"}, "measurement");
                    const QString f = xv["file"].toString();
                    // the example's file names are made up: kept as written, never taken for files next to the project
                    x.file = f.isEmpty() || projectDir.isEmpty() || m.simulated || QFileInfo(f).isAbsolute() ? f : QDir::cleanPath(dir.filePath(f));
                    x.technique = r.pick(kTechniques, xv, "technique", Technique::Other, &x.extra, "measurement");
                    x.weight = r.pick(kWeights, xv, "weight", Weight::NotChecked, &x.extra, "measurement");
                    x.weightReason = xv["weight_reason"].toString();
                    x.verdict = xv["verdict"].toString(), x.todo = xv["todo"].toString();   // files of 0.1.0 have neither these nor "amounts"
                    const QJsonObject am = xv["amounts"].toObject();
                    x.amountsExtra = r.rest(am, {"weight", "verdict", "reason", "todo", "lines"}, "amounts");
                    x.amountWeight = r.pick(kWeights, am, "weight", Weight::NotChecked, &x.amountsExtra, "amounts");
                    x.amountVerdict = am["verdict"].toString(), x.amountReason = am["reason"].toString(), x.amountTodo = am["todo"].toString();
                    const QJsonArray lines = am["lines"].toArray();
                    for (int li = 0; li < lines.size(); ++li) {
                        const QJsonValue av_ = lines[li];
                        const QJsonObject av = av_.toObject();
                        if (!av["at"].isDouble() || !(av["at"].toDouble() >= 0 && av["at"].toDouble() <= 100)) {   // missing (or impossible) stays missing, not a measured zero
                            r.rest(av, {"element", "line", "at", "weight", "reason", "mixed", "s"}, "amount");   // (named if unknown)
                            x.amountsKept << av_, x.amountsKeptAt << li;   // and written back as it was, where it was
                            continue;
                        }
                        QJsonObject ax = r.rest(av, {"element", "line", "at", "weight", "reason", "mixed", "s"}, "amount");
                        const Weight aw = r.pick(kWeights, av, "weight", Weight::NotChecked, &ax, "amount");
                        x.amounts << Amount{av["element"].toString(), av["line"].toString(), av["at"].toDouble(), aw, av["reason"].toString(), av["mixed"].toBool(true), av["s"].toDouble(NAN), ax};
                    }
                    for (const auto &p_ : xv["phase_amounts"].toArray()) {
                        const QJsonObject p = p_.toObject();
                        auto pct = [&](const char *k) { const double v = p[k].toDouble(NAN); return v >= 0 && v <= 100 ? v : NAN; };   // an impossible share stays missing
                        x.shares << PhaseShare{p["compound"].toString(), pct("wt"), p["wt_s"].toDouble(NAN), p["mol"].toDouble(NAN), p["mol_s"].toDouble(NAN), p["limit"].toDouble(NAN), p["note"].toString(), p["mark"].toString(),
                                            r.rest(p, {"compound", "wt", "wt_s", "mol", "mol_s", "limit", "note", "mark"}, "phase amount")};
                    }
                    const QJsonObject mc = xv["mass_changes"].toObject();
                    x.mass = {mc["atmosphere"].toString().trimmed().toLower(), mc["water"].toDouble(NAN), mc["loss"].toDouble(NAN), mc["net"].toDouble(NAN), mc["gain"].toDouble(NAN), mc["to_T"].toDouble(NAN), mc["gas_typed"].toBool(), mc["gain_mid_T"].toDouble(NAN),
                              r.rest(mc, {"atmosphere", "water", "loss", "net", "gain", "to_T", "gas_typed", "gain_mid_T"}, "mass changes")};
                    x.redo = r.pick(kRedo, xv, "redo", Redo::None, &x.extra, "measurement");
                    x.conditions = fields(xv["conditions"].toArray(), r);
                    x.summary = xv["summary"].toString(), x.part = xv["part"].toString();
                    x.date = xv["date"].toString(), x.by = xv["by"].toString(), x.note = xv["note"].toString();
                    for (const QString &g : strings(xv["sidecars"].toArray()))
                        x.sidecars << (projectDir.isEmpty() || m.simulated || QFileInfo(g).isAbsolute() ? g : QDir::cleanPath(dir.filePath(g)));
                    for (const auto &ev_ : xv["evidence"].toArray()) {
                        const QJsonObject ev = ev_.toObject();
                        QJsonObject ex = r.rest(ev, {"compound", "seen", "detail", "clear"}, "evidence");
                        const Seen seen = r.pick(kSeen, ev, "seen", Seen::Possible, &ex, "evidence");
                        x.evidence << Evidence{ev["compound"].toString(), seen, ev["detail"].toString(), ev["clear"].toBool(), ex};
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
        if (!c.stages.isEmpty()) m.components << c;
        else m.componentsKept << cv_, m.componentsKeptAt << ci, r.note(QStringLiteral("component \"%1\" without stages").arg(c.name));   // the window needs a stage: not shown, kept
    }
    if (m.components.isEmpty()) {   // the window needs a stage: an empty one, not saved unless something is put in it
        m.components = Material::single(m.name).components;
        m.components[0].placeholder = !m.componentsKept.isEmpty();
    }
    if (o["version"].toInt(1) > 1 && m.notShown.isEmpty()) m.notShown << QStringLiteral("format version %1").arg(o["version"].toInt());
    return m;
}

namespace {
QJsonObject without(QJsonObject o, std::initializer_list<const char *> keys) {
    for (const char *k : keys) o.remove(QLatin1String(k));
    return o;
}
// the unknown entries of each old item go to the new item with the same key; what is decided again (weights, seen) is not kept
template <typename T, typename K> void carry(const QVector<T> &old, QVector<T> &now, K key, std::initializer_list<const char *> decided) {
    for (T &n : now)
        if (n.extra.isEmpty())
            for (const T &o : old)
                if (!o.extra.isEmpty() && key(o) == key(n)) { n.extra = without(o.extra, decided); break; }
}
}  // namespace

void keepUnknown(const Measurement &old, Measurement *now) {
    now->extra = without(old.extra, {"weight", "redo"});
    now->amountsExtra = without(old.amountsExtra, {"weight"});
    now->amountsKept = old.amountsKept, now->amountsKeptAt = old.amountsKeptAt;
    if (now->mass.extra.isEmpty()) now->mass.extra = old.mass.extra;
    carry(old.conditions, now->conditions, [](const Field &f) { return f.name; }, {});
    carry(old.evidence, now->evidence, [](const Evidence &e) { return e.compound; }, {"seen"});
    carry(old.amounts, now->amounts, [](const Amount &a) { return a.element + QLatin1Char('\n') + a.line; }, {"weight"});
    carry(old.shares, now->shares, [](const PhaseShare &p) { return p.compound; }, {});
}

QString notShownText(const Material &m) {
    if (m.notShown.isEmpty()) return {};
    if (m.extra["version"].toInt(1) <= 1)   // a file of this format version: not a newer program's, only entries the window cannot show
        return QStringLiteral("%1 entr%2 not shown here (%3). They are kept, and saved unchanged.")
            .arg(m.notShown.size()).arg(m.notShown.size() == 1 ? "y is" : "ies are")
            .arg(m.notShown.mid(0, 3).join(QStringLiteral(", ")) + (m.notShown.size() > 3 ? QStringLiteral(", …") : QString()));
    return QStringLiteral("Written by a newer version of LibreMaterials: %1 entr%2 not shown here (%3). They are kept, and saved unchanged.")
        .arg(m.notShown.size()).arg(m.notShown.size() == 1 ? "y is" : "ies are")
        .arg(m.notShown.mid(0, 3).join(QStringLiteral(", ")) + (m.notShown.size() > 3 ? QStringLiteral(", …") : QString()));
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
    // Known limit: QJsonDocument keeps the last of two entries with the same name and holds numbers as doubles, so duplicate
    // keys and integers beyond 2^53 in a (newer) file are not kept exactly; everything else unknown is written back unchanged.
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
                    if (!m->simulated && !x.file.isEmpty() && !QFileInfo::exists(x.file)) x.stale = QStringLiteral("file missing");   // the example has no files
    return true;
}

}  // namespace lm
