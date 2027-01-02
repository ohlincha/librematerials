#pragma once
// One material per JSON project file. Data files are referenced by path relative to the project file, never
// copied. Entries a newer version wrote are not shown but kept (extra in the model) and written back unchanged;
// Material::notShown names them. A saved example ("simulated") looks for no files.
#include "core/samplemodel.h"

#include <QJsonObject>

namespace lm {

QJsonObject toJson(const Material &m, const QString &projectDir);    // paths made relative to projectDir
Material fromJson(const QJsonObject &o, const QString &projectDir);  // and back to absolute

bool saveProject(const Material &m, const QString &path, QString *error);
QByteArray projectData(const Material &m, const QString &path);   // what saveProject writes to path
bool loadProject(const QString &path, Material *m, QString *error);
QString notShownText(const Material &m);
// a measurement analysed again keeps what a newer version wrote into it (also in its conditions, evidence, amounts,
// phase shares and mass changes, matched by name), except what the analysis decides anew (weights, redo, seen)
void keepUnknown(const Measurement &old, Measurement *now);   // the note on opening a newer version's file; empty: nothing hidden

}  // namespace lm
