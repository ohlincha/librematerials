#include "core/filing.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringDecoder>

namespace lm {

namespace {
struct ExtRule { const char *ext; Technique t; bool decisive; };
// extensions that name one technique (decisive) or that several programs write (folder words decide)
const ExtRule kExt[] = {
    {"brml", Technique::XRD, true}, {"raw", Technique::XRD, false}, {"xrdml", Technique::XRD, true},
    {"wdf", Technique::Raman, true}, {"spc", Technique::Raman, false},
    {"dpt", Technique::IR, false}, {"0", Technique::IR, false},
    {"ndax", Technique::Cycling, true}, {"nda", Technique::Cycling, true},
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

namespace {
// the first bytes of a text file as text: UTF-8, or UTF-16 (Windows "Unicode") with or without a byte-order mark
QString headText(const QByteArray &raw, QStringConverter::Encoding *encoding = nullptr) {
    QStringConverter::Encoding enc = QStringConverter::encodingForData(raw).value_or(QStringConverter::Utf8);
    if (enc == QStringConverter::Utf8 && raw.size() >= 4 && raw[1] == 0 && raw[3] == 0 && raw[0] != 0) enc = QStringConverter::Utf16LE;
    else if (enc == QStringConverter::Utf8 && raw.size() >= 4 && raw[0] == 0 && raw[2] == 0 && raw[1] != 0) enc = QStringConverter::Utf16BE;
    QString head = QStringDecoder(enc)(raw);
    if (head.startsWith(QChar(0xFEFF))) head.remove(0, 1);
    if (encoding) *encoding = enc;
    return head;
}
}  // namespace

bool isGamryDta(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    // tab-separated text: EXPLAIN (or the experiment's name) on the first line, then the experiment on a TAG line
    QStringList lines;
    for (const QString &l : headText(f.read(4096)).split(QRegularExpression(QStringLiteral("\r\n|\r|\n"))))
        if (!l.trimmed().isEmpty() && lines.size() < 2) lines << l;
    if (lines.size() < 2) return false;
    // as LibreEchem reads it: the first tab field is EXPLAIN, or the line is one field (the name); any case, blank lines,
    // a byte-order mark and CR LF allowed
    const QStringList first = lines[0].split(QLatin1Char('\t')), tag = lines[1].split(QLatin1Char('\t'));
    const bool explain = first[0].trimmed().compare(QLatin1String("EXPLAIN"), Qt::CaseInsensitive) == 0 || first.size() == 1;
    return explain && tag.size() > 1 && tag[0].trimmed().compare(QLatin1String("TAG"), Qt::CaseInsensitive) == 0;
}

FileSuggestion suggestFilingFor(const QString &path, const QString &relativePath) {
    FileSuggestion s = suggestFiling(relativePath);
    if (s.techniqueFromContent) return s;
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QLatin1String("dta")) {   // several programs write .dta: a Gamry file only by its header
        if (isGamryDta(path)) s.technique = Technique::Echem, s.techniqueFromContent = true;
        else s.technique = Technique::Other, s.words.clear(), s.note = QStringLiteral("not read: ") + QString::fromUtf8(kNotGamry);
        return s;
    }
    if (!ext.isEmpty() && ext != QLatin1String("txt") && ext != QLatin1String("csv") && ext != QLatin1String("msa") && ext != QLatin1String("emsa")) return s;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return s;
    // the same words in UTF-16 (Windows "Unicode") or after a byte-order mark
    QStringConverter::Encoding enc;
    const QString head = headText(f.read(600), &enc);
    const bool emsaStart = enc == QStringConverter::Utf8 || head.trimmed().startsWith(QLatin1Char('#'));   // UTF-16: it begins "#FORMAT : EMSA/MAS", not binary
    if (emsaStart && head.toUpper().contains(QLatin1String("EMSA/MAS"))) s.technique = Technique::EDS, s.techniqueFromContent = true;
    else if (head.startsWith(QLatin1String("Dataset")) && head.contains(QLatin1String("Binding Energy"))) s.technique = Technique::XPS, s.techniqueFromContent = true;
    return s;
}

}  // namespace lm
