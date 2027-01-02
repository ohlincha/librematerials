#include "gui/remote.h"

#include "core/combine.h"
#include "core/presets.h"
#include "gui/analyse.h"
#include "gui/flowchart.h"
#include "gui/importdialog.h"
#include "gui/mainwindow.h"
#include "gui/remoteclient.h"
#include "link/codlink.h"

#include <QLocalServer>
#include <QThread>
#include <QtWidgets>
#include <QDeadlineTimer>
#include <QRandomGenerator>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <string>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
namespace {
// the umask, read once when the program starts (before any thread): changing it later, even for a moment, would affect
// files other threads create meanwhile
const mode_t kUmask = [] { const mode_t m = ::umask(0); ::umask(m); return m; }();
}
#endif

using namespace lm;

namespace {
QString u(const char *t) { return QString::fromUtf8(t); }
QJsonArray list(const QStringList &l) { return QJsonArray::fromStringList(l); }
QJsonObject ok(QJsonObject o = {}) { o[u("ok")] = true; return o; }
QJsonObject no(const QString &why, const QStringList &choices = {}) {
    QJsonObject o{{u("ok"), false}, {u("error"), why}};
    if (!choices.isEmpty()) o[u("choices")] = list(choices);
    return o;
}
QString plain(const QString &t) { return (Qt::mightBeRichText(t) ? QTextDocumentFragment::fromHtml(t).toPlainText() : t).trimmed(); }
void name(QObject *o, const char *commands) { if (o) o->setProperty("commands", u(commands)); }
int find(const QStringList &n, const QString &what) {   // the whole name first, then the only one that begins so
    int hit = -1;
    for (int i = 0; i < n.size(); ++i) if (!n[i].compare(what, Qt::CaseInsensitive)) return i;
    for (int i = 0; i < n.size(); ++i) if (!what.isEmpty() && n[i].startsWith(what, Qt::CaseInsensitive)) { if (hit >= 0) return -1; hit = i; }
    return hit;
}
// NAME=VALUE arguments out of a, into m (known names only); the rest stays in a. Empty: done
QJsonObject keys(QStringList *a, const QStringList &known, QMap<QString, QString> *m) {
    for (int i = 0; i < a->size();) {
        const QString x = a->at(i), k = x.section('=', 0, 0).toLower();
        if (!x.contains('=') || k.contains(' ')) { ++i; continue; }
        if (!known.contains(k)) {
            QStringList show;
            for (const QString &n : known) show << n + '=';
            return no(u("Not known: ") + x, show);
        }
        (*m)[k] = x.section('=', 1).trimmed();
        a->removeAt(i);
    }
    return {};
}
QJsonObject tableObject(const QTableWidget *t) {   // as shown: one line of the header per column
    QStringList head;
    QJsonArray rows;
    for (int j = 0; j < t->columnCount(); ++j) head << (t->horizontalHeaderItem(j) ? t->horizontalHeaderItem(j)->text().replace('\n', ' ') : QString());
    QString text = head.join('\t') + '\n';
    for (int i = 0; i < t->rowCount(); ++i) {
        QStringList c;
        for (int j = 0; j < t->columnCount(); ++j) c << (t->item(i, j) ? t->item(i, j)->text().replace('\n', u(", ")) : QString());
        rows << list(c), text += c.join('\t') + '\n';
    }
    return {{u("columns"), list(head)}, {u("rows"), rows}, {u("text"), text}};
}
const QStringList kViews{u("data"), u("compounds"), u("compare")};
QStringList techniqueNames() {
    QStringList n;
    for (int t = 0; t <= int(Technique::Other); ++t) n << techniqueName(Technique(t));
    return n;
}
}  // namespace

QString Remote::path(const QString &p) const { return p.isEmpty() ? p : QDir::cleanPath(QDir(cwd_.isEmpty() ? QDir::currentPath() : cwd_).absoluteFilePath(p)); }
void Remote::add(const char *n, const char *args, const char *help, const char *example, Run run) { commands_ << Command{u(n), u(args), u(help), u(example), std::move(run)}; }

QJsonObject Remote::state() const {
    const MainWindow &w = *w_;
    const QWidget *d = QApplication::activeModalWidget();
    QJsonObject o{{u("file"), w.m_path}, {u("example"), w.m_example}, {u("unsaved"), w.m_dirty}, {u("status"), w.m_status->text()}, {u("dialog"), d ? d->windowTitle() : QString()},
                  {u("references_folder"), xrdReferenceFolder()}};
    if (quitting_) o[u("closing")] = true;
    if (!quitWhy_.isEmpty()) o[u("quit")] = quitWhy_;
    if (search_ && search_->isVisible()) {
        const auto *t = search_->findChild<QTableWidget *>();
        const auto *l = search_->findChild<QLabel *>();
        o[u("search")] = QJsonObject{{u("message"), l ? l->text() : QString()}, {u("found"), t ? t->rowCount() : 0}};
    }
    if (w.m_material.components.isEmpty()) return o[u("sample")] = QString(), o;
    if (!w.m_material.notShown.isEmpty()) o[u("not_shown")] = list(w.m_material.notShown);   // a newer version's entries: kept and saved unchanged
    o[u("sample")] = w.m_material.name, o[u("kind")] = w.m_kind->text(), o[u("chemistry")] = w.m_material.chemistry, o[u("expected_composition")] = w.m_material.composition;
    o[u("view")] = kViews.value(w.m_pages->currentIndex());
    o[u("sample_structures")] = list(w.m_material.structures);
    QStringList comps;
    for (const Component &c : w.m_material.components) comps << c.name;
    o[u("parts")] = list(comps), o[u("part")] = comps.value(w.m_component);
    const Component &c = w.m_material.components[std::min(w.m_component, int(w.m_material.components.size()) - 1)];
    QJsonArray samples;
    for (int k = 0; k < c.stages.size(); ++k) {
        const Stage &s = c.stages[k];
        int n = 0;
        for (const Specimen &sp : s.specimens) n += int(sp.measurements.size());
        QStringList with;
        for (int m : s.mixedWith) with << c.stages.value(m).name;
        samples << QJsonObject{{u("number"), k + 1}, {u("name"), s.name}, {u("from"), s.parent >= 0 ? c.stages.value(s.parent).name : QString()}, {u("and"), list(with)},
                               {u("done"), s.treatment}, {u("measurements"), n}};
    }
    o[u("samples")] = samples, o[u("sample_shown")] = c.stages.value(w.m_stage).name;
    return o;
}

QJsonObject Remote::target(QStringList a, const QString &cmd, const QStringList &ends, QString *file, bool *replace_) const {
    const bool replace = a.removeAll(u("--replace"));
    *replace_ = replace;
    const QString f = path(a.join(' '));
    if (!ends.contains(QFileInfo(f).suffix().toLower())) {
        QStringList c;
        for (const QString &e : ends) c << cmd + u(" FILE.") + e;
        return no(u("A file name that ends in .") + ends.join(u(" or .")), c);
    }
    if (QFileInfo(f).isDir()) return no(u("This is a folder: ") + f);
    if (QFileInfo(f).isSymLink()) return no(u("This is a link to another file: ") + f + u(". Give the file itself."));
    if (!replace && QFileInfo::exists(f)) return no(u("%1 exists. Replace it?").arg(f), {cmd + ' ' + f + u(" --replace")});
    *file = f;
    return {};
}

#ifndef Q_OS_WIN
static bool writeAll(int fd, const QByteArray &data) {
    for (qsizetype at = 0; at < data.size();) {
        const ssize_t n = ::write(fd, data.constData() + at, size_t(data.size() - at));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        at += n;
    }
    return ::fsync(fd) == 0;
}
#endif

// The data go into a file made new beside f (never through a link: O_EXCL | O_NOFOLLOW), written through the descriptor it
// was made with, and that file is then put at f's name. replace: rename(2), which replaces a link at f, never follows it.
// Else link(2), which fails when the name is taken (also by a link); where there are no hard links (a FAT stick) the data
// are written into f made new (O_EXCL: also refused when a link is there).
// In a folder others may write to, another program could put its own file at the temporary name before it is moved: after
// the move the file at f must be the very file written (same device and inode; on Windows same volume and file index),
// else nothing is removed and the answer says so.
bool Remote::place(const QString &f, bool replace, const QByteArray &data, QString *why) {
    const QFileInfo fi(f);
    const QString stem = fi.absolutePath() + u("/.") + fi.fileName() + QLatin1Char('.');
    const auto exists = [&] { *why = u("%1 exists. Replace it?").arg(f); return false; };
    const auto changed = [&] { *why = u("Not written: the file was changed by another program"); return false; };
#ifdef Q_OS_WIN
    // MoveFileEx puts the file made here at the name; with REPLACE_EXISTING a link there is replaced itself, not its target.
    // The file is made with our own handle (CREATE_NEW: never an existing name) and that handle is closed before the move:
    // Qt's QTemporaryFile keeps its handle open without FILE_SHARE_DELETE, and MoveFileEx then fails
    const std::wstring to = QDir::toNativeSeparators(f).toStdWString();
    std::wstring at;
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 100 && h == INVALID_HANDLE_VALUE; ++i) {
        at = QDir::toNativeSeparators(stem + QString::number(QRandomGenerator::global()->generate64(), 36)).toStdWString();
        h = CreateFileW(at.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS) break;
    }
    if (h == INVALID_HANDLE_VALUE) return *why = u("Not written: ") + f, false;
    bool written = true;
    for (qsizetype done = 0; written && done < data.size();) {
        DWORD n = 0;
        const DWORD part = DWORD(std::min<qsizetype>(data.size() - done, 1 << 24));
        written = WriteFile(h, data.constData() + done, part, &n, nullptr) && n > 0;
        done += n;
    }
    written = written && FlushFileBuffers(h);
    BY_HANDLE_FILE_INFORMATION mine{};   // which file it is: compared with the one at the name after the move
    written = written && GetFileInformationByHandle(h, &mine);
    written = CloseHandle(h) && written;   // closed before the move, also when writing failed
    if (!written) { DeleteFileW(at.c_str()); return *why = u("Not written: ") + f, false; }
    if (MoveFileExW(at.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0))) {
        // the name itself (a link there is not followed), opened for its attributes only: no other program is kept out
        const HANDLE t = CreateFileW(to.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        BY_HANDLE_FILE_INFORMATION now{};
        const bool same = t != INVALID_HANDLE_VALUE && GetFileInformationByHandle(t, &now) && now.dwVolumeSerialNumber == mine.dwVolumeSerialNumber &&
                          now.nFileIndexHigh == mine.nFileIndexHigh && now.nFileIndexLow == mine.nFileIndexLow;
        if (t != INVALID_HANDLE_VALUE) CloseHandle(t);
        return same || changed();
    }
    const DWORD e = GetLastError();
    DeleteFileW(at.c_str());
    if (!replace && (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS)) return exists();
    *why = u("Not written: ") + f;
    return false;
#else
    // is the file at the name p still the one open as s (compared by device and inode; a link at p is not followed)?
    const auto same = [](const QByteArray &p, const struct stat &s) { struct stat now; return ::lstat(p.constData(), &now) == 0 && now.st_dev == s.st_dev && now.st_ino == s.st_ino; };
    QByteArray at;
    int fd = -1;
    for (int i = 0; i < 100 && fd < 0; ++i) {
        at = QFile::encodeName(stem + QString::number(QRandomGenerator::global()->generate64(), 36));
        fd = ::open(at.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);   // nobody else reads it while written
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd < 0) return *why = QString::fromLocal8Bit(std::strerror(errno)), false;
    struct stat mine;   // the file written: kept open until it is known to be at f
    if (::fstat(fd, &mine) != 0) { const int e = errno; ::close(fd), ::unlink(at.constData()); return *why = QString::fromLocal8Bit(std::strerror(e)), false; }
    const QByteArray to = QFile::encodeName(f);
    // the mode it gets: that of the file replaced (a private file stays private), else the usual one (0666 less the umask)
    mode_t mode = 0;
    struct stat old;
    if (replace && ::lstat(to.constData(), &old) == 0 && S_ISREG(old.st_mode)) mode = old.st_mode & 07777;
    else mode = 0666 & ~kUmask;
    // a drive without modes (FAT, exFAT, some network drives) refuses fchmod: the file is written all the same
    const auto modeSet = [&] { return ::fchmod(fd, mode) == 0 || errno == EPERM || errno == EOPNOTSUPP || errno == ENOTSUP || errno == ENOSYS; };
    const bool written = writeAll(fd, data) && modeSet();
    bool done = false;
    int err = 0;
    if (written) {
        done = (replace ? ::rename(at.constData(), to.constData()) : ::link(at.constData(), to.constData())) == 0;
        err = errno;
    }
    if (done) {
        const bool ours = same(to, mine);
        if (!replace && same(at, mine)) ::unlink(at.constData());   // the second name, only while it is still the file written (renamed: gone already)
        ::close(fd);
        return ours || changed();   // another file at f: it is left as it is, and so is the temporary name
    }
    if (same(at, mine)) ::unlink(at.constData());   // only the file written, never one put there by another program
    ::close(fd);
    if (!written) return *why = u("Not written: ") + f, false;
    if (err == EEXIST) return exists();
    if (replace) return *why = QString::fromLocal8Bit(std::strerror(err)), false;
    // only where the drive has no hard links; any other failure of link(2) is said as it is
    if (err != EPERM && err != ENOTSUP && err != EOPNOTSUPP && err != ENOSYS && err != EXDEV && err != EMLINK) return *why = QString::fromLocal8Bit(std::strerror(err)), false;
    const int out = ::open(to.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
    if (out < 0) return errno == EEXIST ? exists() : (*why = QString::fromLocal8Bit(std::strerror(errno)), false);
    struct stat made;
    const bool known = ::fstat(out, &made) == 0;
    done = known && writeAll(out, data);
    // a failed write: f removed only while it is still the file made here (another program may have put its own there)
    if (!done && known && same(to, made)) ::unlink(to.constData());
    const bool ours = done && same(to, made);
    ::close(out);
    if (!done) return *why = u("Not written: ") + f, false;
    return ours || changed();
#endif
}

QJsonObject Remote::unsaved(const QString &cmd) const {
    if (!w_->m_dirty) return {};
    return no(u("%1 has unsaved changes. Save them first, or discard them?").arg(w_->m_material.name), {u("save"), u("save FILE.lmproj"), cmd + u(" --discard")});
}

QTableWidget *Remote::shownTable() const {
    const int p = w_->m_pages->currentIndex();
    return p == MainWindow::Table ? w_->m_table : p == MainWindow::Compounds ? w_->m_grid : w_->m_history;
}

QJsonObject Remote::row(const QString &n, int *r) const {
    if (w_->m_material.components.isEmpty()) return no(u("No sample is open."), {u("open FILE"), u("open example"), u("new NAME")});
    const QTableWidget *t = shownTable();
    bool good = false;
    *r = n.toInt(&good) - 1;
    if (!good || *r < 0 || *r >= t->rowCount()) return no(t->rowCount() ? u("A row from 1 to %1").arg(t->rowCount()) : u("The table is empty."), {u("table")});
    return {};
}

QJsonObject Remote::evidence() const {
    return {{u("panel"), w_->m_rightTitle->text()}, {u("text"), w_->m_evidence->toPlainText()}};
}

Remote::Remote(MainWindow *w) : QObject(w), w_(w) {
    qApp->installEventFilter(this);
    add("help", "[COMMAND | page instructions|methods | about]", "All commands; or a page of the Help menu", "help page instructions", [this](const QStringList &a) {
        if (a.value(0) == u("about"))
            return ok({{u("text"), u("LibreMaterials %1. One sample's evidence across techniques. Analysis only. C. André Ohlin, Umeå University").arg(u(LIBREMATERIALS_VERSION))}});
        if (a.value(0) == u("page")) {
            const QStringList p{u("instructions"), u("methods")};
            const int k = find(p, a.value(1));
            if (k < 0) return no(u("Which page?"), p);
            QFile f(u(":/help/%1.html").arg(p[k]));
            return f.open(QIODevice::ReadOnly) ? ok({{u("text"), plain(QString::fromUtf8(f.readAll()))}}) : no(u("The page is missing."));
        }
        QJsonArray all;
        for (const Command &c : commands_)
            if (a.isEmpty() || c.name == a[0]) all << QJsonObject{{u("command"), c.name}, {u("arguments"), c.args}, {u("help"), c.help}, {u("example"), u("librematerials-cli --remote ") + c.example}};
        return all.isEmpty() ? no(u("No command ") + a[0], {u("help")}) : ok({{u("commands"), all}});
    });
    add("state", "", "The sample, its samples made from it, the page shown, unsaved changes, the open dialog", "state", [this](const QStringList &) { return ok(state()); });
    addSample();
    addTable();
    add("view", "data|compounds|compare", "The page: the measurements, what they say per compound, every sample side by side", "view compounds", [this](const QStringList &a) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."), {u("open FILE"), u("open example")});
        const int k = find(kViews, a.value(0));
        if (k < 0) return no(u("Which page?"), kViews);
        QPushButton *b = k == 0 ? w_->m_viewTable : k == 1 ? w_->m_viewStage : w_->m_viewHistory;
        if (b->isHidden()) return no(u("Compare needs a second sample: made NAME"), {u("made NAME")});
        b->click();
        return ok(state());
    });
    add("sample", "[NAME | NUMBER]", "The sample shown (a box of the flow chart); without a name: the list", "sample 2", [this](const QStringList &a) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."), {u("open FILE"), u("open example")});
        const auto &stages = w_->m_material.components[w_->m_component].stages;
        QStringList n;
        for (const Stage &s : stages) n << s.name;
        if (a.isEmpty()) return ok(state());
        bool num = false;
        int k = a.join(' ').toInt(&num) - 1;
        if (!num) k = find(n, a.join(' '));
        if (k < 0 || k >= n.size()) return no(u("Which sample?"), n);
        emit w_->m_chart->clicked(k);
        return ok(state());
    });
    add("part", "NAME | NUMBER", "The part of a cell shown (the box above the flow chart, when there are several)", "part cathode", [this](const QStringList &a) {
        QStringList n;
        for (const Component &c : w_->m_material.components) n << c.name;
        if (n.size() < 2) return no(u("This sample has one part only."));
        bool num = false;
        int k = a.join(' ').toInt(&num) - 1;
        if (!num) k = find(n, a.join(' '));
        if (k < 0 || k >= n.size()) return no(u("Which part?"), n);
        w_->m_componentBox->setCurrentIndex(k);
        emit w_->m_componentBox->activated(k);
        return ok(state());
    });
    add("table", "", "The table on the page shown: columns and rows, as in the window", "table", [this](const QStringList &) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."), {u("open FILE"), u("open example")});
        QJsonObject o = tableObject(shownTable());
        o[u("page")] = kViews.value(w_->m_pages->currentIndex());
        if (w_->m_pages->currentIndex() == MainWindow::Table && w_->m_more->isVisible() && !w_->m_showQuiet) o[u("hidden")] = w_->m_more->text();
        if (w_->m_pages->currentIndex() == MainWindow::Compounds) {
            QStringList q;
            for (QLabel *l : w_->m_questions->findChildren<QLabel *>()) q << plain(l->text());
            o[u("questions")] = list(q);
        }
        return ok(o);
    });
    add("select", "ROW [COLUMN]", "Selects a cell of the table shown (from 1); the panel at the right explains it", "select 2", [this](const QStringList &a) {
        int r = 0;
        if (const auto e = row(a.value(0), &r); !e.isEmpty()) return e;
        QTableWidget *t = shownTable();
        bool good = true;
        const int c = a.size() > 1 ? a[1].toInt(&good) - 1 : (t == w_->m_history && w_->m_histTurned ? 0 : 1);
        if (!good || c < 0 || c >= t->columnCount()) return no(u("A column from 1 to %1").arg(t->columnCount()));
        t->setCurrentCell(r, c);
        return ok(evidence());
    });
    add("evidence", "", "The text of the panel at the right", "evidence", [this](const QStringList &) { return ok(evidence()); });
    add("results", "", "What all methods together say about the sample shown: compounds, amounts, conditions (as Export results)", "results", [this](const QStringList &) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."), {u("open FILE"), u("open example")});
        return ok(w_->resultsObject());
    });
    addReferences();
    add("theme", "light|dark|system", "Settings ▸ Appearance", "theme light", [this](const QStringList &a) {
        const QStringList n{u("light"), u("dark"), u("system")}, text{u("Light"), u("Dark"), u("Same as the desktop")};
        const int k = find(n, a.value(0));
        if (k < 0) return no(u("Which?"), n);
        for (QMenu *m : w_->m_settingsMenu->findChildren<QMenu *>())
            for (QAction *x : m->actions())
                if (x->text().remove('&') == text[k]) return x->trigger(), ok({{u("theme"), n[k]}});
        return no(u("No Appearance menu."));
    });
    add("close", "", "Closes the dialog or the search window that is open", "close", [this](const QStringList &) {
        if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) return d->reject(), ok(state());
        if (search_ && search_->isVisible()) return search_->reject(), ok(state());
        return no(u("No dialog is open."));
    });
    add("picture", "FILE.png [--replace]", "A picture of the window in front", "picture window.png", [this](const QStringList &a) {
        QString f, why;
        bool replace = false;
        if (const auto e = target(a, u("picture"), {u("png")}, &f, &replace); !e.isEmpty()) return e;
        QWidget *t = QApplication::activeModalWidget();
        if (!t) t = search_ && search_->isVisible() ? static_cast<QWidget *>(search_.data()) : static_cast<QWidget *>(w_);
        const QPixmap pic = t->grab();
        QByteArray png;
        QBuffer buffer(&png);
        const bool done = buffer.open(QIODevice::WriteOnly) && pic.save(&buffer, "PNG") && place(f, replace, png, &why);
        return done ? ok({{u("file"), f}}) : no(why.isEmpty() ? u("Not saved: ") + f : why, why.endsWith('?') ? QStringList{u("picture ") + f + u(" --replace")} : QStringList());
    });
    add("quit", "[--discard]", "Closes the program; --discard: without saving the changes", "quit", [this](const QStringList &a) {
        const bool discard = a.contains(u("--discard"));
        if (!discard) if (const auto e = unsaved(u("quit")); !e.isEmpty()) return e;
        // the answer first ("closing"), then the window. Meanwhile every command but state and help is refused; dropped when a
        // dialog opened or the sample changed in the window: state says why ("quit")
        quitting_ = true, quitWhy_.clear();
        QTimer::singleShot(100, this, [this, discard, rev = w_->m_revision] {
            // closing stays set while the program ends; only a close that did not happen takes it back
            if (QApplication::activeModalWidget() || busy()) quitWhy_ = u("Not closed: a dialog was open.");
            else if (w_->m_revision != rev) quitWhy_ = u("Not closed: the sample was changed after quit was asked.");
            else if (w_->m_dirty && !discard) quitWhy_ = u("Not closed: unsaved changes.");
            if (!quitWhy_.isEmpty()) { quitting_ = false; return; }
            const bool was = w_->m_dirty;
            w_->m_dirty = false;
            if (!w_->close()) quitting_ = false, w_->m_dirty = was, quitWhy_ = u("Not closed.");   // the unsaved mark stays when the window stays
        });
        return ok({{u("closing"), true}});
    });
}

void Remote::addSample() {
    add("open", "FILE.lmproj | FILE.lmsample [--continue | --new-copy] | example [--discard]",
        "Opens a project, or a sample sent as one file (unpacked into Documents/LibreMaterials); example: the simulated example sample", "open example", [this](QStringList a) {
        const bool discard = a.removeAll(u("--discard")), cont = a.removeAll(u("--continue")), fresh = a.removeAll(u("--new-copy"));
        const QString f = path(a.join(' '));
        if (a != QStringList{u("example")} && !QFileInfo(f).isFile()) return no(a.isEmpty() ? u("Which file?") : u("No such file: ") + f, {u("open FILE"), u("open example")});
        if (!discard) if (const auto e = unsaved(u("open ") + a.join(' ')); !e.isEmpty()) return e;
        if (a == QStringList{u("example")}) return w_->m_dirty = false, w_->showExample(), ok(state());
        const QString before = f.endsWith(u(".lmsample"), Qt::CaseInsensitive) ? w_->openedBefore(f) : QString();
        if (!before.isEmpty() && !cont && !fresh)
            return no(u("%1 was opened before, in %2. Continue with that copy, or open a new copy?").arg(QFileInfo(f).fileName(), QDir::toNativeSeparators(before)),
                      {u("open ") + f + u(" --continue"), u("open ") + f + u(" --new-copy")});
        // the unsaved mark goes only with a sample opened (setMaterial): a file that cannot be read leaves it
        return w_->openAny(f, cont ? 1 : fresh ? 2 : 0) ? ok(state()) : no(u("Not opened: ") + f);
    });
    QStringList chem;
    for (const Preset &p : presets()) chem << p.chemistry;
    const auto chemistry = [chem](const QString &t, QString *out) {
        if (t.isEmpty() || t == u("none")) return out->clear(), QJsonObject();
        const int k = find(chem, t);
        if (k < 0) return no(u("chemistry: one of these, or none"), chem);
        return *out = chem[k], QJsonObject();
    };
    add("new", "NAME [chemistry=CHEM] [--discard]", "A new sample (File ▸ New sample); its measurements come with add", "new \"LFP powder\" chemistry=LFP", [this, chemistry](QStringList a) {
        QMap<QString, QString> m;
        const bool discard = a.removeAll(u("--discard"));
        if (const auto e = keys(&a, {u("chemistry")}, &m); !e.isEmpty()) return e;
        const QString n = a.join(' ').trimmed();
        if (n.isEmpty()) return no(u("Which name?"), {u("new NAME")});
        QString c;
        if (const auto e = chemistry(m.value(u("chemistry")), &c); !e.isEmpty()) return e;
        if (!discard) if (const auto e = unsaved(u("new ") + n); !e.isEmpty()) return e;
        w_->m_dirty = false;
        w_->startSample(n, c);
        return ok(state());
    });
    add("import", "FOLDER [name=NAME] [chemistry=CHEM] [part=NAME] [--discard]",
        "A new sample from a folder (File ▸ New sample from a folder): every file with its suggested method and sample; correct them after with method and move",
        "import data/batch1 name=\"batch 1\"", [this, chemistry](QStringList a) {
        QMap<QString, QString> m;
        const bool discard = a.removeAll(u("--discard"));
        if (const auto e = keys(&a, {u("name"), u("chemistry"), u("part")}, &m); !e.isEmpty()) return e;
        const QString folder = path(a.join(' '));
        if (!QFileInfo(folder).isDir()) return no(a.isEmpty() ? u("Which folder?") : u("No such folder: ") + folder, {u("import FOLDER")});
        if (!discard) if (const auto e = unsaved(u("import ") + a.join(' ')); !e.isEmpty()) return e;
        ImportDialog d(folder, w_);   // as the dialog suggests it, not shown
        const QVector<ImportRow> rows = d.rows();
        if (rows.isEmpty()) return no(u("No files in ") + folder);
        QString c = d.chemistry();
        if (m.contains(u("chemistry"))) if (const auto e = chemistry(m[u("chemistry")], &c); !e.isEmpty()) return e;
        w_->m_part = m.value(u("part")), w_->m_parts.clear();
        w_->m_dirty = false;
        w_->importRows(folder, rows, m.value(u("name"), d.name()), c);
        QJsonObject o = state();
        if (!w_->m_parts.isEmpty()) o[u("file_holds_samples")] = list(w_->m_parts);
        return ok(o);
    });
    add("save", "[FILE.lmproj] [--replace]", "Saves the project; with a name: Save as", "save study.lmproj", [this](const QStringList &a) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."));
        QString f = w_->m_path;
        if (!a.isEmpty() || f.isEmpty()) {
            if (a.isEmpty()) return no(u("Not saved before: which file?"), {u("save FILE.lmproj")});
            bool replace = false;
            if (const auto e = target(a, u("save"), {u("lmproj")}, &f, &replace); !e.isEmpty()) return e;
            QString why;
            if (!w_->saveTo(f, [&](const QByteArray &d) { return place(f, replace, d, &why); })) {   // not saved where it was asked: still unsaved
                return no(why.isEmpty() ? u("Not saved: ") + f : why, why.endsWith('?') ? QStringList{u("save ") + f + u(" --replace")} : QStringList());
            }
            return ok(state());
        }
        QString why;   // over the project's own file: atomically, never through a link, its mode kept
        return w_->saveTo(f, [&](const QByteArray &d) { return place(f, true, d, &why); }) ? ok(state()) : no(why.isEmpty() ? u("Not saved: ") + f : why);
    });
    add("composition", "[TEXT | none]", "The expected composition, weight % (File ▸ Expected composition)", "composition LiFePO4 90, PVDF 5, C 5", [this](const QStringList &a) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."));
        if (!a.isEmpty()) {
            const QString t = a == QStringList{u("none")} ? QString() : a.join(' ').trimmed();
            QVector<Part> parts;
            QString why;
            if (!t.isEmpty() && !parseComposition(t, &parts, &why)) return no(why, {u("composition LiFePO4 90, PVDF 5, C 5")});
            w_->m_material.composition = t;
            w_->changed();
            w_->showStage(w_->m_component, w_->m_stage);
        }
        return ok({{u("expected_composition"), w_->m_material.composition}});
    });
    add("export", "FILE.json|FILE.txt [--replace]", "The result of the sample shown (File ▸ Export results)", "export result.json", [this](const QStringList &a) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."));
        QString f, why;
        bool replace = false;
        if (const auto e = target(a, u("export"), {u("json"), u("txt")}, &f, &replace); !e.isEmpty()) return e;
        if (w_->exportResults(f, [&](const QByteArray &d) { return place(f, replace, d, &why); })) return ok({{u("file"), f}});
        return no(why.isEmpty() ? u("The file could not be written: ") + f : why, why.endsWith('?') ? QStringList{u("export ") + f + u(" --replace")} : QStringList());
    });
    add("send", "FILE.lmsample [--replace]", "The sample and all its data in one file (File ▸ Make a copy to send)", "send batch1.lmsample", [this](const QStringList &a) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."));
        QString f, why;
        bool replace = false;
        if (const auto e = target(a, u("send"), {u("lmsample")}, &f, &replace); !e.isEmpty()) return e;
        if (w_->sendCopy(f, [&](const QByteArray &d) { return place(f, replace, d, &why); })) return ok({{u("file"), f}, {u("status"), w_->m_status->text()}});
        return no(why.isEmpty() ? u("Not made: ") + f : why, why.endsWith('?') ? QStringList{u("send ") + f + u(" --replace")} : QStringList());
    });
    add("analyse", "", "Analyses every file again (File ▸ Analyse everything again); what was typed stays", "analyse", [this](const QStringList &) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."));
        if (w_->m_example) return no(u("The example is simulated: it has no files to analyse again."));
        w_->analyseAgain();
        return ok(state());
    });
    add("made", "NAME [done=TEXT] [with=TEXT] [and=SAMPLE;SAMPLE]", "A new sample made from the one shown (Made something from this…): what was done, mixed with what, and with which other samples",
        "made \"dried\" done=\"dried at 80 °C, 12 h\"", [this](QStringList a) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."));
        QMap<QString, QString> m;
        if (const auto e = keys(&a, {u("done"), u("with"), u("and")}, &m); !e.isEmpty()) return e;
        const QString n = a.join(' ').trimmed();
        if (n.isEmpty()) return no(u("Which name?"), {u("made NAME")});
        const auto &stages = w_->m_material.components[w_->m_component].stages;
        QStringList names;
        for (const Stage &s : stages) names << s.name;
        QVector<int> others;
        for (const QString &x : m.value(u("and")).split(';', Qt::SkipEmptyParts)) {
            bool num = false;
            int k = x.trimmed().toInt(&num) - 1;
            if (!num) k = find(names, x.trimmed());
            if (k < 0 || k >= names.size() || k == w_->m_stage) return no(u("and: other samples, by name or number, separated by ;"), names);
            others << k;
        }
        w_->addMadeFrom(n, m.value(u("done")), m.value(u("with")), others);
        return ok(state());
    });
    add("edit", "[name=TEXT] [done=TEXT] [parameters=\"NAME: VALUE; …\"] [specimen=N] [specimen_name=TEXT] [prep=A, B] [recipe=TEXT]",
        "The sample shown (Edit…): its name, what was done, parameters; a specimen's name, preparation and recipe (specimen 1 unless given); without arguments: as it is",
        "edit done=\"heated in air\" parameters=\"temperature: 350 °C; time: 2 h\"", [this](QStringList a) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."));
        QMap<QString, QString> m;
        if (const auto e = keys(&a, {u("name"), u("done"), u("parameters"), u("specimen"), u("specimen_name"), u("prep"), u("recipe")}, &m); !e.isEmpty()) return e;
        if (!a.isEmpty()) return no(u("Not known: ") + a.join(' '), {u("edit name=TEXT"), u("edit done=TEXT")});
        Stage &st = w_->m_material.components[w_->m_component].stages[w_->m_stage];
        bool num = true;
        const int sp = m.contains(u("specimen")) ? m[u("specimen")].toInt(&num) - 1 : 0;
        if (!num || sp < 0 || sp >= std::max(1, int(st.specimens.size()))) return no(u("specimen: 1 to %1").arg(st.specimens.size()));
        if (!m.isEmpty()) {
            if (!m.value(u("name")).isEmpty()) st.name = m[u("name")];
            if (m.contains(u("done"))) st.treatment = m[u("done")];
            if (m.contains(u("parameters"))) {
                st.parameters.clear();
                for (const QString &line : m[u("parameters")].split(QRegularExpression(u("[;\\n]")), Qt::SkipEmptyParts)) {
                    const int k = line.indexOf(':');
                    if (!line.trimmed().isEmpty()) st.parameters << (k > 0 ? Field{line.left(k).trimmed(), line.mid(k + 1).trimmed()} : Field{line.trimmed(), kNotStated});
                }
            }
            if (st.specimens.isEmpty() && (m.contains(u("specimen_name")) || m.contains(u("prep")) || m.contains(u("recipe")))) st.specimens << Specimen{u("specimen"), {}, {}, {}};
            if (sp < st.specimens.size()) {
                Specimen &s = st.specimens[sp];
                if (m.contains(u("specimen_name"))) s.name = m[u("specimen_name")];
                if (m.contains(u("prep"))) {
                    s.prep.clear();
                    for (const QString &p : m[u("prep")].split(',', Qt::SkipEmptyParts)) if (!p.trimmed().isEmpty()) s.prep << p.trimmed();
                }
                if (m.contains(u("recipe"))) s.recipe = m[u("recipe")];
            }
            w_->rebuildChart();
            w_->showStage(w_->m_component, w_->m_stage);
            w_->changed();
        }
        QJsonArray params, specs;
        for (const Field &f : st.parameters) params << QJsonObject{{u("name"), f.name}, {u("value"), f.value}};
        for (const Specimen &s : st.specimens) specs << QJsonObject{{u("name"), s.name}, {u("prep"), list(s.prep)}, {u("recipe"), s.recipe}};
        return ok({{u("name"), st.name}, {u("done"), st.treatment}, {u("parameters"), params}, {u("specimens"), specs}});
    });
}

void Remote::addTable() {
    add("add", "FILE... [part=NAME]", "Measurement files for the sample shown (Add data…, or dropped on the window). A file with several samples: part= says which (else all are kept)",
        "add scan.xy tga.txt", [this](QStringList a) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."), {u("new NAME"), u("open FILE")});
        QMap<QString, QString> m;
        if (const auto e = keys(&a, {u("part")}, &m); !e.isEmpty()) return e;
        QStringList files;
        for (const QString &x : a) {
            const QString f = path(x);
            if (QFileInfo(f).isDir()) return no(u("A folder: ") + f + u(". Files only; a whole folder becomes a new sample with import"), {u("import ") + f});
            if (!QFileInfo(f).isFile()) return no(u("No such file: ") + f);
            files << f;
        }
        if (files.isEmpty()) return no(u("Which files?"), {u("add FILE...")});
        w_->m_part = m.value(u("part")), w_->m_parts.clear();
        w_->addFiles(files);
        QJsonObject o = state();
        if (!w_->m_parts.isEmpty()) o[u("file_holds_samples")] = list(w_->m_parts);
        return ok(o);
    });
    // a row of the Data table, for the commands of its menu
    const auto dataRow = [this](const QString &n, int *r) {
        if (w_->m_material.components.isEmpty()) return no(u("No sample is open."), {u("open FILE"), u("open example")});
        if (w_->m_pages->currentIndex() != MainWindow::Table) return no(u("On the page Data only."), {u("view data")});
        if (const auto e = row(n, r); !e.isEmpty()) return e;
        return w_->measurementAt(*r) ? QJsonObject() : no(u("No measurement in row ") + n);
    };
    add("field", "ROW date|by|notes TEXT", "Types into the table of measurements: the date, who measured, notes", "field 1 by A. N. Other", [this, dataRow](const QStringList &a) {
        int r = 0;
        if (const auto e = dataRow(a.value(0), &r); !e.isEmpty()) return e;
        const QStringList n{u("date"), u("by"), u("notes")};
        const int k = find(n, a.value(1));
        if (k < 0) return no(u("Which field?"), n);
        w_->m_table->item(r, k == 0 ? 2 : k == 1 ? 3 : 5)->setText(QStringList(a.mid(2)).join(' '));
        return ok(tableObject(w_->m_table));
    });
    add("method", "ROW METHOD", "Says what a file is (right-click ▸ This is…); it is analysed again", "method 3 XRD", [this, dataRow](const QStringList &a) {
        int r = 0;
        if (const auto e = dataRow(a.value(0), &r); !e.isEmpty()) return e;
        if (w_->measurementAt(r)->file.isEmpty()) return no(u("This row has no file."));
        const int k = find(techniqueNames(), QStringList(a.mid(1)).join(' '));
        if (k < 0) return no(u("Which method?"), techniqueNames());
        w_->setTechnique(r, Technique(k));
        return ok(tableObject(w_->m_table));
    });
    add("move", "ROW[,ROW…] SAMPLE", "Rows of the table belong to another sample (right-click ▸ Belongs to…)", "move 2,3 dried", [this, dataRow](const QStringList &a) {
        QVector<int> rows;
        for (const QString &x : a.value(0).split(',', Qt::SkipEmptyParts)) {
            int r = 0;
            if (const auto e = dataRow(x, &r); !e.isEmpty()) return e;
            if (rows.contains(r)) return no(u("Row %1 is given twice.").arg(r + 1), {u("move ROW[,ROW…] SAMPLE")});
            rows << r;
        }
        if (rows.isEmpty()) return no(u("Which rows?"), {u("move ROW SAMPLE")});
        const auto &stages = w_->m_material.components[w_->m_component].stages;
        QStringList n;
        for (const Stage &s : stages) n << s.name;
        bool num = false;
        const QString to = QStringList(a.mid(1)).join(' ');
        int k = to.toInt(&num) - 1;
        if (!num) k = find(n, to);
        if (k < 0 || k >= n.size() || k == w_->m_stage) return no(n.size() < 2 ? u("There is no other sample: made NAME") : u("To which other sample?"), n);
        w_->moveMeasurements(rows, k);
        return ok(state());
    });
    add("gas", "ROW inert|air", "The gas of a TGA run (right-click ▸ Gas of this run); it is analysed again", "gas 1 air", [this, dataRow](const QStringList &a) {
        int r = 0;
        if (const auto e = dataRow(a.value(0), &r); !e.isEmpty()) return e;
        if (w_->measurementAt(r)->technique != Technique::TGA) return no(u("Row %1 is not a TGA run.").arg(a.value(0)));
        if (w_->m_example) return no(u("The example is simulated: its gases are fixed."));
        const int k = find({u("inert"), u("air")}, a.value(1));
        if (k < 0) return no(u("Which gas? inert: N₂ or Ar"), {u("inert"), u("air")});
        w_->setGas(r, k ? u("air") : u("inert"));
        return ok(tableObject(w_->m_table));
    });
    add("remove", "ROW", "Removes a measurement from the sample (right-click ▸ Remove, or Delete); the file itself stays", "remove 4", [this, dataRow](const QStringList &a) {
        int r = 0;
        if (const auto e = dataRow(a.value(0), &r); !e.isEmpty()) return e;
        w_->removeRow(r);
        return ok(state());
    });
    add("openfile", "ROW", "Opens the row's file in the program the system uses for it (double-click, or right-click ▸ Open the file)", "openfile 1", [this, dataRow](const QStringList &a) {
        int r = 0;
        if (const auto e = dataRow(a.value(0), &r); !e.isEmpty()) return e;
        const QString f = w_->measurementAt(r)->file;
        if (f.isEmpty() || !QFileInfo::exists(f)) return no(w_->m_example ? u("The example has no files.") : u("Not found: ") + QDir::toNativeSeparators(f));
        w_->openFile(r);
        return ok({{u("file"), f}});
    });
    add("silent", "show|hide", "The files without a result in the table (the button below it)", "silent show", [this](const QStringList &a) {
        if (w_->m_material.components.isEmpty() || !w_->m_more->isVisible()) return no(u("No files are folded away."));
        const int k = find({u("show"), u("hide")}, a.value(0));
        if (k < 0) return no(u("Show or hide?"), {u("show"), u("hide")});
        if (w_->m_showQuiet != (k == 0)) w_->m_more->click();
        return ok(tableObject(w_->m_table));
    });
}

void Remote::addReferences() {
    add("references", "[add FILE... | folder FOLDER | builtin]",
        "XRD reference structures: for this sample (Settings ▸ XRD references ▸ For this sample), an own folder of CIFs and cards, or built-in only; then analysed again",
        "references add mine.cif", [this](const QStringList &a) {
        const QString what = a.value(0);
        if (what == u("add")) {
            if (w_->m_material.components.isEmpty()) return no(u("No sample is open."));
            QStringList files;
            for (const QString &x : a.mid(1)) {
                const QString f = path(x);
                if (!QFileInfo(f).isFile() || !QStringList{u("cif"), u("dif"), u("txt"), u("csv")}.contains(QFileInfo(f).suffix().toLower())) return no(u("A structure file (.cif .dif .txt .csv): ") + f);
                files << f;
            }
            if (files.isEmpty()) return no(u("Which files?"), {u("references add FILE.cif")});
            for (const QString &f : files) if (!w_->m_material.structures.contains(f)) w_->m_material.structures << f;
            w_->analyseAgain(), w_->changed();
        } else if (what == u("folder")) {
            const QString d = path(QStringList(a.mid(1)).join(' '));
            if (!QFileInfo(d).isDir()) return no(u("Which folder?"), {u("references folder FOLDER")});
            QSettings().setValue(u("xrd/references"), d);
            w_->referencesChanged();
        } else if (what == u("builtin")) {
            QSettings().remove(u("xrd/references"));
            w_->referencesChanged();
        } else if (!what.isEmpty()) {
            return no(u("Which?"), {u("references"), u("references add FILE"), u("references folder FOLDER"), u("references builtin")});
        }
        return ok({{u("references_folder"), xrdReferenceFolder()}, {u("sample_structures"), list(w_->m_material.structures)}, {u("fetched_from_cod"), list(fetchedStructures())}});
    });
    add("search", "TEXT --online | list | add N...", "Crystallography Open Database (COD): search by formula, elements or name; then add rows of the list as references (Settings ▸ XRD references ▸ Search)",
        "search LiFePO4 --online", [this](QStringList a) {
        const bool online = a.removeAll(u("--online"));
        const QString what = a.value(0), text = a.join(' ');
        if (what == u("list") || what == u("add")) {
            if (!search_ || !search_->isVisible()) return no(u("No search is open."), {u("search TEXT --online")});
            auto *t = search_->findChild<QTableWidget *>();
            if (what == u("list")) {
                QJsonObject o = tableObject(t);
                if (const auto *l = search_->findChild<QLabel *>()) o[u("message")] = l->text();
                return ok(o);
            }
            QPushButton *take = nullptr;
            for (QPushButton *b : search_->findChildren<QPushButton *>()) if (b->text() == u("Add as references")) take = b;
            t->clearSelection();
            for (const QString &n : a.mid(1)) {
                const int r = n.toInt() - 1;
                if (r < 0 || r >= t->rowCount()) return no(u("The list has no row ") + n, {u("search list")});
                t->selectionModel()->select(t->model()->index(r, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
            }
            if (t->selectionModel()->selectedRows().isEmpty()) return no(u("Which rows of the list?"), {u("search add N")});
            if (!take || !take->isEnabled()) return no(u("The search is busy. Ask again in a moment."), {u("search list")});
            take->click();
            return ok(state());
        }
        if (text.isEmpty()) return no(u("Search for what?"), {u("search TEXT --online")});
        if (!online) return no(u("This sends \"%1\" to crystallography.net over the internet. Go online?").arg(text), {u("search ") + text + u(" --online")});
        if (!search_ || !search_->isVisible()) {
            search_ = openDatabaseWindow(w_);
            connect(search_.data(), &QDialog::finished, w_, [w = w_](int r) { if (r == QDialog::Accepted) w->referencesChanged(); });
        }
        searchOpenDatabaseFor(search_, text);
        return ok(state());
    });
}

bool Remote::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::Show && o->isWidgetType()) {
        auto *d = static_cast<QWidget *>(o);
        if (d->isWindow() && d->isModal()) modal_ << qMakePair(QPointer<QWidget>(d), QThread::currentThread()->loopLevel());
    }
    return false;
}

bool Remote::busy() {
    // a modal dialog counts while it is shown, and after that while its event loop runs (exec has not returned); a dialog
    // that is gone (deleted with the action that made it, or shown before the program's own loop) no longer counts
    const int now = QThread::currentThread()->loopLevel();
    modal_.erase(std::remove_if(modal_.begin(), modal_.end(), [now](const auto &m) { return !m.first || (m.first->isHidden() && now <= m.second); }), modal_.end());
    return !modal_.isEmpty();
}

QJsonObject Remote::handle(const QJsonObject &q) {
    const QString n = q[u("cmd")].toString().toLower();
    QStringList a, names;
    for (const auto &v : q[u("args")].toArray()) a << v.toVariant().toString();
    const bool always = QStringList{u("state"), u("help"), u("picture"), u("close")}.contains(n);
    const bool info = n == u("state") || n == u("help");   // only informs (help here never opens a dialog)
    if (quitting_ && !info) return no(u("closing"));
    if (QApplication::activeModalWidget() && !always) return no(u("A dialog is open. Close it first."), {u("state"), u("close")});
    // a dialog closed, but the window action that showed it has not returned yet: it may still hold the sample
    if (!always && busy()) return no(u("busy"), {u("state")});
    if (depth_ > 0 && !info) return no(u("Another command is carried out. Try again."));
    for (const Command &c : commands_) {
        names << c.name;
        if (c.name != n) continue;
        const QString before = cwd_;
        cwd_ = q[u("cwd")].toString();
        QString said, *outer = w_->m_said;
        w_->m_said = &said;   // messages go into the answer, not into boxes
        const QPointer<Remote> self(this);
        ++depth_;
        QJsonObject o = c.run(a);
        if (self) --depth_, cwd_ = before, w_->m_said = outer;
        if (!said.isEmpty()) o[u("ok")] = false, o[u("error")] = plain(said);
        return o;
    }
    return no(n.isEmpty() ? u("Which command?") : u("No command ") + n, names);
}

static constexpr qint64 kUnread = 32 << 20;   // answers a client has not read: more and it is dropped
static void send(QLocalSocket *s, const QJsonObject &o) {
    if (s->bytesToWrite() > kUnread) return s->abort();
    s->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'), s->flush();
}
static constexpr qint64 kLongest = 1 << 20;   // bytes of one command
static constexpr int kClients = 8;            // connections at once
static constexpr int kWaitMs = 10000;         // for a whole command: else the connection is dropped

// The clock of a connection: its timer drops the connection at the end, and read() checks the same monotonic end before
// it takes a complete command (when the window was held up, a readyRead may be handled before the overdue timer).
static void clockOn(QLocalSocket *s) {
    if (auto *t = s->findChild<QTimer *>(u("wait"))) t->start(kWaitMs);
    s->setProperty("deadline", QDeadlineTimer(kWaitMs, Qt::PreciseTimer).deadlineNSecs());
}
static void clockOff(QLocalSocket *s) {
    if (auto *t = s->findChild<QTimer *>(u("wait"))) t->stop();
    s->setProperty("deadline", QVariant());
}
static bool late(const QLocalSocket *s) {
    const QVariant d = s->property("deadline");
    return d.isValid() && QDeadlineTimer::current(Qt::PreciseTimer).deadlineNSecs() >= d.toLongLong();
}
Remote::~Remote() {
    if (server_) server_->close();   // the socket goes before the lock is let go
}

bool Remote::listen(QString *why) {
    if (server_ && server_->isListening()) return true;
    const QString another = u("Commands (librematerials-cli --remote) go to the window opened first");
    const auto refuse = [&](const QString &e) {
        *why = e;
        lock_.reset();
        return false;
    };
    QString err;
    const QString name = materialsSocketName(&err, true);
    if (name.isEmpty()) return refuse(u("No commands from outside: ") + err);
    // one window per user: the lock first, before anything at the socket is touched. It is held as long as the window
    // lives, so a busy window is not taken for a crashed one
    if (!lock_) {
        auto lock = std::make_unique<QLockFile>(remoteLockPath(name));
        lock->setStaleLockTime(0);   // stale only when its program is gone
        if (!lock->tryLock(0))
            return refuse(lock->error() == QLockFile::LockFailedError ? another : u("No commands from outside: cannot lock ") + remoteLockPath(name));
        lock_ = std::move(lock);
    }
#ifdef Q_OS_UNIX
    // something at the socket's place while we hold the lock: removed only when it is our own socket and nobody answers
    // (left by a crash); a live one or anything else stays, and we refuse
    {
        const QByteArray at = QFile::encodeName(name);
        struct stat st;
        if (::lstat(at.constData(), &st) == 0) {
            if (!S_ISSOCK(st.st_mode) || st.st_uid != ::getuid()) return refuse(u("No commands from outside: %1 is in the way").arg(name));
            QLocalSocket other;
            other.connectToServer(name);
            if (other.waitForConnected(1000)) return refuse(another);
            if (other.error() != QLocalSocket::ConnectionRefusedError) return refuse(u("No commands from outside: %1: %2").arg(name, other.errorString()));
            QLocalServer::removeServer(name);
        }
    }
#else
    // whoever answers at the name already keeps it: Windows lets a second listener share a pipe name, so this is the check there
    {
        QLocalSocket other;
        other.connectToServer(name);
        if (other.waitForConnected(300)) return refuse(another);
        // busy or refused: something is there all the same
        if (other.error() != QLocalSocket::ServerNotFoundError) return refuse(u("No commands from outside: %1: %2").arg(name, other.errorString()));
    }
#endif
    if (!server_) {
        server_ = new QLocalServer(this);
        connect(server_, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket *s = server_->nextPendingConnection()) {
                connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
                if (clients_ >= kClients) {
                    send(s, no(u("Too many connections at once. Try again.")));
                    s->disconnectFromServer();
                    continue;
                }
                ++clients_;
                s->setProperty("counted", true);
                const auto gone = [this, s] { if (s->property("counted").toBool()) s->setProperty("counted", false), --clients_; };
                connect(s, &QLocalSocket::disconnected, this, gone);
                connect(s, &QObject::destroyed, this, [this](QObject *x) { if (x->property("counted").toBool()) --clients_; });
                s->setReadBufferSize(kLongest);
                auto *wait = new QTimer(s);   // a command not complete in time: the connection goes
                wait->setObjectName(u("wait"));
                wait->setSingleShot(true);
                wait->setTimerType(Qt::PreciseTimer);   // a coarse timer may fire up to 5 % early: a command in time would be dropped
                connect(wait, &QTimer::timeout, s, [s] { s->abort(); });
                clockOn(s);
                connect(s, &QLocalSocket::readyRead, this, [this, s] { read(s); });
                read(s);
            }
        });
    }
#ifdef Q_OS_WIN
    server_->setSocketOptions(QLocalServer::UserAccessOption);   // the pipe: this user only
#else
    // the socket's folder is this user's alone (remotename.h); no options: Qt would put a new socket over an old one
    server_->setSocketOptions(QLocalServer::NoOptions);
#endif
    if (!server_->listen(name)) return refuse(u("No commands from outside: ") + server_->errorString());
    return true;
}

void Remote::read(QLocalSocket *s) {
    const QPointer<QLocalSocket> there = s;
    // too long: said once, the rest is read and dropped. Hanging up while the sender still writes loses the answer on macOS
    if (s->property("dropped").toBool()) { s->readAll(); return; }
    if (s->bytesAvailable() >= kLongest && !s->canReadLine()) { s->setProperty("dropped", true), s->readAll(), send(s, no(u("The command is too long."))); return; }
    // the clock of the connection (10 s for a whole command) runs on over parts of a command (a sender trickling bytes does
    // not get more); it starts again after each command answered, and stops while one of this connection is carried out
    auto *wait = s->findChild<QTimer *>(u("wait"));
    bool answered = false;
    while (there && s->canReadLine()) {
        if (late(s)) return s->abort();   // as the timer would have done
        clockOff(s);
        answered = true;
        QJsonParseError e;
        const auto d = QJsonDocument::fromJson(s->readLine(), &e);
        if (!d.isObject()) { send(s, no(u("No JSON object: ") + e.errorString())); continue; }
        s->setProperty("inCommand", s->property("inCommand").toInt() + 1);   // this connection's own command is carried out
        const QJsonObject o = handle(d.object());
        if (!there) return;
        s->setProperty("inCommand", s->property("inCommand").toInt() - 1);
        send(s, o);
    }
    // the next command in time: from this connection's own state (a command of another one carried out meanwhile does not matter)
    if (there && wait && answered && s->property("inCommand").toInt() == 0) clockOn(s);
}

void Remote::bind() {
    MainWindow &w = *w_;
    const std::pair<QObject *, const char *> own[] = {{w.m_viewTable, "view"}, {w.m_viewStage, "view"}, {w.m_viewHistory, "view"}, {w.m_componentBox, "part"}, {w.m_chart, "sample"},
        {w.m_editStage, "edit"}, {w.m_made, "made"}, {w.m_add, "add"}, {w.m_table, "table|select|field|method|move|gas|remove|openfile"}, {w.m_more, "silent"},
        {w.m_grid, "table|select"}, {w.m_history, "table|select"}, {w.m_evidence, "evidence"}};
    for (const auto &[o, c] : own) name(o, c);
    for (QPushButton *b : w.m_empty->findChildren<QPushButton *>()) name(b, b->text().startsWith(u("New")) ? "new" : "open");
    // the longer names first: "New sample from a folder" before "New sample"
    const std::pair<const char *, const char *> entries[] = {{"New sample from a folder", "import"}, {"New sample", "new"}, {"Open", "open"}, {"Save", "save"},
        {"Expected composition", "composition"}, {"Export results", "export"}, {"Make a copy to send", "send"}, {"Analyse everything again", "analyse"}, {"Example sample", "open"},
        {"Quit", "quit"}, {"Light", "theme"}, {"Dark", "theme"}, {"Same as the desktop", "theme"}, {"Search the open database", "search"}, {"For this sample", "references"},
        {"Own folder", "references"}, {"Instructions", "help"}, {"Methods and references", "help"}, {"About", "help"}};
    for (const QMenu *m : w.menuBar()->findChildren<QMenu *>())
        for (QAction *a : m->actions())
            for (const auto &[t, c] : entries)
                if (a->text().remove('&').startsWith(u(t))) { name(a, c); break; }
}

QStringList Remote::uncovered() {
    bind();
    QStringList out, names;
    for (const Command &c : commands_) names << c.name;
    const auto look = [&](const QObject *o, const QString &what) {
        const QStringList mine = o->property("commands").toString().split('|', Qt::SkipEmptyParts);
        if (mine.isEmpty()) out << what + u(" has no command");
        for (const QString &m : mine) if (!names.contains(m)) out << what + u(": no command ") + m;
    };
    for (const QMenu *m : w_->menuBar()->findChildren<QMenu *>())
        for (const QAction *a : m->actions())
            if (!a->menu() && !a->isSeparator()) look(a, u("Menu ") + a->text().remove('&'));
    for (QWidget *x : w_->findChildren<QWidget *>()) {
        const auto *b = qobject_cast<QAbstractButton *>(x);
        if (!b && !qobject_cast<QComboBox *>(x) && !qobject_cast<QLineEdit *>(x) && !qobject_cast<QAbstractSpinBox *>(x) && !qobject_cast<QTabBar *>(x) && !qobject_cast<QAbstractItemView *>(x) &&
            !qobject_cast<QAbstractSlider *>(x) && !qobject_cast<FlowChart *>(x) && !qobject_cast<QTextBrowser *>(x))
            continue;
        if (qobject_cast<QScrollBar *>(x)) continue;   // scrolling only
        bool inner = x->objectName().startsWith(u("qt_")) || qobject_cast<QHeaderView *>(x);   // the parts Qt makes itself
        for (const QObject *p = x->parent(); p; p = p->parent())
            inner = inner || qobject_cast<const QComboBox *>(p) || qobject_cast<const QAbstractSpinBox *>(p) ||
                    (b && (qobject_cast<const QAbstractItemView *>(p) || qobject_cast<const QTabBar *>(p) || qobject_cast<const QToolBar *>(p) || qobject_cast<const QMenuBar *>(p)));
        if (!inner) look(x, u(x->metaObject()->className()) + ' ' + (b ? b->text() : x->objectName()) + ' ' + x->toolTip().left(40));
    }
    return out;
}
