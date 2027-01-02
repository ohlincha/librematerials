// The window driven from outside: every control has a command, a second window is refused, the commands do what the
// window does (simulated example and made-up files only), and the real librematerials-cli talks to the window.
// Arguments: the path of librematerials-cli, a folder for pictures of the pages.
#include "gui/mainwindow.h"
#include "gui/remote.h"
#include "gui/remoteclient.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cmath>
#include <memory>
#include <vector>
#include <cstdio>
#ifdef Q_OS_UNIX
#include <sys/stat.h>
#include <unistd.h>
#endif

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
#ifdef Q_OS_UNIX
    {   // the socket's folder: a folder (not a link), this user's, nobody else may do anything in it
        const QString dir = QFileInfo(materialsSocketName()).absolutePath();
        struct stat st;
        check(dir.endsWith("librematerials-" + QString::number(::getuid())) && ::lstat(QFile::encodeName(dir).constData(), &st) == 0 && S_ISDIR(st.st_mode) &&
              st.st_uid == ::getuid() && (st.st_mode & 077) == 0, "the socket is in a private folder of the user: " + materialsSocketName());
        const QByteArray name = qgetenv("LIBREMATERIALS_REMOTE");
        QDir(tmp.path()).mkpath("open/sub"), QDir(tmp.path()).mkpath("private");
        QFile::setPermissions(tmp.filePath("open"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther | QFileDevice::ExeOther);
        QFile::setPermissions(tmp.filePath("private"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        check(QFile::link(tmp.filePath("open/sub"), tmp.filePath("private/link")) && QFileInfo(tmp.filePath("private/link")).isSymLink() &&
              QFileInfo(tmp.filePath("private/link")).canonicalFilePath() == QFileInfo(tmp.filePath("open/sub")).canonicalFilePath(), "the link private/link leads to open/sub");
        qputenv("LIBREMATERIALS_REMOTE", QFile::encodeName(tmp.filePath("open/sock")));
        check(materialsSocketName().isEmpty(), "an existing folder others may read is refused");
        qputenv("LIBREMATERIALS_REMOTE", QFile::encodeName(tmp.filePath("private/link/../sock")));   // checked as private/, it would be open/
        check(materialsSocketName().isEmpty(), "a link and .. out of the private folder are refused: " + materialsSocketName());
        qputenv("LIBREMATERIALS_REMOTE", QFile::encodeName(tmp.filePath("private/sock")));
        check(materialsSocketName() == QFileInfo(tmp.filePath("private")).canonicalFilePath() + "/sock", "a private folder: the socket in it " + materialsSocketName());
        qputenv("LIBREMATERIALS_REMOTE", name);
    }
#endif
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
        for (const char *page : {"data", "compounds", "compare"}) {   // the example has every page
            const bool opened = run("view", {page})["ok"].toBool();
            check(opened, QString("view ") + page);
            if (!opened) continue;
            covered(QString("example, ") + page);
            check(rows(run("table")) > 0, QString("table on ") + page);
            shot(theme + "-example-" + page);
        }
    }
    check(run("results")["ok"].toBool(), "results");
    check(!run("gas", {"1", "air"})["ok"].toBool(), "the example's gases are fixed");
    {   // a saved copy of the example works like the original: amounts shown, no file missing, still marked simulated
        run("sample", {"1"});
        const QJsonObject before = run("results");
        check(run("save", {"example-copy.lmproj"})["ok"].toBool(), "the example saved");
        o = run("open", {"example-copy.lmproj", "--discard"});
        check(o["ok"].toBool() && o["example"].toBool() && !o["status"].toString().contains("not where"), "the saved example opens as the example, marked simulated: " + o["status"].toString());
        run("sample", {"1"});
        const QJsonObject after = run("results");
        check(after == before && after["simulated"].toBool(), "the saved example: the same results as the original");
        check(w.windowTitle().contains("(simulated)"), "the saved example: the title says simulated");
        // a newer version's file: a note, the entries named, and kept when saved over it
        QFile f(tmp.filePath("example-copy.lmproj"));
        f.open(QIODevice::ReadOnly);
        QJsonObject p = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        p["version"] = 2, p["future_entry"] = "kept";
        write(tmp.filePath("newer.lmproj"), QJsonDocument(p).toJson());
        o = run("open", {"newer.lmproj", "--discard"});
        check(o["ok"].toBool() && o["not_shown"].toArray().contains(QJsonValue("sample future_entry")) && o["status"].toString().contains("newer version"), "a newer version's file: the note and what is not shown");
        check(run("save", {"newer.lmproj", "--replace"})["ok"].toBool(), "a newer version's file: saved over it");
        QFile g(tmp.filePath("newer.lmproj"));
        g.open(QIODevice::ReadOnly);
        const QJsonObject saved = QJsonDocument::fromJson(g.readAll()).object();
        check(saved["future_entry"].toString() == "kept" && saved["version"].toInt() == 2, "a newer version's file: its entries written back unchanged");
    }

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
    o = run("move", {QString::number(docRow) + "," + QString::number(docRow), "heated"});
    check(!o["ok"].toBool() && o["error"].toString().contains("twice") && run("state")["samples"].toArray()[0].toObject()["measurements"].toInt() == 2,
          "move: a row given twice is refused, nothing moved");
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
#ifdef Q_OS_UNIX
    {   // a new file gets the usual mode (0666 less the umask); a file replaced keeps its own (a private one stays private)
        struct stat st;
        const mode_t mask = ::umask(0);
        ::umask(mask);
        check(::stat(QFile::encodeName(tmp.filePath("result.json")).constData(), &st) == 0 && (st.st_mode & 07777) == (0666 & ~mask), "a new file: the usual mode");
        ::chmod(QFile::encodeName(tmp.filePath("result.json")).constData(), 0600);
        check(run("export", {"result.json", "--replace"})["ok"].toBool() && ::stat(QFile::encodeName(tmp.filePath("result.json")).constData(), &st) == 0 && (st.st_mode & 07777) == 0600,
              "a private file replaced stays private");
    }
#endif
    o = run("export", {"result.json"});
    check(!o["ok"].toBool() && o["choices"].toArray().size() == 1, "an existing file: a question");
    check(run("export", {"result.json", "--replace"})["ok"].toBool(), "export --replace");
    check(QDir(tmp.path()).entryList({".result.json*"}, QDir::Files | QDir::Hidden).isEmpty(), "export: no temporary file left");
#ifdef Q_OS_UNIX
    QFile::link(tmp.filePath("nowhere.json"), tmp.filePath("link.json"));   // a link to a file that is not there
    o = run("export", {"link.json"});
    check(!o["ok"].toBool() && !QFileInfo::exists(tmp.filePath("nowhere.json")), "export to a link is refused: " + o["error"].toString());
    check(!run("export", {"link.json", "--replace"})["ok"].toBool() && !QFileInfo::exists(tmp.filePath("nowhere.json")), "also with --replace");
#endif
    check(!run("save")["ok"].toBool(), "save without a name: which file?");
    check(run("save", {"test.lmproj"})["file"].toString() == tmp.filePath("test.lmproj") && !run("state")["unsaved"].toBool(), "save as");
    check(QFile::exists(run("send", {"test.lmsample"})["file"].toString()), "send");
    run("composition", {"none"});
    o = run("open", {"example"});
    check(!o["ok"].toBool() && o["choices"].toArray().last().toString() == "open example --discard", "unsaved changes: save or discard");
    write(tmp.filePath("broken.lmproj"), "not a project");
    o = run("open", {"broken.lmproj", "--discard"});
    check(!o["ok"].toBool() && run("state")["unsaved"].toBool() && run("state")["sample"].toString() == "Test powder", "a file that cannot be opened: the unsaved mark stays");

    // a dialog closed from outside, and a command in the same breath: refused until the window action has returned
    QAction *compose = nullptr;
    for (QMenu *m : w.menuBar()->findChildren<QMenu *>())
        for (QAction *x : m->actions()) if (x->text().remove('&').startsWith("Expected composition")) compose = x;
    QLocalSocket client;
    client.connectToServer(materialsSocketName());
    check(client.waitForConnected(3000), "a client connects");
    const QByteArray req = QJsonDocument(QJsonObject{{"cmd", "close"}}).toJson(QJsonDocument::Compact) + '\n' +
                           QJsonDocument(QJsonObject{{"cmd", "new"}, {"args", QJsonArray{"other", "--discard"}}}).toJson(QJsonDocument::Compact) + '\n';
    QTimer watch;   // runs inside the dialog's own event loop
    QObject::connect(&watch, &QTimer::timeout, [&] { if (QApplication::activeModalWidget()) watch.stop(), client.write(req), client.flush(); });
    watch.start(20);
    QTimer::singleShot(0, compose, &QAction::trigger);
    QElapsedTimer waited;
    waited.start();
    QList<QByteArray> answers;
    while (answers.size() < 2 && waited.elapsed() < 10000) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        while (client.canReadLine()) answers << client.readLine();
    }
    const QJsonObject closed = QJsonDocument::fromJson(answers.value(0)).object(), after = QJsonDocument::fromJson(answers.value(1)).object();
    check(compose && closed["ok"].toBool(), "close: the dialog is closed");
    check(!after["ok"].toBool() && after["error"].toString() == "busy", "then busy until the window action has returned: " + after["error"].toString());
    check(run("state")["sample"].toString() == "Test powder" && run("composition")["ok"].toBool(), "afterwards: commands again, the sample kept");
    client.disconnectFromServer();

    // quit asked: refused changes meanwhile; dropped by a dialog, and state says why
    auto *box = new QMessageBox(QMessageBox::NoIcon, "x", "x", QMessageBox::Close, &w);
    box->setModal(true);
    check(run("quit", {"--discard"})["closing"].toBool(), "quit: closing");
    box->show();   // before the window closes
    o = run("composition", {"LiFePO4 100"});
    check(!o["ok"].toBool() && o["error"].toString() == "closing" && run("state")["unsaved"].toBool(), "while closing: changes are refused");
    waited.restart();
    while (run("state")["quit"].toString().isEmpty() && waited.elapsed() < 5000) QApplication::processEvents(QEventLoop::AllEvents, 20);
    check(w.isVisible() && run("state")["quit"].toString().contains("dialog"), "a quit dropped by a dialog: state says why: " + run("state")["quit"].toString());
    check(run("close")["ok"].toBool(), "close the box");
    delete box;
    QApplication::processEvents();

    {   // the 10 s for a whole command run on over parts of it: a sender of a byte now and then is dropped all the same
        QLocalSocket slow;
        slow.connectToServer(materialsSocketName());
        slow.waitForConnected(3000);
        QElapsedTimer t;
        t.start();
        bool at9 = false;
        for (qint64 next = 0; slow.state() == QLocalSocket::ConnectedState && t.elapsed() < 15000;) {
            if (t.elapsed() >= next) slow.write(next ? " " : "{\"cmd\":"), slow.flush(), next += 2000;
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            if (t.elapsed() >= 9700 && t.elapsed() < 9950) at9 = at9 || slow.state() == QLocalSocket::ConnectedState;
        }
        check(at9 && slow.state() != QLocalSocket::ConnectedState && t.elapsed() < 12000, QString("a command in parts is dropped after 10 s (%1 ms)").arg(t.elapsed()));
    }
    {   // the window held up past a connection's 10 s: a command that arrives then is dropped, not carried out, whichever of
        // its readyRead and the overdue timer the event loop handles first
        QLocalSocket held;
        held.connectToServer(materialsSocketName());
        held.write("{\"cmd\":\"state\"}\n"), held.flush();
        for (int i = 0; i < 200 && !held.canReadLine(); ++i) QApplication::processEvents(QEventLoop::AllEvents, 20), held.waitForReadyRead(5);
        check(held.readLine().contains("\"ok\":true"), "a first command in time");   // answered: the connection's 10 s start again
        QThread::msleep(10200);   // the window does nothing meanwhile
        held.write("{\"cmd\":\"state\"}\n"), held.flush();
        QElapsedTimer ht;
        ht.start();
        while (held.state() == QLocalSocket::ConnectedState && ht.elapsed() < 3000) QApplication::processEvents(QEventLoop::AllEvents, 20), held.waitForReadyRead(5);
        check(!held.canReadLine() && held.state() != QLocalSocket::ConnectedState, "a command after the 10 s is dropped, not answered");
    }
    for (int i = 0; i < 20; ++i) QApplication::processEvents(QEventLoop::AllEvents, 20);

    // connections: eight at once, the ninth is turned away
    {
        std::vector<std::unique_ptr<QLocalSocket>> many;
        for (int i = 0; i < 8; ++i) {
            many.push_back(std::make_unique<QLocalSocket>());
            many.back()->connectToServer(materialsSocketName());
            many.back()->waitForConnected(3000);
        }
        for (int i = 0; i < 20; ++i) QApplication::processEvents(QEventLoop::AllEvents, 20);
        QLocalSocket ninth;
        ninth.connectToServer(materialsSocketName());
        ninth.waitForConnected(3000);
        waited.restart();
        while (!ninth.canReadLine() && waited.elapsed() < 5000) QApplication::processEvents(QEventLoop::AllEvents, 20);
        check(QJsonDocument::fromJson(ninth.readLine()).object()["error"].toString().startsWith("Too many"), "a ninth connection is turned away");
        for (auto &m : many) m->disconnectFromServer();
    }
    for (int i = 0; i < 20; ++i) QApplication::processEvents(QEventLoop::AllEvents, 20);
    o = run("open", {"test.lmproj", "--discard"});
    check(o["sample"].toString() == "Test powder" && o["samples"].toArray().size() == 2, "open the project again");
    check(run("open", {"test.lmsample"})["sample"].toString() == "Test powder", "open the sent sample");
    o = run("open", {"test.lmsample"});
    check(!o["ok"].toBool() && o["choices"].toArray().size() == 2, "opened before: continue or a new copy");
    check(run("open", {"test.lmsample", "--continue"})["ok"].toBool(), "continue with that copy");
    check(!run("search", {"LiFePO4"})["ok"].toBool(), "the open database: only with --online");
    check(run("references")["ok"].toBool(), "references");
    o = shell({"quit"});
    check(code == 0 && o["closing"].toBool(), "quit (librematerials-cli): closing");
    QElapsedTimer t;
    t.start();
    while (w.isVisible() && t.elapsed() < 3000) QApplication::processEvents(QEventLoop::AllEvents, 20);
    check(!w.isVisible(), "the window closed");
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
