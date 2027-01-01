#pragma once
// One file to send (.lmsample): a zip with the project and every data file it names, so a sample can be e-mailed and
// opened on another computer (Windows, macOS, Linux). Opening unpacks it to a folder next to the file.
#include "core/samplemodel.h"

class QIODevice;

namespace lm {

// missing: files the project names that are not there (left out, and still named in the project)
// notes: what the sender should know (an AZtec project holds all its samples; its pictures are not included)
bool packSample(const Material &m, const QString &path, QStringList *missing, QString *error, QStringList *notes = nullptr);
// the same into out (open for writing)
bool packSample(const Material &m, QIODevice *out, QStringList *missing, QString *error, QStringList *notes = nullptr);

// where a packed file unpacks: "<name>" next to it, or in fallbackDir when that folder cannot be written
QString unpackFolder(const QString &packed, const QString &fallbackDir);
// unpacks into folder (created; must be empty or absent) and gives the project file's path
bool unpackSample(const QString &packed, const QString &folder, QString *project, QString *error);

// a file name every system accepts (Windows: no <>:"/\|?*, no trailing dot or space, no CON, COM1 …), at most 80 characters
QString safeName(const QString &name);

}  // namespace lm
