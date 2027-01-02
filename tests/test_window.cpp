// The window: the import list (several files to another sample), then the menus of the table on made-up files.
#include "gui/analyse.h"
#include "gui/flowchart.h"
#include "gui/importdialog.h"
#include "gui/mainwindow.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>
#include <cmath>
#include <cstdio>

static int failed = 0;
static void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}

static void write(const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(data);
}

// opens the table's menu on a row and triggers "menu ▸ item"; the menu's title as found is returned
static QString choose(QTableWidget *t, int row, const QString &menu, const QString &item) {
    QString title;
    QTimer::singleShot(100, t, [&] {
        auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!m) return;
        for (QAction *a : m->actions())
            if (a->menu() && a->text().contains(menu)) {
                title = a->text();
                for (QAction *b : a->menu()->actions()) if (b->text() == item) { b->trigger(); break; }
            }
        m->close();
    });
    emit t->customContextMenuRequested(QPoint(5, t->rowViewportPosition(row) + 3));
    return title;
}

int main(int argc, char **argv) {
    QTemporaryDir d;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, d.filePath("settings"));
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LibreMaterialsTest");
    QApplication::setApplicationName("test_window");

    QByteArray tga("Temperature (C)\tMass (mg)\n");
    for (int t = 30; t <= 800; ++t) tga += QByteArray::number(t) + '\t' + QByteArray::number(10 - 0.5 / (1 + std::exp(-(t - 460) / 10.0)), 'f', 5) + '\n';
    write(d.filePath("study/batch 1/TGA/run.txt"), tga);
    for (int b = 1; b <= 10; ++b) write(d.filePath(QStringLiteral("study/batch %1/notes.docx").arg(b)), "x" + QByteArray::number(b));
    write(d.filePath("study/batch 2/list.pdf"), "y");

    MainWindow w;
    w.resize(1366, 768);
    w.show();
    QTimer::singleShot(200, &w, [&] {   // the import list: two files to another sample at once
        auto *dlg = qobject_cast<ImportDialog *>(QApplication::activeModalWidget());
        check(dlg, "import list opens");
        if (!dlg) return;
        auto *t = dlg->findChild<QTableWidget *>();
        auto *set = [&] { for (auto *b : dlg->findChildren<QPushButton *>()) if (b->text() == "Set") return b; return (QPushButton *)nullptr; }();
        QComboBox *sample = nullptr;
        for (auto *c : dlg->findChildren<QComboBox *>()) if (c->isEditable()) sample = c;
        check(t->rowCount() == 12 && t->item(0, 2)->text() == "batch 1" && t->item(11, 2)->text() == "batch 10", "the sample of each file, 2 before 10");
        t->selectionModel()->select(t->model()->index(10, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        t->selectionModel()->select(t->model()->index(11, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        sample->setCurrentText("last two");
        set->click();
        check(t->item(10, 2)->text() == "last two" && t->item(11, 2)->text() == "last two" && t->item(9, 2)->text() == "batch 8", "several files set to a new sample");
        dlg->accept();
    });
    w.importFolder(d.filePath("study"));
    QApplication::processEvents();

    QTableWidget *table = nullptr, *compare = nullptr;
    for (auto *t : w.findChildren<QTableWidget *>())
        if (t->columnCount() == 6 && t->horizontalHeaderItem(5) && t->horizontalHeaderItem(5)->text() == "Notes") table = t;
    check(table && table->rowCount() == 2 && table->item(0, 0)->text() == "TGA", "Data shows the first sample");
    if (!table) return 1;

    choose(table, 0, "Gas of this run", "Air");
    bool air = false;
    QTimer::singleShot(100, table, [&] {
        if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
            for (QAction *a : m->actions()) if (a->menu() && a->text().contains("Gas")) for (QAction *b : a->menu()->actions()) air |= b->text() == "Air" && b->isChecked();
            m->close();
        }
    });
    emit table->customContextMenuRequested(QPoint(5, table->rowViewportPosition(0) + 3));
    check(air, "gas of a TGA run set in the menu and kept");

    auto *chart = w.findChild<FlowChart *>();
    check(chart && chart->minimumSizeHint().width() < 300, "samples nothing connects: two columns, not one long row");
    emit chart->clicked(1);
    check(table->rowCount() == 2, "batch 2: two files");
    table->selectAll();
    check(choose(table, 0, "belong to", "batch 3").contains("These 2") && table->rowCount() == 0, "two rows moved at once");
    emit chart->clicked(2);
    check(table->rowCount() == 3, "they are in batch 3");

    w.setView(MainWindow::Compare);
    for (auto *t : w.findChildren<QTableWidget *>()) if (t->columnCount() == 2 && t->horizontalHeaderItem(0) && t->horizontalHeaderItem(0)->text() == "Sample") compare = t;
    check(compare && compare->rowCount() == 9, "Compare: one row per sample");
    bool one = false, three = false;
    auto panel = [&](const QString &s) { for (auto *b : w.findChildren<QTextBrowser *>()) if (b->toPlainText().startsWith(s)) return true; return false; };
    if (compare) {
        compare->setCurrentCell(0, 0), one = panel("batch 1");
        compare->setCurrentCell(2, 0), three = panel("batch 3");
    }
    check(one && three, "Compare: the panel follows the sample");
    {   // analysed again: the sample chosen on import, never another one; a missing file is told
        lm::Measurement old, a, b;
        old.part = "A", old.summary = "earlier", a.part = "A", b.part = "B";
        check(sameSample({b, a}, old) && sameSample({b, a}, old)->part == "A", "again: the sample chosen on import");
        old.part.clear();
        check(!sameSample({b}, old), "again: an unnamed result is not replaced by a named sample");
        QFile::remove(d.filePath("study/batch 1/TGA/run.txt"));
        for (auto *act : w.findChildren<QAction *>()) if (act->text() == "&Analyse everything again") act->trigger();
        bool told = false;
        for (auto *l : w.findChildren<QLabel *>()) told |= l->text().contains("1 file(s) missing");
        check(told, "again: a missing file is counted and told");
    }
    {   // .dta: another program's file is said not to be read; a Gamry file is kept as electrochemistry
        write(d.filePath("dta/other.dta"), "X\tY\r\n1\t2\r\n");
        write(d.filePath("dta/gamry.dta"), "EXPLAIN\r\nTAG\tCV\r\n");
        const QVector<lm::Measurement> o = analyseFile(d.filePath("dta/other.dta"), lm::Technique::Echem, {});
        const QVector<lm::Measurement> g = analyseFile(d.filePath("dta/gamry.dta"), lm::Technique::Echem, {});
        check(o.size() == 1 && o[0].weightReason.startsWith("Not read: not a Gamry data file") && lm::resultLine(o[0]).startsWith("Not read"), ".dta of another program: not read, said plainly");
        check(g.size() == 1 && !g[0].weightReason.contains("Gamry"), "Gamry .dta: no such note");
    }
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
