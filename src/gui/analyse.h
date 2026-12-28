#pragma once
// One data file through its program's analysis. A file no program reads is kept, with the reason.
#include "core/samplemodel.h"

#include <QHash>

QString xrdReferenceFolder();     // the user's own CIFs and cards; empty: built-in structures only
QStringList xrdReferences();
void setSampleStructures(const QStringList &files);   // the open sample's own, used beside the others

// XPS exports hold one region per file or one sample per workbook: the files of one folder together, one measurement per sample
QVector<lm::Measurement> analyseXps(const QStringList &files, const QHash<QString, QStringList> &sidecars = {});
// Of a file analysed again, the result that is the same sample as `old`; nullptr: none (another sample, or several and none named so)
const lm::Measurement *sameSample(const QVector<lm::Measurement> &got, const lm::Measurement &old);
QVector<lm::Measurement> analyseFile(const QString &path, lm::Technique technique, const QStringList &sidecars, const QString &gas = {});   // gas: of a TGA run, set by the user
