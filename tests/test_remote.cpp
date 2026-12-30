// The window driven from outside: every control has a command, a second window is refused, the commands do what the
// window does (simulated example and made-up files only), and the real librematerials-cli talks to the window.
// Arguments: the path of librematerials-cli, a folder for pictures of the pages.
#include "gui/mainwindow.h"
#include "gui/remote.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <cstdio>

static int failed = 0;
static void check(bool ok, const QString &what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", qPrintable(what));
    failed += !ok;
}

static void write(const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(data);
}

int main(int argc, char **argv) {
    QTemporaryDir tmp;
    // a home of its own (Documents, settings) and a socket of its own: never a real window's
    qputenv("HOME", tmp.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", tmp.filePath("config").toUtf8());
    qputenv("XDG_DATA_HOME", tmp.filePath("data").toUtf8());
    qputenv("LIBREMATERIALS_REMOTE", QByteArray("test-") + QByteArray::number(QCoreApplication::applicationPid()));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreMaterialsTest");
    QApplication::setApplicationName("test_remote");
    const QString cli = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    const QString pictures = argc > 2 ? QString::fromLocal8Bit(argv[2]) : tmp.filePath("pictures");
    QDir().mkpath(pictures);

    // made-up files: a TGA run (one step) and a document no program reads
    QByteArray tga("Temperature (C)\tMass (mg)\n");
    for (int t = 30; t <= 800; ++t) tga += QByteArray::number(t) + '\t' + QByteArray::number(10 - 0.5 / (1 + std::exp(-(t - 460) / 10.0)), 'f', 5) + '\n';
    write(tmp.filePath("TGA/run.txt"), tga);
    write(tmp.filePath("notes.docx"), "x");

    MainWindow w;
    w.resize(1366, 768);
    w.show();
    Remote &r = *w.remote();
    QString why;
    check(r.listen(&why), "the window listens " + why);
    {
        MainWindow second;
        QString no;
        check(!second.remote()->listen(&no) && no.contains("opened first"), "a second window is refused: " + no);
    }
    const auto run = [&](const QString &cmd, const QStringList &a = {}) {
        const QJsonObject o = r.handle({{"cmd", cmd}, {"args", QJsonArray::fromStringList(a)}, {"cwd", tmp.path()}});
        QApplication::processEvents();
        return o;
    };
    int code = 0;
    const auto shell = [&](const QStringList &a) {   // the real command-line program
        QProcess p;
        p.setWorkingDirectory(tmp.path());
        p.start(cli, QStringList{"--remote"} + a);
        QElapsedTimer t;
        t.start();
        while (p.state() != QProcess::NotRunning && t.elapsed() < 60000) QApplication::processEvents(QEventLoop::AllEvents, 20);
        code = p.exitCode();
        if (const QByteArray e = p.readAllStandardError(); !e.isEmpty()) std::printf("  %s", e.constData());
        return QJsonDocument::fromJson(p.readAllStandardOutput()).object();
    };
    const auto covered = [&](const QString &where) { const QStringList u = r.uncovered(); check(u.isEmpty(), where + ": every control has a command " + u.join("; ")); };
    const auto rows = [](const QJsonObject &o) { return o["rows"].toArray().size(); };
    const auto shot = [&](const QString &name) { check(run("picture", {QDir(pictures).filePath(name + ".png"), "--replace"})["ok"].toBool(), "picture " + name); };

    covered("start page");
    for (const auto &c : r.commands()) check(!c.help.isEmpty() && c.example.startsWith(c.name), "help and example: " + c.name);
    check(!run("table")["ok"].toBool() && !run("view", {"data"})["ok"].toBool(), "nothing open: refused");
    check(run("help", {"page", "instructions"})["text"].toString().size() > 100, "help page");
    check(!run("nonsense")["choices"].toArray().isEmpty(), "unknown command: the commands as choices");

    // the example (simulated), through the real command-line program
    QJsonObject o = shell({"open", "example"});
    check(code == 0 && o["example"].toBool() && !o["sample"].toString().isEmpty(), "open example (librematerials-cli)");
    shell({"view", "nowhere"});
    check(code == 1, "refused: exit code 1");
    check(rows(run("table")) > 0, "table: the measurements");
    check(!run("select", {"1"})["text"].toString().isEmpty(), "select: the panel explains the row");
    covered("example, Data");
    for (const QString &theme : {QString("dark"), QString("light")}) {
        check(run("theme", {theme})["ok"].toBool(), "theme " + theme);
        for (const char *page : {"data", "compounds", "compare"}) {
            if (!run("view", {page})["ok"].toBool()) continue;
            covered(QString("example, ") + page);
            check(rows(run("table")) > 0, QString("table on ") + page);
            shot(theme + "-example-" + page);
        }
    }
    check(run("results")["ok"].toBool(), "results");
    check(!run("gas", {"1", "air"})["ok"].toBool(), "the example's gases are fixed");

    // a new sample, its files, a sample made from it
    run("view", {"data"});
    o = run("new", {"Test powder", "chemistry=LFP"});
    check(o["sample"].toString() == "Test powder" && o["chemistry"].toString() == "LFP", "new sample");
    check(!run("new", {"x", "chemistry=nothing"})["ok"].toBool(), "an unknown chemistry is refused");
    o = run("add", {"TGA/run.txt", "notes.docx"});
    check(o["samples"].toArray().at(0).toObject()["measurements"].toInt() == 2, "add: two files");
    o = run("table");
    check(rows(o) == 2, "two rows");
    int tgaRow = 0, docRow = 0;
    for (int i = 0; i < rows(o); ++i) (o["rows"].toArray()[i].toArray()[0].toString() == "TGA" ? tgaRow : docRow) = i + 1;
    check(tgaRow > 0 && docRow > 0, "the TGA run and the document");
    o = run("field", {QString::number(tgaRow), "by", "A. N. Other"});
    check(o["rows"].toArray()[tgaRow - 1].toArray()[3].toString() == "A. N. Other" && run("state")["unsaved"].toBool(), "field: who measured");
    check(run("gas", {QString::number(tgaRow), "air"})["ok"].toBool(), "gas of the TGA run");
    check(run("method", {QString::number(docRow), "SEM"})["ok"].toBool(), "method: what a file is");
    check(!run("method", {QString::number(docRow), "nothing"})["choices"].toArray().isEmpty(), "an unknown method: the methods as choices");
    o = run("made", {"heated", "done=heated in air", "with=nothing"});
    check(o["samples"].toArray().size() == 2 && o["sample_shown"].toString() == "heated", "made: a sample from it");
    covered("two samples");
    check(run("sample", {"1"})["sample_shown"].toString() == "Test powder", "sample by number");
    o = run("move", {QString::number(docRow), "heated"});
    check(o["samples"].toArray()[1].toObject()["measurements"].toInt() == 1, "move: a row to another sample");
    run("sample", {"heated"});
    check(run("remove", {"1"})["samples"].toArray()[1].toObject()["measurements"].toInt() == 0, "remove");
    o = run("edit", {"done=heated in air, 350 °C", "parameters=temperature: 350 °C; time: 2 h", "prep=on foil, dried"});
    check(o["parameters"].toArray().size() == 2 && o["specimens"].toArray()[0].toObject()["prep"].toArray().size() == 2, "edit the sample");
    check(run("composition", {"LiFePO4 90, PVDF 5, C 5"})["ok"].toBool(), "expected composition");
    check(!run("composition", {"LiFePO4", "ninety"})["ok"].toBool(), "a composition that cannot be read is refused");
    check(run("view", {"compare"})["view"].toString() == "compare" && rows(run("table")) > 0, "compare");
    covered("new sample, compare");
    shot("light-new-compare");
    run("view", {"data"});

    // files
    check(QFile::exists(run("export", {"result.json"})["file"].toString()), "export");
    o = run("export", {"result.json"});
    check(!o["ok"].toBool() && o["choices"].toArray().size() == 1, "an existing file: a question");
    check(!run("save")["ok"].toBool(), "save without a name: which file?");
    check(run("save", {"test.lmproj"})["file"].toString() == tmp.filePath("test.lmproj") && !run("state")["unsaved"].toBool(), "save as");
    check(QFile::exists(run("send", {"test.lmsample"})["file"].toString()), "send");
    run("composition", {"none"});
    o = run("open", {"example"});
    check(!o["ok"].toBool() && o["choices"].toArray().last().toString() == "open example --discard", "unsaved changes: save or discard");
    o = run("open", {"test.lmproj", "--discard"});
    check(o["sample"].toString() == "Test powder" && o["samples"].toArray().size() == 2, "open the project again");
    check(run("open", {"test.lmsample"})["sample"].toString() == "Test powder", "open the sent sample");
    o = run("open", {"test.lmsample"});
    check(!o["ok"].toBool() && o["choices"].toArray().size() == 2, "opened before: continue or a new copy");
    check(run("open", {"test.lmsample", "--continue"})["ok"].toBool(), "continue with that copy");
    check(!run("search", {"LiFePO4"})["ok"].toBool(), "the open database: only with --online");
    check(run("references")["ok"].toBool(), "references");
    check(run("quit")["ok"].toBool(), "quit");
    QElapsedTimer t;
    t.start();
    while (w.isVisible() && t.elapsed() < 3000) QApplication::processEvents(QEventLoop::AllEvents, 20);
    check(!w.isVisible(), "the window closed");
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
