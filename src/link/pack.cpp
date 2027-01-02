#include "link/pack.h"

#include "core/inflate.h"
#include "core/project.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QtEndian>
#include <array>

namespace lm {
namespace {

const char kProject[] = "sample.lmproj";
// what the zip reader accepts (LibreXRD's inflate.cpp); the writer keeps to it, so that every file made can be opened
constexpr qint64 kMaxEntry = 128 << 20, kMaxUnpacked = 256 << 20;
constexpr int kMaxFiles = 4000;

quint32 crc32(const QByteArray &d) {
    static const auto table = [] {
        std::array<quint32, 256> t{};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    quint32 c = 0xFFFFFFFFu;
    for (const char b : d) c = table[(c ^ quint8(b)) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

class ZipWriter {
public:
    explicit ZipWriter(QIODevice *f) : f_(f) {}
    bool add(const QString &name, const QByteArray &data) {
        const QByteArray n = name.toUtf8();
        QByteArray z = qCompress(data, 6);   // 4 bytes length, zlib header (2), raw deflate, Adler-32 (4)
        const bool deflated = z.size() > 10 && z.size() - 10 < data.size();
        z = deflated ? z.mid(6, z.size() - 10) : data;
        if (f_->pos() + z.size() > 0xFFFFFFF0ll || data.size() > 0x7FFFFFF0ll || count_ >= 0xFFFE) return false;   // no Zip64
        QByteArray h;
        put16(h, 20), put16(h, 0x0800), put16(h, deflated ? 8 : 0), put16(h, 0), put16(h, 0x0021);   // UTF-8 names; 1980-01-01
        put32(h, crc32(data)), put32(h, quint32(z.size())), put32(h, quint32(data.size())), put16(h, quint16(n.size())), put16(h, 0);
        total_ += data.size();
        if (data.size() > kMaxEntry || total_ > kMaxUnpacked || count_ > kMaxFiles || f_->pos() + z.size() + central_.size() + 1024 > kMaxUnpacked) return false;
        const quint32 at = quint32(f_->pos());
        QByteArray c("PK\x01\x02", 4);
        put16(c, 20);
        c += h;
        put16(c, 0), put16(c, 0), put16(c, 0), put32(c, 0), put32(c, at);
        central_ += c + n;
        ++count_;
        return write(QByteArray("PK\x03\x04", 4) + h + n) && write(z);
    }
    bool finish() {
        const quint32 at = quint32(f_->pos());
        QByteArray e("PK\x05\x06", 4);
        put16(e, 0), put16(e, 0), put16(e, quint16(count_)), put16(e, quint16(count_)), put32(e, quint32(central_.size())), put32(e, at), put16(e, 0);
        return write(central_) && write(e);
    }

private:
    static void put16(QByteArray &b, quint16 v) { b += char(v & 0xFF), b += char(v >> 8); }
    static void put32(QByteArray &b, quint32 v) { put16(b, quint16(v & 0xFFFF)), put16(b, quint16(v >> 16)); }
    bool write(const QByteArray &b) { return f_->write(b) == b.size(); }
    QIODevice *f_;
    QByteArray central_;
    int count_ = 0;
    qint64 total_ = 0;
};

bool fail(QString *error, const QString &why) {
    if (error) *error = why;
    return false;
}

// a path inside the folder: relative, no "..", no drive, only names every system accepts
bool safePath(const QString &p) {
    if (p.isEmpty() || p.startsWith(QLatin1Char('/')) || p.contains(QLatin1Char('\\')) || p.contains(QLatin1Char(':'))) return false;
    for (const QString &part : p.split(QLatin1Char('/'))) {
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String("..") || part.size() > 200) return false;
        // every rule of safeName except its length: another version may have cut names elsewhere
        for (qsizetype k = 0; k < part.size(); k += 60)
            if (const QString piece = QLatin1Char('x') + part.mid(k, 60) + QLatin1Char('x'); safeName(piece) != piece) return false;   // characters
        if (part.endsWith(QLatin1Char('.')) || part.endsWith(QLatin1Char(' ')) || part.startsWith(QLatin1Char(' '))) return false;
        if (safeName(part.left(60)).startsWith(QLatin1Char('_')) && !part.startsWith(QLatin1Char('_'))) return false;   // CON, NUL ...
    }
    return true;
}

}  // namespace

QString safeName(const QString &name) {
    QString n;
    for (const QChar c : name.normalized(QString::NormalizationForm_C))
        n += c.unicode() < 32 || c.unicode() == 127 || QStringLiteral("<>:\"/\\|?*").contains(c) ? QLatin1Char('_') : c;
    if (n.size() > 78) {   // 80 with a "_" in front; keep the ending
        const int dot = n.lastIndexOf(QLatin1Char('.'));
        const QString ext = dot > 0 && n.size() - dot <= 12 ? n.mid(dot) : QString();
        n = n.left(78 - ext.size());
        if (n.back().isHighSurrogate()) n.chop(1);
        n += ext;
    }
    while (n.endsWith(QLatin1Char('.')) || n.endsWith(QLatin1Char(' '))) n.chop(1);
    while (n.startsWith(QLatin1Char(' '))) n.remove(0, 1);
    const QString stem = n.section(QLatin1Char('.'), 0, 0).trimmed().toUpper();
    static const QStringList reserved{"CON", "PRN", "AUX", "NUL"};
    if (reserved.contains(stem) || (stem.size() == 4 && (stem.startsWith(QLatin1String("COM")) || stem.startsWith(QLatin1String("LPT"))) && stem[3].isDigit()))
        n.prepend(QLatin1Char('_'));
    return n.isEmpty() ? QStringLiteral("_") : n;
}

// a write to out that failed (a file), else empty
static QString failedWrite(const QIODevice &out) {
    const auto *f = qobject_cast<const QFileDevice *>(&out);
    return f && f->error() != QFileDevice::NoError ? f->errorString() : QString();
}

bool packSample(const Material &m, QIODevice *device, QStringList *missing, QString *error, QStringList *notes) {
    QIODevice &out = *device;
    ZipWriter zip(&out);
    Material copy = m;
    int k = 0;
    QHash<QString, QPair<QString, QStringList>> done;   // a file with several rows goes in once
    for (Component &c : copy.components)
        for (Stage &s : c.stages)
            for (Specimen &sp : s.specimens)
                for (Measurement &x : sp.measurements) {
                    if (x.file.isEmpty() || copy.simulated) continue;   // the example's files are made up: nothing to look for or pack, the copy stays simulated
                    const QString source = QFileInfo(x.file).absoluteFilePath();
                    if (done.contains(source)) {
                        x.file = done[source].first, x.sidecars = done[source].second;
                        continue;
                    }
                    if (x.file.endsWith(QLatin1String(".oip"), Qt::CaseInsensitive)) {   // its data folder: hundreds of MB of pictures and maps, not needed for the results
                        if (notes) *notes << QStringLiteral("%1 is a whole AZtec project: every sample in it goes along, also those not in this table.%2")
                                                 .arg(QFileInfo(x.file).fileName(), x.sidecars.isEmpty() ? QString() : QStringLiteral(" Its pictures and element maps (the data folder) are left out."));
                        x.sidecars.clear();
                    }
                    // one folder per measurement: names stay as they are, and never collide
                    const QString dir = QStringLiteral("data/%1/").arg(++k, 3, 10, QLatin1Char('0'));
                    QStringList used;
                    QString broken;
                    const QString mainDir = QFileInfo(x.file).absolutePath() + QLatin1Char('/');
                    auto add = [&](QString &file) {
                        QFile f(file);
                        if (!QFileInfo(file).isFile() || !f.open(QIODevice::ReadOnly)) {
                            if (missing) *missing << file;
                            file = QFileInfo(file).fileName();   // the sender's folders are nobody else's business
                            return true;
                        }
                        QString n = safeName(QFileInfo(file).fileName()), sub;
                        if (const QString abs = QFileInfo(file).absoluteFilePath(); abs.startsWith(mainDir))   // e.g. an NMR experiment's pdata/1/
                            for (const QString &part : abs.mid(mainDir.size()).split(QLatin1Char('/')).mid(0, abs.mid(mainDir.size()).count(QLatin1Char('/')))) sub += safeName(part) + QLatin1Char('/');
                        for (int q = 2; used.contains((sub + n).toLower()); ++q) {   // two names alike after shortening
                            const QString tail = QStringLiteral("~%1").arg(q);
                            const int dot = int(n.lastIndexOf(QLatin1Char('.')));
                            QString stem = dot > 0 ? n.left(dot) : n;
                            const QString ext = dot > 0 && n.size() - dot <= 12 ? n.mid(dot) : QString();
                            if (ext.isEmpty()) stem = n;
                            stem = stem.section(QLatin1Char('~'), 0, 0).left(76 - int(ext.size() + tail.size()));
                            n = safeName(stem + tail + ext);
                        }
                        n = sub + n;
                        used << n.toLower();
                        if (f.size() > kMaxEntry) return false;
                        const qint64 size = f.size();
                        const QByteArray data = f.readAll();
                        if (data.size() != size || f.error() != QFileDevice::NoError) {
                            broken = QFileInfo(file).fileName();
                            return false;
                        }
                        if (!zip.add(dir + n, data)) return false;
                        file = dir + n;
                        return true;
                    };
                    bool ok = add(x.file);
                    for (QString &side : x.sidecars) ok = ok && add(side);
                    if (!broken.isEmpty()) return fail(error, QStringLiteral("%1 could not be read completely").arg(broken));
                    if (!ok) return fail(error, !failedWrite(out).isEmpty() ? failedWrite(out) : QStringLiteral("the data are too large for one file to send (at most 256 MB together, 128 MB each, 4000 files)"));
                    done[source] = qMakePair(x.file, x.sidecars);
                }
    for (int i = 0; i < copy.structures.size(); ++i) {   // the sample's own reference structures
        QFile f(copy.structures[i]);
        const QString n = QStringLiteral("structures/%1 %2").arg(i + 1).arg(safeName(QFileInfo(f).fileName()));
        if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxEntry) {
            if (missing) *missing << copy.structures[i];
            copy.structures[i] = QFileInfo(f).fileName();
        } else if (!zip.add(n, f.readAll())) return fail(error, QStringLiteral("the data are too large for one file to send"));
        else copy.structures[i] = n;
    }
    if (!zip.add(QLatin1String(kProject), QJsonDocument(toJson(copy, QString())).toJson(QJsonDocument::Indented)) || !zip.finish())
        return fail(error, !failedWrite(out).isEmpty() ? failedWrite(out) : QStringLiteral("the data are too large for one file to send (at most 256 MB together, 128 MB each, 4000 files)"));
    return true;
}

bool packSample(const Material &m, const QString &path, QStringList *missing, QString *error, QStringList *notes) {
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return fail(error, out.errorString());
    if (!packSample(m, &out, missing, error, notes)) return false;
    if (!out.commit()) return fail(error, out.errorString());
    return true;
}

QString unpackFolder(const QString &packed, const QString &fallbackDir) {
    const QFileInfo f(packed);
    const QString name = safeName(f.completeBaseName());
    const QFileInfo dir(f.absolutePath());
    // e-mail programs open attachments from a temporary folder that is emptied later
    const QString p = QDir::cleanPath(f.absoluteFilePath()) + QLatin1Char('/');
    const QString tmp = QDir::cleanPath(QDir::tempPath()) + QLatin1Char('/');
    const bool temporary = p.startsWith(tmp, Qt::CaseInsensitive) || p.contains(QLatin1String("/INetCache/"), Qt::CaseInsensitive);
    return (dir.isWritable() && !temporary ? f.absolutePath() : fallbackDir) + QLatin1Char('/') + name;
}

bool unpackSample(const QString &packed, const QString &folder, QString *project, QString *error) {
    xrd::ZipReader zip;
    if (!zip.open(packed, error)) return false;
    if (!zip.contains(QLatin1String(kProject))) return fail(error, QStringLiteral("not a LibreMaterials sample"));
    qint64 total = 0;
    QSet<QString> names;   // two names that differ in case only are one file on Windows
    for (const auto &e : zip.entries()) {
        if (e.name.endsWith(QLatin1Char('/'))) continue;
        if (!safePath(e.name)) return fail(error, QStringLiteral("it holds a file with a name that is not allowed: %1").arg(e.name));
        if (names.contains(e.name.toLower())) return fail(error, QStringLiteral("it holds two files with the same name: %1").arg(e.name));
        names << e.name.toLower();
        total += e.size;
        if (e.size < 0 || total > kMaxUnpacked) return fail(error, QStringLiteral("it unpacks to more than 256 MB"));
    }
    const QDir dir(folder);
    if (dir.exists() && !dir.isEmpty()) return fail(error, QStringLiteral("the folder %1 is not empty").arg(QDir::toNativeSeparators(folder)));
    QStringList written;
    auto undo = [&] {   // nothing half-unpacked stays behind; only files made here
        for (const QString &f : written) QFile::remove(f);
        for (const QString &f : written) QDir().rmpath(QFileInfo(f).absolutePath());
        return false;
    };
    for (const auto &e : zip.entries()) {
        if (e.name.endsWith(QLatin1Char('/')) || e.name == QLatin1String(kProject)) continue;   // the project last, after its check
        QByteArray data;
        if (!zip.read(e.name, &data, error)) return undo();
        const QString to = dir.filePath(e.name);
        if (!QDir().mkpath(QFileInfo(to).absolutePath())) return fail(error, QStringLiteral("the folder %1 could not be made").arg(QDir::toNativeSeparators(QFileInfo(to).absolutePath())));
        QFile f(to);
        if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return fail(error, QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(to), f.errorString())), undo();
        written << to;
        if (f.write(data) != data.size() || !f.flush()) return fail(error, QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(to), f.errorString())), undo();
    }
    // the project may only name files that came with it: nothing else on this computer
    QByteArray json;
    if (!zip.read(QLatin1String(kProject), &json, error)) return undo();
    const QJsonDocument doc = QJsonDocument::fromJson(json);   // (duplicate keys and integers beyond 2^53 are not kept: see loadProject)
    if (!doc.isObject()) return fail(error, QStringLiteral("its project is damaged")), undo();
    QDir().mkpath(folder);
    Material m = fromJson(doc.object(), QString());
    const QStringList inside = zip.names();
    auto only = [&](QString &file) {
        if (file.isEmpty()) return;
        const QString clean = QDir::cleanPath(QString(file).replace(QLatin1Char('\\'), QLatin1Char('/')));   // "./structures/ref.cif"
        if (inside.contains(clean) && safePath(clean)) { file = clean; return; }
        for (const QString &n : inside)
            if (n.compare(clean, Qt::CaseInsensitive) == 0 && safePath(n)) { file = n; return; }   // (the archive's own spelling)
        file = safeName(QFileInfo(clean).fileName());
    };
    for (Component &c : m.components)
        for (Stage &s : c.stages)
            for (Specimen &sp : s.specimens)
                for (Measurement &x : sp.measurements) {
                    if (m.simulated) continue;   // the example's made-up names stay as they are
                    only(x.file);
                    for (QString &side : x.sidecars) only(side);
                }
    for (QString &f : m.structures) only(f);   // the sample's reference structures too
    QSaveFile clean(dir.filePath(QLatin1String(kProject)));
    const QByteArray text = QJsonDocument(toJson(m, QString())).toJson(QJsonDocument::Indented);
    if (!clean.open(QIODevice::WriteOnly) || clean.write(text) != text.size() || !clean.commit()) return fail(error, clean.errorString()), undo();
    if (project) *project = dir.filePath(QLatin1String(kProject));
    return true;
}

}  // namespace lm
