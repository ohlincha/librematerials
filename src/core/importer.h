#pragma once
// Samples from a folder: every file with its suggested technique and the sample it belongs to, sidecars attached
// to their main file. A folder that holds measurements is a sample with the folder's name; a folder that only names
// a technique ("XRD") belongs to the folder above it. The user confirms or corrects each row; the program cores
// then analyse the files (gui).
#include "core/filing.h"

namespace lm {

struct ImportRow {
    QString path;           // absolute
    QString relative;       // below the folder, with '/'
    FileSuggestion suggestion;
    Technique technique = Technique::Other;   // as confirmed (starts as suggested)
    QString stage;          // as confirmed (starts as suggested)
    QStringList sidecars;   // files that belong to this one (same name, picture or text export)
};

bool naturalLess(const QString &a, const QString &b);   // "batch 2" before "batch 10", case ignored
QString folderSampleName(const QString &folder);        // the folder's own name; of ".../batch 1/XRD": "batch 1"

// at most maxFiles files, hidden files and folders skipped
QVector<ImportRow> scanFolder(const QString &folder, int maxFiles = 3000, bool *truncated = nullptr);

// the samples the rows name, in natural order; which was made from which is for the user to say
QStringList importStages(const QVector<ImportRow> &rows);

}  // namespace lm
