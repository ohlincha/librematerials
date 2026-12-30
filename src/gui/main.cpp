#include "app/theme.h"
#include "gui/mainwindow.h"
#include "gui/remote.h"

#include <QApplication>
#include <QIcon>
#include <QScreen>
#include <QStatusBar>
#include <QTimer>
#include <algorithm>

// Arguments: a project (.lmproj) or a sent sample (.lmsample), --example for the example sample, or --import FOLDER [--send FILE.lmsample];
// --compounds, --history: that page.
// The window listens for commands from outside from the start (librematerials-cli --remote; remote.h).
// Environment: LIBREMATERIALS_THEME (dark, light, system); LIBRE_SCREEN (open on that screen), LIBRE_MAXIMIZED=1.
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("LibreMaterials"));
    QApplication::setOrganizationName(QStringLiteral("LibreMaterials"));
    QApplication::setApplicationVersion(QStringLiteral(LIBREMATERIALS_VERSION));
    Theme::apply(&app, Theme::saved("LIBREMATERIALS_THEME"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/icon.png")));
    MainWindow w;
    const QStringList args = app.arguments();
    if (args.size() > 1 && args[1] == QLatin1String("--example")) w.showExample();
    else if (args.size() > 2 && args[1] == QLatin1String("--import")) QTimer::singleShot(0, &w, [&w, args] {
        w.importFolder(args[2]);
        if (const int k = int(args.indexOf(QStringLiteral("--send"))); k > 0 && k + 1 < args.size()) w.sendCopy(args[k + 1]);
    });
    else if (args.size() > 1) QTimer::singleShot(0, &w, [&w, f = args[1]] { w.openAny(f); });
    if (const int k = int(args.indexOf(QStringLiteral("--export"))); k > 0 && k + 1 < args.size()) {   // SAMPLE.lmsample or --example, then --export FILE.json|.txt
        if (args[1] != QLatin1String("--example") && !w.openAny(args[1])) return 1;
        return w.exportResults(args[k + 1]) ? 0 : 1;
    }
    if (QString why; qEnvironmentVariable("LIBREMATERIALS_SHOT").isEmpty() && !w.remote()->listen(&why)) w.statusBar()->showMessage(why, 10000);
    if (args.contains(QLatin1String("--history"))) QTimer::singleShot(0, &w, [&w] { w.setView(MainWindow::Compare); });   // after the file is open
    if (args.contains(QLatin1String("--compounds"))) QTimer::singleShot(0, &w, [&w] { w.setView(MainWindow::Compounds); });   // after the file is open
    if (const QString name = qEnvironmentVariable("LIBRE_SCREEN"); !name.isEmpty())
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == name) w.move(s->geometry().topLeft() + QPoint(40, 40));
    if (qEnvironmentVariableIntValue("LIBRE_MAXIMIZED")) {
        w.showMaximized();
        QTimer::singleShot(400, &w, [&w] { w.showMaximized(); });
    } else {
        w.show();
    }
    if (const QString size = qEnvironmentVariable("LIBREMATERIALS_SIZE"); !size.isEmpty())   // 1366x768, for the pictures
        w.setFixedSize(size.section(QLatin1Char('x'), 0, 0).toInt(), size.section(QLatin1Char('x'), 1).toInt());
    if (const QString shot = qEnvironmentVariable("LIBREMATERIALS_SHOT"); !shot.isEmpty()) {   // file.png,seconds: a picture, then quit (tests)
        if (qEnvironmentVariableIntValue("LIBREMATERIALS_EXAMPLE")) w.showExample();
        QTimer::singleShot(int(1000 * std::max(0.5, shot.section(QLatin1Char(','), 1).toDouble())), &w, [&w, shot] {
            w.grab().save(shot.section(QLatin1Char(','), 0, 0));
            QCoreApplication::exit();
        });
    }
    return app.exec();
}
