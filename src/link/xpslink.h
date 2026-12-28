#pragma once
// LibreXPS's checks as LibreMaterials measurements. Only this library sees LibreXPS's headers.
#include "core/samplemodel.h"

namespace lm {

// Loads fit exports (files or folders), runs LibreXPS's checks; one measurement per XPS sample in the files,
// with its two answers: species weighs the compounds, amounts the at.%. A line marked "Do not use" (its signal may
// be another element's) is evidence for neither. Evidence from LibreXPS's species report: found when the compound's elements were
// compared and agree, possible from one line; absent (at the surface) when its main line was fitted and has no
// component there.
QString xpsSpeciesKey(const QString &name);   // the compound a species name stands for; empty if none
QVector<Measurement> measureXps(const QStringList &paths, QStringList *errors);

}  // namespace lm
