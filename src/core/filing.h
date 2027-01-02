#pragma once
// The technique of a data file, from its type, the words in its folder and file names, or its first lines.
// A suggestion: the user confirms or corrects every row of the import list.
#include "core/samplemodel.h"

namespace lm {

struct FileSuggestion {
    Technique technique = Technique::Other;
    bool techniqueFromContent = false;   // true when the extension alone decides (.brml, .ndax, ...)
    QStringList words;                   // the path words that led to the suggestion (shown to the user)
    QString note;                        // why the file will not be read (a .dta that is not a Gamry file); empty: nothing
};
inline constexpr const char *kNotGamry = "not a Gamry data file (other programs also write .dta)";

// a Gamry data file, by its header (EXPLAIN, then a TAG line), whatever its name
bool isGamryDta(const QString &path);

// "XRD", "Raman spectra", "TGA data": a folder name that only says what was measured, not on what
bool namesOnlyTechnique(const QString &folderName);

// relativePath: the file's path below the folder the user picked (forward or back slashes).
FileSuggestion suggestFiling(const QString &relativePath);
// the same, and when the names say nothing, the first lines of the file (XPS text exports, EMSA spectra)
FileSuggestion suggestFilingFor(const QString &path, const QString &relativePath);

}  // namespace lm
