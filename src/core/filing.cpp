#include "core/filing.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

namespace lm {

namespace {
struct ExtRule { const char *ext; Technique t; bool decisive; };
// extensions that name one technique (decisive) or that several programs write (folder words decide)
const ExtRule kExt[] = {
    {"brml", Technique::XRD, true}, {"raw", Technique::XRD, false}, {"xrdml", Technique::XRD, true},
    {"wdf", Technique::Raman, true}, {"spc", Technique::Raman, false},
    {"dpt", Technique::IR, false}, {"0", Technique::IR, false},
    {"ndax", Technique::Cycling, true}, {"nda", Technique::Cycling, true},
    {"dta", Technique::Echem, true},
    {"tif", Technique::SEM, false}, {"tiff", Technique::SEM, false},
    {"vms", Technique::XPS, true}, {"oip", Technique::EDS, true},
};
struct WordRule { const char *pattern; Technique t; };
const WordRule kWords[] = {
    {"xrd|diffract", Technique::XRD}, {"xps", Technique::XPS}, {"eds|edx|edax", Technique::EDS},
    {"raman", Technique::Raman}, {"ftir|\\bir\\b|infrared", Technique::IR}, {"tga|thermogra", Technique::TGA},
    {"e-?chem|electrochem|\\bcv\\b|eis", Technique::Echem}, {"cycl|ndax|capacity", Technique::Cycling},
    {"nmr", Technique::NMR}, {"sem\\b|\\bsem", Technique::SEM},
};
}  // namespace

bool namesOnlyTechnique(const QString &folderName) {
    static const QRegularExpression name(QStringLiteral(
        "^(?:(?:p?xrd|xps|sem|eds|edx|edax|raman|ft-?ir|ir|infrared|atr|tga|dsc|nmr|cv|eis|e-?chem|electrochem(?:istry|ical)?|"
        "cycling|diffraction)(?:[ _.,+&-]+|$))+(?:(?:data|files?|spectr(?:a|um)|scans?|results?|measurements?|images?|patterns?|curves?)[ _.-]*)?$"));
    return name.match(folderName.trimmed().toLower()).hasMatch();
}

FileSuggestion suggestFiling(const QString &relativePath) {
    FileSuggestion s;
    QString path = relativePath;
    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QString lower = path.toLower();
    const QString ext = QFileInfo(path).suffix().toLower();

    for (const ExtRule &r : kExt)
        if (ext == QLatin1String(r.ext)) {
            s.technique = r.t;
            s.techniqueFromContent = r.decisive;
            break;
        }
    if (lower.endsWith(QLatin1String(".thermal.json"))) {   // LibreThermal's run file
        s.technique = Technique::TGA;
        s.techniqueFromContent = true;
    }
    if (!s.techniqueFromContent) {   // the deepest folder word wins: walk the parts from the file upwards
        const QStringList parts = lower.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        bool found = false;
        for (int i = parts.size() - 1; i >= 0 && !found; --i)
            for (const WordRule &w : kWords)
                if (QRegularExpression(QString::fromLatin1(w.pattern)).match(parts[i]).hasMatch()) {
                    s.technique = w.t;
                    s.words << parts[i];
                    found = true;
                    break;
                }
    }

    return s;
}

FileSuggestion suggestFilingFor(const QString &path, const QString &relativePath) {
    FileSuggestion s = suggestFiling(relativePath);
    if (s.techniqueFromContent) return s;
    const QString ext = QFileInfo(path).suffix().toLower();
    if (!ext.isEmpty() && ext != QLatin1String("txt") && ext != QLatin1String("csv") && ext != QLatin1String("msa") && ext != QLatin1String("emsa")) return s;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return s;
    const QByteArray head = f.read(600);
    if (head.toUpper().contains("EMSA/MAS")) s.technique = Technique::EDS, s.techniqueFromContent = true;
    else if (head.startsWith("Dataset") && head.contains("Binding Energy")) s.technique = Technique::XPS, s.techniqueFromContent = true;
    return s;
}

}  // namespace lm
