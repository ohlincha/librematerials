#pragma once
// One material per JSON project file. Data files are referenced by path relative to the project file, never
// copied. Unknown keys are kept out of the model (a newer file opens with what this version knows).
#include "core/samplemodel.h"

#include <QJsonObject>

namespace lm {

QJsonObject toJson(const Material &m, const QString &projectDir);    // paths made relative to projectDir
Material fromJson(const QJsonObject &o, const QString &projectDir);  // and back to absolute

bool saveProject(const Material &m, const QString &path, QString *error);
QByteArray projectData(const Material &m, const QString &path);   // what saveProject writes to path
bool loadProject(const QString &path, Material *m, QString *error);

}  // namespace lm
