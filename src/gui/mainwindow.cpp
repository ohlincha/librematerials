#include "gui/mainwindow.h"

#include "app/theme.h"
#include "gui/analyse.h"
#include "gui/flowchart.h"
#include "gui/flowlayout.h"
#include "gui/importdialog.h"
#include "gui/remote.h"
#include "link/codlink.h"
#include "link/pack.h"
#include "link/thermallink.h"
#include "core/evidence.h"
#include "core/example.h"
#include "core/formula.h"
#include "core/project.h"
#include "link/xrdlink.h"

#include "core/combine.h"

#include <QFontMetrics>
#include <QResizeEvent>
#include <QFile>
#include <QFileDialog>
#include <QBuffer>
#include <QSaveFile>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageBox>
#include <QApplication>
#include <QPlainTextEdit>
#include <QHash>
#include <QMap>
#include <QLineEdit>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QDialog>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDir>
#include <functional>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QMenu>
#include <QMimeData>
#include <QScrollArea>
#include <QShortcut>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

using namespace lm;

namespace {
QString seenText(Seen s) {
    switch (s) {
    case Seen::Present: return QStringLiteral("found");
    case Seen::Possible: return QStringLiteral("possible");
    case Seen::Hidden: return QStringLiteral("could be hidden");
    case Seen::Absent: return QStringLiteral("not found");
    }
    return {};
}

int weightRank(Weight w) { return w == Weight::Full ? 3 : w == Weight::WithCare ? 2 : w == Weight::NotChecked ? 1 : 0; }

// the statement measurement m makes about compound (the strongest, if it names it twice); null: says nothing
const Evidence *statement(const Measurement &m, const QString &compound) {
    const QString key = canonicalFormula(compound);
    const Evidence *best = nullptr;
    auto rank = [](Seen x) { return x == Seen::Present ? 3 : x == Seen::Possible ? 2 : x == Seen::Hidden ? 1 : 0; };
    for (const Evidence &e : m.evidence)
        if (canonicalFormula(e.compound) == key && (!best || rank(e.seen) > rank(best->seen) || (e.clear && !best->clear && e.seen == best->seen))) best = &e;
    return best;
}

bool isPicture(const QString &file) {
    static const QStringList ext{"tif", "tiff", "png", "jpg", "jpeg", "bmp", "gif"};
    return ext.contains(QFileInfo(file).suffix().toLower());
}

QColor answerColour(Answer a) {
    const Theme &th = Theme::current();
    switch (a) {
    case Answer::Present: return th.green;
    case Answer::RuledOut: return th.accent;
    case Answer::Open:
    case Answer::Undecided: return th.warn;
    case Answer::Disagree: return th.bad;
    case Answer::NoData: break;
    }
    return th.muted;
}

QString esc(const QString &s) { return s.toHtmlEscaped(); }

}  // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    // the top: the sample's name and what it is
    auto *central = new QWidget;
    auto *v = new QVBoxLayout(central);
    v->setContentsMargins(14, 10, 14, 6);
    v->setSpacing(8);
    auto *top = new QHBoxLayout;
    m_name = new QLabel;
    m_name->setFont(Theme::ui(20, QFont::DemiBold));
    m_kind = new QLabel;
    m_kind->setStyleSheet(QStringLiteral("color:%1").arg(Theme::current().muted.name()));
    top->addWidget(m_name);
    top->addSpacing(12);
    top->addWidget(m_kind, 1);
    m_viewTable = new QPushButton(QStringLiteral("Data"));
    m_viewStage = new QPushButton(QStringLiteral("Compounds"));
    m_viewHistory = new QPushButton(QStringLiteral("Compare"));
    int page = 0;
    for (QPushButton *b : {m_viewTable, m_viewStage, m_viewHistory}) {
        b->setCheckable(true);
        b->setProperty("chip", true);
        top->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, page] { setView(page); });
        ++page;
    }
    m_viewTable->setToolTip(QStringLiteral("The sample's measurements"));
    m_viewStage->setToolTip(QStringLiteral("What the measurements together say about each compound"));
    m_viewHistory->setToolTip(QStringLiteral("Every sample side by side"));
    v->addLayout(top);

    auto *split = new QSplitter(Qt::Horizontal);
    split->setChildrenCollapsible(false);

    // left: where each sample comes from
    m_left = new QWidget;
    auto *lv = new QVBoxLayout(m_left);
    lv->setContentsMargins(0, 0, 0, 0);
    auto *lt = new QLabel(QStringLiteral("SAMPLES"));
    lt->setProperty("section", true);
    lv->addWidget(lt);
    m_componentBox = new QComboBox;
    lv->addWidget(m_componentBox);
    connect(m_componentBox, &QComboBox::activated, this, [this](int c) {
        m_component = c;
        m_stage = 0;
        rebuildChart();
        setView(m_pages->currentIndex());
    });
    m_chart = new FlowChart;
    auto *box = new QScrollArea;
    box->setWidgetResizable(true);
    box->setFrameShape(QFrame::NoFrame);
    box->setWidget(m_chart);
    lv->addWidget(box, 1);
    connect(m_chart, &FlowChart::clicked, this, [this](int k) {
        showStage(m_component, k);
        if (m_pages->currentIndex() == Compare)
            if (const int at = int(m_histStages.indexOf(k)); at >= 0) m_histTurned ? m_history->setCurrentCell(at, 0) : m_history->setCurrentCell(std::max(0, m_history->currentRow()), at + 1);
    });
    m_left->setMinimumWidth(180);
    split->addWidget(m_left);

    // centre: the stage, its questions, the grid
    auto *mid = new QWidget;
    auto *midv = new QVBoxLayout(mid);
    midv->setContentsMargins(8, 0, 8, 0);
    m_pages = new QStackedWidget;
    // the shown sample: what it is and what can be done with it
    m_head = new QWidget;
    auto *hv = new QVBoxLayout(m_head);
    hv->setContentsMargins(0, 0, 0, 6);
    hv->setSpacing(4);
    m_stageTitle = new QLabel;
    m_stageTitle->setFont(Theme::ui(16, QFont::DemiBold));
    m_stageInfo = new QLabel;
    m_stageInfo->setStyleSheet(QStringLiteral("color:%1").arg(Theme::current().muted.name()));
    m_stageInfo->setWordWrap(true);
    auto *titleRow = new QHBoxLayout;
    titleRow->addWidget(m_stageTitle);
    m_editStage = new QPushButton(QStringLiteral("Edit…"));
    m_editStage->setProperty("chip", true);
    m_editStage->setProperty("small", true);
    m_editStage->setToolTip(QStringLiteral("Name, what was done, how it was prepared"));
    connect(m_editStage, &QPushButton::clicked, this, &MainWindow::editStage);
    titleRow->addWidget(m_editStage);
    titleRow->addStretch(1);
    m_made = new QPushButton(QStringLiteral("Made something from this…"));
    m_made->setProperty("chip", true);
    m_made->setProperty("small", true);
    m_made->setToolTip(QStringLiteral("Dried, mixed, cast, cycled …: a new sample that comes from this one"));
    connect(m_made, &QPushButton::clicked, this, &MainWindow::madeFrom);
    titleRow->addWidget(m_made);
    m_add = new QPushButton(QStringLiteral("Add data…"));
    m_add->setProperty("chip", true);
    m_add->setProperty("small", true);
    m_add->setToolTip(QStringLiteral("Measurement files for this sample; or drop them on the window"));
    connect(m_add, &QPushButton::clicked, this, &MainWindow::addData);
    titleRow->addWidget(m_add);
    hv->addLayout(titleRow);
    hv->addWidget(m_stageInfo);
    midv->addWidget(m_head);
    // its table: a row per measurement
    auto *tablePage = new QWidget;
    auto *tv = new QVBoxLayout(tablePage);
    tv->setContentsMargins(0, 0, 0, 0);
    m_table = new QTableWidget(0, 6);
    m_table->setHorizontalHeaderLabels({QStringLiteral("Method"), QStringLiteral("File"), QStringLiteral("Date"), QStringLiteral("Measured by"), QStringLiteral("Result"), QStringLiteral("Notes")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    m_table->verticalHeader()->setVisible(false);
    m_table->setShowGrid(false);
    m_table->setWordWrap(true);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int r, int) { showMeasurement(r); });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int r, int c) { if (c == 1) openFile(r); });
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {   // date, who, notes: typed in the table
        Measurement *x = measurementAt(it->row());
        if (!x || (it->column() != 2 && it->column() != 3 && it->column() != 5)) return;
        QString &to = it->column() == 2 ? x->date : it->column() == 3 ? x->by : x->note;
        if (to == it->text().trimmed()) return;
        to = it->text().trimmed();
        changed();
    });
    connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint &at) {
        const int r = m_table->rowAt(at.y());
        const Measurement *x = measurementAt(r);
        if (!x) return;
        QVector<int> chosen;
        for (const QModelIndex &i : m_table->selectionModel()->selectedIndexes()) if (!chosen.contains(i.row()) && measurementAt(i.row())) chosen << i.row();
        if (!chosen.contains(r)) m_table->setCurrentCell(r, 1), chosen = {r};
        QMenu menu;
        if (!x->file.isEmpty()) {
            menu.addAction(QStringLiteral("Open the file"), this, [this, r] { openFile(r); });
            QMenu *as = menu.addMenu(QStringLiteral("This is…"));
            for (int t = 0; t <= int(Technique::Other); ++t) {
                QAction *a = as->addAction(techniqueName(Technique(t)), this, [this, r, t] { setTechnique(r, Technique(t)); });
                a->setCheckable(true);
                a->setChecked(Technique(t) == x->technique);
            }
        }
        if (const auto &stages = m_material.components[m_component].stages; stages.size() > 1) {
            QMenu *to = menu.addMenu(chosen.size() > 1 ? QStringLiteral("These %1 belong to…").arg(chosen.size()) : QStringLiteral("Belongs to…"));
            for (int k = 0; k < stages.size(); ++k)
                if (k != m_stage) to->addAction(stages[k].name, this, [this, chosen, k] { moveMeasurements(chosen, k); });
        }
        if (x->technique == Technique::TGA && !m_example) {
            QMenu *gas = menu.addMenu(QStringLiteral("Gas of this run"));
            for (const auto &g : {qMakePair(QStringLiteral("N₂ or Ar"), QStringLiteral("inert")), qMakePair(QStringLiteral("Air"), QStringLiteral("air"))}) {
                QAction *a = gas->addAction(g.first, this, [this, r, g] { setGas(r, g.second); });
                a->setCheckable(true), a->setChecked(x->mass.atmosphere == g.second);
            }
        }
        menu.addAction(QStringLiteral("Remove from this sample"), this, &MainWindow::removeMeasurement);
        menu.exec(m_table->viewport()->mapToGlobal(at));
    });
    auto *del = new QShortcut(QKeySequence::Delete, m_table);
    del->setContext(Qt::WidgetShortcut);
    connect(del, &QShortcut::activated, this, &MainWindow::removeMeasurement);
    tv->addWidget(m_table, 1);
    m_more = new QPushButton;
    m_more->setProperty("chip", true);
    m_more->setProperty("small", true);
    connect(m_more, &QPushButton::clicked, this, [this] {
        m_showQuiet = !m_showQuiet;
        showTable();
    });
    tv->addWidget(m_more, 0, Qt::AlignLeft);
    m_hint = new QLabel(QStringLiteral("No measurements yet. Drop the files here, or use Add data."));
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setStyleSheet(QStringLiteral("color:%1").arg(Theme::current().muted.name()));
    tv->addWidget(m_hint, 1);
    m_pages->addWidget(tablePage);
    // what the measurements together say, per compound
    auto *stagePage = new QWidget;
    auto *mv = new QVBoxLayout(stagePage);
    mv->setContentsMargins(0, 0, 0, 0);
    mv->setSpacing(6);
    m_questions = new QWidget;
    auto *qh = new FlowLayout(m_questions);   // wraps to a second line when the window is narrow
    qh->setContentsMargins(0, 2, 0, 2);
    mv->addWidget(m_questions);
    m_grid = new QTableWidget;
    m_grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_grid->setSelectionMode(QAbstractItemView::SingleSelection);
    m_grid->verticalHeader()->setVisible(false);
    m_grid->setShowGrid(false);
    m_grid->setWordWrap(true);
    m_grid->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    struct Refit : QObject {   // rows and words follow the width of the table (its own, which a scroll bar does not change)
        std::function<void()> fit;
        using QObject::QObject;
        bool eventFilter(QObject *, QEvent *e) override {
            if (e->type() == QEvent::Resize && static_cast<QResizeEvent *>(e)->size().width() != static_cast<QResizeEvent *>(e)->oldSize().width()) QTimer::singleShot(0, this, fit);
            return false;
        }
    };
    auto *refit = new Refit(m_grid);
    refit->fit = [this] { fitGrid(); };
    m_grid->installEventFilter(refit);
    m_grid->horizontalHeader()->setHighlightSections(false);
    m_grid->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    connect(m_grid, &QTableWidget::currentCellChanged, this, [this](int r, int c) { showEvidence(r, c); });
    mv->addWidget(m_grid, 1);
    m_pages->addWidget(stagePage);
    // the history: every stage side by side
    m_history = new QTableWidget;
    m_history->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_history->setSelectionMode(QAbstractItemView::SingleSelection);
    m_history->verticalHeader()->setVisible(false);
    m_history->setShowGrid(false);
    m_history->setWordWrap(true);
    m_history->horizontalHeader()->setHighlightSections(false);
    m_history->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_history->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);   // never sideways: the stage columns share the width
    connect(m_history, &QTableWidget::currentCellChanged, this, [this](int r, int c) {
        const int nq = m_preset.questions.size();
        if (m_histTurned) {
            if (r < 0 || r >= m_histStages.size()) return;
            m_stage = m_histStages[r];
            m_chart->setCurrent(m_stage);
            return showSampleResults();
        }
        if (r < 0 || c < 1 || c - 1 >= m_histStages.size()) return;
        m_stage = m_histStages[c - 1];
        m_chart->setCurrent(m_stage);
        if (r < nq) showEvidenceFor(m_preset.questions[r].compound, -1);
        else if (r - nq < m_histRows.size()) showEvidenceFor(m_histRows[r - nq], -1);
    });
    m_pages->addWidget(m_history);
    for (QTableWidget *t : {m_table, m_history})   // the rows follow the column widths: no text cut after the window is laid out or resized
        connect(t->horizontalHeader(), &QHeaderView::sectionResized, t, [t] {
            if (t->property("fitting").toBool()) return;
            t->setProperty("fitting", true);
            QTimer::singleShot(0, t, [t] { t->resizeRowsToContents(), t->setProperty("fitting", false); });
        });
    midv->addWidget(m_pages, 1);
    // nothing open: the three ways to start
    m_empty = new QWidget;
    auto *ev = new QVBoxLayout(m_empty);
    ev->addStretch(1);
    auto start = [&](const QString &text, const QString &what, auto slot) {
        auto *b = new QPushButton(text);
        b->setMinimumWidth(320);
        connect(b, &QPushButton::clicked, this, slot);
        auto *l = new QLabel(what);
        l->setAlignment(Qt::AlignCenter);
        l->setStyleSheet(QStringLiteral("color:%1").arg(Theme::current().muted.name()));
        ev->addWidget(b, 0, Qt::AlignHCenter);
        ev->addWidget(l);
        ev->addSpacing(14);
    };
    start(QStringLiteral("New sample…"), QStringLiteral("Name it, then add its measurements"), [this] { newSample(); });
    start(QStringLiteral("Open…"), QStringLiteral("A project, or a sample someone sent"), [this] { openDialog(); });
    start(QStringLiteral("Example sample"), QStringLiteral("Simulated data, to try the program"), [this] { showExample(); });
    ev->addStretch(1);
    midv->addWidget(m_empty, 1);
    split->addWidget(mid);

    // right: the evidence
    auto *right = m_right = new QWidget;
    auto *rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    auto *rt = m_rightTitle = new QLabel(QStringLiteral("MEASUREMENT"));
    rt->setProperty("section", true);
    rv->addWidget(rt);
    m_evidence = new QTextBrowser;
    m_evidence->setOpenLinks(false);
    rv->addWidget(m_evidence, 1);
    right->setMinimumWidth(300);
    split->addWidget(right);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setStretchFactor(2, 0);
    split->setSizes({300, 800, 360});
    v->addWidget(split, 1);
    setCentralWidget(central);

    m_status = new QLabel;
    statusBar()->addWidget(m_status, 1);

    QMenu *file = m_fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    file->addAction(QStringLiteral("&New sample…"), QKeySequence::New, this, &MainWindow::newSample);
    file->addAction(QStringLiteral("New sample from a &folder…"), this, &MainWindow::newFromFolder);
    file->addAction(QStringLiteral("&Open…"), QKeySequence::Open, this, &MainWindow::openDialog);
    file->addAction(QStringLiteral("&Save"), QKeySequence::Save, this, [this] { save(false); });
    file->addAction(QStringLiteral("Save &as…"), QKeySequence::SaveAs, this, [this] { save(true); });
    file->addAction(QStringLiteral("E&xpected composition…"), this, &MainWindow::editComposition);
    file->addAction(QStringLiteral("Export &results…"), this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export results"), m_material.name + QStringLiteral(".json"), QStringLiteral("JSON (*.json);;Text (*.txt)"));
        if (!f.isEmpty() && !exportResults(f)) warn(QStringLiteral("Export results"), QStringLiteral("The file could not be written: ") + f);
    });
    file->addAction(QStringLiteral("&Make a copy to send…"), this, &MainWindow::sendDialog);
    file->addSeparator();
    file->addAction(QStringLiteral("&Analyse everything again"), this, &MainWindow::analyseAgain);
    file->addSeparator();
    file->addAction(QStringLiteral("&Example sample"), this, &MainWindow::showExample);
    file->addSeparator();
    file->addAction(QStringLiteral("&Quit"), QKeySequence::Quit, this, &QWidget::close);
    file->actions().last()->setMenuRole(QAction::QuitRole);
    Theme::addAppearanceMenu(menuBar(), this);
    for (QAction *a : menuBar()->actions())
        if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Settings")) {
            m_settingsMenu = a->menu();
            QMenu *refs = a->menu()->addMenu(QStringLiteral("XRD &references"));
            refs->addAction(QStringLiteral("&Search the open database (COD)…"), this, [this] {
                if (searchOpenDatabase(this)) referencesChanged();
            });
            refs->addAction(QStringLiteral("&For this sample…"), this, [this] {
                const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("Reference structures for this sample"), {}, QStringLiteral("Structures (*.cif *.dif *.txt *.csv)"));
                for (const QString &f : files) if (!m_material.structures.contains(f)) m_material.structures << f;
                if (!files.isEmpty()) analyseAgain(), changed();
            });
            refs->addAction(QStringLiteral("&Own folder…"), this, &MainWindow::chooseReferences);
        }
    QMenu *helpMenu = m_helpMenu = menuBar()->addMenu(QStringLiteral("&Help"));
    helpMenu->addAction(QStringLiteral("&Instructions"), this, [this] { help(QStringLiteral("instructions")); });
    helpMenu->addAction(QStringLiteral("&Methods and references"), this, [this] { help(QStringLiteral("methods")); });
    helpMenu->addSeparator();
    helpMenu->addAction(QStringLiteral("&About LibreMaterials"), this, &MainWindow::about);

    for (QWidget *w : std::initializer_list<QWidget *>{m_pages, m_head, m_viewTable, m_viewStage, m_viewHistory, m_left, m_right}) w->hide();
    setAcceptDrops(true);
    m_status->setText(QStringLiteral("No sample open"));
    refreshTitle();
    resize(1440, 820);
    m_remote = new Remote(this);
}

// A file (or a folder of XPS exports) that holds several samples: which one is this stage's? Asked, never guessed. Without a
// window (command line) all are kept, and the amounts say that the stage holds several samples. From outside: m_part.
QVector<Measurement> MainWindow::onePart(QVector<Measurement> got) {
    QStringList parts;
    for (const Measurement &m : got) if (!m.part.isEmpty() && !parts.contains(m.part)) parts << m.part;
    if (parts.size() < 2) return got;
    for (const QString &p : parts) if (!m_parts.contains(p)) m_parts << p;
    QString p;
    if (m_said) {
        if (!parts.contains(m_part)) return got;
        p = m_part;
    } else {
        if (!isVisible()) return got;
        const QString all = QStringLiteral("All of them (no amounts until each is in its own stage)");
        bool ok = false;
        p = QInputDialog::getItem(this, QStringLiteral("Several samples"), QStringLiteral("%1 holds %2 samples. Which one is this sample?").arg(QFileInfo(got[0].file).fileName()).arg(parts.size()),
                                  QStringList(parts) << all, 0, false, &ok);
        if (!ok || p == all) return got;
    }
    got.erase(std::remove_if(got.begin(), got.end(), [&](const Measurement &m) { return !m.part.isEmpty() && m.part != p; }), got.end());
    return got;
}

void MainWindow::warn(const QString &title, const QString &text) {
    if (m_said) *m_said += (m_said->isEmpty() ? QString() : QStringLiteral("\n")) + text;
    else QMessageBox::warning(this, title, text);
}

void MainWindow::about() {
    QMessageBox::about(this, QStringLiteral("About LibreMaterials"),
                       QStringLiteral("<b>LibreMaterials %1</b><br>One sample's evidence across techniques. Analysis only.<br><br>"
                                      "C. André Ohlin, Umeå University<br>MIT License")
                           .arg(QStringLiteral(LIBREMATERIALS_VERSION)));
}

void MainWindow::help(const QString &page) {
    QFile f(QStringLiteral(":/help/%1.html").arg(page));
    if (!f.open(QIODevice::ReadOnly)) return;
    auto *b = new QTextBrowser;
    b->setAttribute(Qt::WA_DeleteOnClose);
    b->setWindowTitle(page == QLatin1String("methods") ? QStringLiteral("Methods and references") : QStringLiteral("Instructions"));
    b->setOpenExternalLinks(true);
    b->setHtml(QString::fromUtf8(f.readAll()));
    b->resize(720, 640);
    b->show();
}

void MainWindow::showExample() {
    if (okToReplace()) setMaterial(exampleMaterial(measureXrdExample(), measureXrdExample(true), measureTgaExampleInert(), measureTgaExampleAir(), measureTgaExampleCycled()), {}, true);
}

void MainWindow::newFromFolder() {
    if (!okToReplace()) return;
    const QString last = QSettings().value(QStringLiteral("files/last"), QDir::homePath()).toString();
    const QString folder = QFileDialog::getExistingDirectory(this, QStringLiteral("The sample's folder"), last);
    if (!folder.isEmpty()) importFolder(folder);
}

void MainWindow::importFolder(const QString &folder) {
    ImportDialog d(folder, this);
    if (const QString shot = qEnvironmentVariable("LIBREMATERIALS_IMPORT_SHOT"); !shot.isEmpty())   // screenshots
        QTimer::singleShot(1500, &d, [&d, shot] {
            d.grab().save(shot);
            d.accept();
        });
    if (d.exec() != QDialog::Accepted) return;
    importRows(folder, d.rows(), d.name(), d.chemistry());
}

void MainWindow::importRows(const QString &folder, QVector<ImportRow> rows, const QString &name, const QString &chemistry) {
    QSettings().setValue(QStringLiteral("files/last"), folder);
    int same = 0;
    {   // copies of a file (same name, same content) once
        QHash<QString, QVector<ImportRow>> seen;
        auto hash = [](const QString &p) {
            QFile f(p);
            QCryptographicHash h(QCryptographicHash::Md5);
            return f.open(QIODevice::ReadOnly) && h.addData(&f) ? h.result() : QByteArray();
        };
        auto sameSides = [&](const ImportRow &a, const ImportRow &b) {   // an experiment's other files count too
            if (a.sidecars.size() != b.sidecars.size()) return false;
            const QDir da = QFileInfo(a.path).dir(), db = QFileInfo(b.path).dir();
            for (const QString &x : a.sidecars) {
                const QString y = db.filePath(da.relativeFilePath(x));
                if (!b.sidecars.contains(y) || QFileInfo(x).size() != QFileInfo(y).size() || hash(x) != hash(y)) return false;
            }
            return true;
        };
        rows.removeIf([&](const ImportRow &r) {
            const QFileInfo f(r.path);
            QVector<ImportRow> &l = seen[f.fileName() + QLatin1Char('/') + QString::number(f.size()) + QLatin1Char('/') + r.stage];
            for (const ImportRow &other : l)
                if (const QByteArray a = hash(r.path); !a.isEmpty() && a == hash(other.path) && sameSides(r, other)) return ++same, true;
            l << r;
            return false;
        });
    }
    const QStringList stages = importStages(rows);
    Material m;
    m.name = name.isEmpty() ? folderSampleName(folder) : name;
    m.chemistry = chemistry;
    Component c;
    c.name = QStringLiteral("material");
    for (int i = 0; i < stages.size(); ++i) {
        Stage s;
        s.name = stages[i];
        Specimen sp;
        sp.name = QStringLiteral("specimen");
        s.specimens << sp;
        c.stages << s;
    }
    // each file analysed by its program's core; files no core reads are kept, without evidence
    QMap<QPair<int, QString>, QStringList> xps;
    QHash<QString, QStringList> xpsSide;
    QProgressDialog progress(QStringLiteral("Analysing…"), QStringLiteral("Stop"), 0, rows.size(), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    for (int i = 0; i < rows.size(); ++i) {
        progress.setValue(i);
        if (progress.wasCanceled()) break;
        const ImportRow &r = rows[i];
        const int si = std::max(0, int(stages.indexOf(r.stage)));
        if (r.technique == Technique::XPS) {   // with the others of its folder and sample, below
            xps[qMakePair(si, QFileInfo(r.path).absolutePath())] << r.path;
            xpsSide[r.path] = r.sidecars;
            continue;
        }
        for (const Measurement &x : onePart(analyseFile(r.path, r.technique, r.sidecars))) c.stages[si].specimens[0].measurements << x;
    }
    if (!progress.wasCanceled())
        for (auto it = xps.cbegin(); it != xps.cend(); ++it) c.stages[it.key().first].specimens[0].measurements << onePart(analyseXps(it.value(), xpsSide));
    progress.setValue(rows.size());
    if (c.stages.size() == 1 && c.stages[0].name == folderSampleName(folder)) c.stages[0].name = m.name;   // the name typed in the dialog
    m.components << c;
    setMaterial(m, {}, false);
    changed();
    if (same) m_status->setText(m_status->text() + QStringLiteral(" · %1 copies of files left out").arg(same));
}

void MainWindow::openDialog() {
    if (!okToReplace()) return;
    const QString dir = QSettings().value(QStringLiteral("files/last"), QDir::homePath()).toString();
    const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Open a project"), dir,
                                                   QStringLiteral("LibreMaterials samples (*.lmproj *.lmsample);;All files (*)"));
    if (!f.isEmpty()) openAny(f);
}

// a newer version's entries of a measurement that is analysed again: kept, but not its old values of what is analysed now
static QJsonObject analysedExtra(QJsonObject extra) {
    extra.remove(QStringLiteral("weight")), extra.remove(QStringLiteral("redo"));
    return extra;
}

bool MainWindow::openProject(const QString &path) {
    Material m;
    QString err;
    if (!loadProject(path, &m, &err)) {
        warn(QStringLiteral("Open"), QStringLiteral("%1 could not be opened: %2").arg(QFileInfo(path).fileName(), err));
        return false;
    }
    QSettings().setValue(QStringLiteral("files/last"), QFileInfo(path).absolutePath());
    setMaterial(m, path, m.simulated);   // a saved example opens as the example, marked simulated
    int missing = 0;
    for (const Component &c : m.components) for (const Stage &s : c.stages) for (const Specimen &sp : s.specimens) for (const Measurement &x : sp.measurements) missing += !x.stale.isEmpty();
    QStringList say;
    if (!m.notShown.isEmpty()) say << notShownText(m);
    if (missing) say << QStringLiteral("%1 file(s) not where the project says they are: their earlier results are kept but no longer count in the amounts; remove them or find the files.").arg(missing);
    if (!say.isEmpty()) m_status->setText(say.join(QStringLiteral(" · ")));
    return true;
}

bool MainWindow::save(bool askName) {
    if (m_material.components.isEmpty()) return false;
    QString path = m_path;
    if (askName || path.isEmpty()) {
        const QString dir = QSettings().value(QStringLiteral("files/last"), QDir::homePath()).toString();
        path = QFileDialog::getSaveFileName(this, QStringLiteral("Save the project"),
                                            dir + QLatin1Char('/') + m_material.name.section(QLatin1Char(':'), -1).trimmed() + QStringLiteral(".lmproj"),
                                            QStringLiteral("LibreMaterials projects (*.lmproj)"));
        if (path.isEmpty()) return false;
        if (!path.endsWith(QLatin1String(".lmproj"))) path += QStringLiteral(".lmproj");
    }
    return saveTo(path);
}

bool MainWindow::saveTo(const QString &path, const Put &put) {
    QString err;
    if (put) {
        if (!put(projectData(m_material, path))) return false;
    } else if (!saveProject(m_material, path, &err)) {
        warn(QStringLiteral("Save"), QStringLiteral("Not saved: %1").arg(err));
        return false;
    }
    m_path = path;
    m_example = m_material.simulated;   // a saved copy of the example is still simulated
    m_dirty = false;
    QSettings().setValue(QStringLiteral("files/last"), QFileInfo(path).absolutePath());
    refreshTitle();
    return true;
}

void MainWindow::refreshTitle() {
    QString t = QStringLiteral("LibreMaterials");
    if (m_dirty) t = QStringLiteral("* ") + t;
    if (!m_path.isEmpty()) t = QFileInfo(m_path).fileName() + (m_example ? QStringLiteral(" (simulated)") : QString()) + QStringLiteral(" · ") + t;
    else if (m_example) t = QStringLiteral("Example sample · ") + t;
    setWindowTitle(t);
}

void MainWindow::setMaterial(const Material &m, const QString &path, bool example) {
    m_material = m;
    setSampleStructures(m.structures);
    m_path = path;
    m_example = example;
    m_dirty = false;
    m_preset = presetFor(m.chemistry);
    m_name->setText(m.name);
    QStringList kind;
    kind << (m.type == SampleType::Cell ? QStringLiteral("cell")
             : m.type == SampleType::ReferenceSheet ? QStringLiteral("reference sheet") : QStringLiteral("material"));
    if (!m_preset.title.isEmpty()) kind << m_preset.title;
    else if (!m.chemistry.isEmpty()) kind << m.chemistry;
    if (!m.maker.isEmpty() && m.maker != QLatin1String("example")) kind << m.maker;
    m_kind->setText(kind.join(QStringLiteral(" · ")));
    m_empty->hide();
    for (QWidget *w : std::initializer_list<QWidget *>{m_pages, m_head, m_viewTable, m_viewStage, m_right}) w->show();
    m_component = m_stage = 0;
    m_showQuiet = false;
    rebuildChart();
    setView(m_viewHistory->isHidden() && m_pages->currentIndex() == Compare ? Table : m_pages->currentIndex());
    changed();
    m_dirty = false;
    refreshTitle();
}

void MainWindow::changed() {
    m_dirty = true;
    ++m_revision;
    int stages = 0, meas = 0;
    for (const Component &c : m_material.components)
        for (const Stage &s : c.stages) {
            ++stages;
            for (const Specimen &sp : s.specimens) meas += sp.measurements.size();
        }
    m_status->setText(QStringLiteral("%1%2 sample%3 · %4 measurement%5")
                          .arg(m_example ? QStringLiteral("Example sample (simulated) · ") : QString())
                          .arg(stages).arg(stages == 1 ? "" : "s").arg(meas).arg(meas == 1 ? "" : "s"));
    refreshTitle();
}

void MainWindow::rebuildChart() {
    if (m_component >= m_material.components.size()) return;
    const Component &c = m_material.components[m_component];
    m_componentBox->clear();
    for (const Component &k : m_material.components) m_componentBox->addItem(k.name);
    m_componentBox->setCurrentIndex(m_component);
    m_componentBox->setVisible(m_material.components.size() > 1);
    m_chart->setComponent(&c);
    m_chart->setCurrent(m_stage);
    // a sample nothing was made from: no chart, no comparison
    m_left->setVisible(m_material.components.size() > 1 || c.stages.size() > 1);
    m_viewHistory->setVisible(c.stages.size() > 1);
}

// --- the table ---------------------------------------------------------------------------------------------------

Measurement *MainWindow::measurementAt(int row) {
    if (row < 0 || row >= m_tableRows.size() || m_component >= m_material.components.size()) return nullptr;
    Component &c = m_material.components[m_component];
    if (m_stage < 0 || m_stage >= c.stages.size()) return nullptr;
    const auto [sp, k] = m_tableRows[row];
    if (sp >= c.stages[m_stage].specimens.size() || k >= c.stages[m_stage].specimens[sp].measurements.size()) return nullptr;
    return &c.stages[m_stage].specimens[sp].measurements[k];
}

void MainWindow::showTable() {
    const Theme &th = Theme::current();
    const Stage &s = m_material.components[m_component].stages[m_stage];
    const int keep = m_table->currentRow();
    m_tableRows.clear();
    {
        const QSignalBlocker b(m_table);
        for (int sp = 0; sp < s.specimens.size(); ++sp)
            for (int k = 0; k < s.specimens[sp].measurements.size(); ++k) m_tableRows << qMakePair(sp, k);
        // rows that say something first; files only kept below
        auto quiet = [&](const QPair<int, int> &a) {
            const Measurement &x = s.specimens[a.first].measurements[a.second];
            return x.evidence.isEmpty() && x.summary.isEmpty();
        };
        std::stable_sort(m_tableRows.begin(), m_tableRows.end(), [&](const auto &a, const auto &b) {
            const auto &x = s.specimens[a.first].measurements[a.second], &y = s.specimens[b.first].measurements[b.second];
            return quiet(a) != quiet(b) ? !quiet(a) : int(x.technique) < int(y.technique);
        });
        // files without a result (pictures, formats no program reads) stay behind a button, unless there is nothing else
        int silent = 0;
        for (const auto &a : m_tableRows) {
            const Measurement &x = s.specimens[a.first].measurements[a.second];
            silent += quiet(a) && x.note.isEmpty() && (x.technique == Technique::Other || x.weightReason.isEmpty() || isPicture(x.file));
        }
        const bool fold = silent > 3 && silent < m_tableRows.size();
        if (fold && !m_showQuiet)
            m_tableRows.removeIf([&](const QPair<int, int> &a) {
                const Measurement &x = s.specimens[a.first].measurements[a.second];
                return quiet(a) && x.note.isEmpty() && (x.technique == Technique::Other || x.weightReason.isEmpty() || isPicture(x.file));
            });
        m_more->setVisible(fold);
        m_more->setText(m_showQuiet ? QStringLiteral("Hide files without a result") : QStringLiteral("Show %1 files without a result").arg(silent));
        m_table->setRowCount(0);
        m_table->setRowCount(m_tableRows.size());
        for (int r = 0; r < m_tableRows.size(); ++r) {
            const Measurement &x = s.specimens[m_tableRows[r].first].measurements[m_tableRows[r].second];
            const QStringList v{x.technique == Technique::Other ? QStringLiteral("?") : techniqueName(x.technique), QFileInfo(x.file).fileName(), x.date, x.by, resultLine(x, m_preset.compounds), x.note};
            for (int c = 0; c < v.size(); ++c) {
                auto *it = new QTableWidgetItem(v[c]);
                it->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
                if (c == 0 || c == 1 || c == 4) it->setFlags(it->flags() & ~Qt::ItemIsEditable);
                m_table->setItem(r, c, it);
            }
            m_table->item(r, 0)->setFont(Theme::ui(14, QFont::DemiBold));
            if (x.technique == Technique::Other) m_table->item(r, 0)->setToolTip(QStringLiteral("Right-click ▸ This is… to say which method it is"));
            m_table->item(r, 1)->setToolTip(QDir::toNativeSeparators(x.file) + QStringLiteral("\nDouble-click to open"));
            m_table->item(r, 4)->setForeground(x.weight == Weight::NotReportable ? th.bad : x.evidence.isEmpty() && x.summary.isEmpty() ? th.muted : x.weight == Weight::WithCare ? th.warn : th.text);
        }
        QHeaderView *h = m_table->horizontalHeader();
        for (int c = 0; c < 6; ++c) h->setSectionResizeMode(c, c == 0 || c == 2 ? QHeaderView::ResizeToContents : QHeaderView::Stretch);
        h->setSectionResizeMode(3, QHeaderView::Interactive);
        m_table->setColumnWidth(3, 96);
        h->setSectionResizeMode(1, QHeaderView::Interactive);
        m_table->setColumnWidth(1, 210);
        h->setSectionResizeMode(5, QHeaderView::Interactive);
        m_table->setColumnWidth(5, 100);
        m_table->resizeRowsToContents();
    }
    m_table->setVisible(!m_tableRows.isEmpty());
    m_hint->setVisible(m_tableRows.isEmpty());
    if (m_tableRows.isEmpty()) m_more->hide(), m_evidence->clear();
    else {
        const int r = std::clamp(keep, 0, int(m_tableRows.size()) - 1);
        const QSignalBlocker b(m_table);
        m_table->setCurrentCell(r, 1);
        showMeasurement(r);
    }
}

void MainWindow::showMeasurement(int row) {
    if (m_pages->currentIndex() != Table) return;
    const Measurement *x = measurementAt(row);
    if (!x) return;
    const Theme &th = Theme::current();
    const Specimen &sp = m_material.components[m_component].stages[m_stage].specimens[m_tableRows[row].first];
    auto line = [&](const QString &html, const QColor &c) { return QStringLiteral("<p style='margin:2px 0;color:%1'>%2</p>").arg(c.name(), html); };
    QString h = QStringLiteral("<h2 style='margin:0'>%1</h2>").arg(x->technique == Technique::Other ? QStringLiteral("Method not known") : techniqueName(x->technique)) + line(esc(QFileInfo(x->file).fileName()), th.muted);
    if (x->technique == Technique::Other) h += line(QStringLiteral("Right-click the row ▸ This is… to say which."), th.text);
    if (!x->file.isEmpty() && !m_example && !QFileInfo::exists(x->file)) h += line(QStringLiteral("The file is not where the project says it is."), th.warn);
    if (x->weight != Weight::NotChecked || !x->weightReason.isEmpty())
        h += QStringLiteral("<p><b style='color:%1'>%2</b>%3</p>")
                 .arg((x->weight == Weight::Full ? th.green : x->weight == Weight::WithCare ? th.warn : x->weight == Weight::NotReportable ? th.bad : th.muted).name(),
                      x->evidence.isEmpty() && x->weight == Weight::NotChecked ? QString() : verdictText(*x),
                      x->weightReason.isEmpty() ? QString() : (x->evidence.isEmpty() && x->weight == Weight::NotChecked ? QString() : QStringLiteral(": ")) + esc(x->weightReason));
    if (!x->summary.isEmpty()) h += QStringLiteral("<p>%1</p>").arg(esc(x->summary));
    if (!x->todo.isEmpty()) h += QStringLiteral("<p><b>To do:</b> %1</p>").arg(esc(x->todo));
    if (x->amountWeight != Weight::NotChecked)   // the second answer of XPS
        h += QStringLiteral("<p><b style='color:%1'>Amounts (at.%): %2</b>%3%4</p>")
                 .arg((x->amountWeight == Weight::Full ? th.green : x->amountWeight == Weight::WithCare ? th.warn : th.bad).name(), esc(x->amountVerdict),
                      x->amountReason.isEmpty() ? QString() : QStringLiteral(": ") + esc(x->amountReason),
                      x->amountTodo.isEmpty() ? QString() : QStringLiteral("<br><b>To do:</b> ") + esc(x->amountTodo));
    if (x->redo != Redo::None && x->todo.isEmpty())
        h += QStringLiteral("<p><b>To do:</b> %1</p>").arg(x->redo == Redo::Refit ? QStringLiteral("refit; the data are good") : QStringLiteral("measure again"));
    for (const auto &group : {qMakePair(Seen::Present, QStringLiteral("Found")), qMakePair(Seen::Possible, QStringLiteral("Could be there")),
                              qMakePair(Seen::Hidden, QStringLiteral("Could be hidden"))}) {
        QString l;
        for (const Evidence &e : x->evidence)
            if (e.seen == group.first) l += QStringLiteral("<p style='margin:2px 0 2px 8px'><b>%1</b>%2</p>").arg(esc(prettyFormula(e.compound)), e.detail.isEmpty() ? QString() : QStringLiteral(": ") + esc(e.detail));
        if (!l.isEmpty()) h += QStringLiteral("<p style='margin:10px 0 2px 0;color:%1'>%2</p>").arg(th.muted.name(), group.second) + l;
    }
    QStringList absent;   // names only: the reasons are one click away in Compounds
    for (const Evidence &e : x->evidence) if (e.seen == Seen::Absent) absent << esc(prettyFormula(e.compound));
    absent.removeDuplicates();   // two references for one compound
    if (!absent.isEmpty()) h += QStringLiteral("<p style='margin:10px 0 2px 0;color:%1'>Looked for, not found</p><p style='margin:2px 0 2px 8px'>%2</p>").arg(th.muted.name(), absent.join(QStringLiteral(", ")));
    if (const QString sc = techniqueScope(x->technique); !sc.isEmpty() && !x->evidence.isEmpty()) h += line(QStringLiteral("<br>%1 sees %2.").arg(techniqueName(x->technique), esc(sc)), th.muted);
    QStringList prep;
    if (!sp.prep.isEmpty()) prep << sp.prep.join(QStringLiteral(", "));
    if (!sp.recipe.isEmpty()) prep << sp.recipe;
    if (!prep.isEmpty()) h += line(QStringLiteral("Prepared: ") + esc(prep.join(QStringLiteral("; "))), th.muted);
    QStringList cond;
    for (const Field &f : x->conditions) cond << esc(f.name) + QStringLiteral(" ") + esc(f.value);
    if (!cond.isEmpty()) h += line(cond.join(QStringLiteral(" · ")), th.muted);
    m_evidence->setHtml(h);
}

void MainWindow::openFile(int row) {
    const Measurement *x = measurementAt(row);
    if (!x || x->file.isEmpty()) return;
    if (!QFileInfo::exists(x->file)) {
        m_status->setText(m_example ? QStringLiteral("The example has no files") : QStringLiteral("Not found: %1").arg(QDir::toNativeSeparators(x->file)));
        return;
    }
    // a sample can come from someone else: only data, pictures and documents are handed to the system; for anything else
    // (programs, scripts, shortcuts) the folder opens
    static const QStringList fine{"brml", "raw", "xrdml", "xy", "mdi", "ras", "uxd", "wdf", "spc", "dpt", "0", "ndax", "nda", "dta", "vms", "oip", "opju", "opj", "txt", "csv", "dat",
                                  "xlsx", "docx", "pptx", "pdf", "tif", "tiff", "png", "jpg", "jpeg", "bmp", "gif", "cif", "json", "msa", "emsa", "mpr", "mpt", "dm3", "dm4", "emd"};
    const QFileInfo f(x->file);
    if (fine.contains(f.suffix().toLower()) && !f.isSymLink()) QDesktopServices::openUrl(QUrl::fromLocalFile(f.absoluteFilePath()));
    else QDesktopServices::openUrl(QUrl::fromLocalFile(f.absolutePath()));
}

void MainWindow::removeMeasurement() {
    const int r = m_table->currentRow();
    const Measurement *x = measurementAt(r);
    if (!x) return;
    if (QMessageBox::question(this, QStringLiteral("Remove"), QStringLiteral("Remove %1 from this sample? The file itself stays where it is.").arg(QFileInfo(x->file).fileName())) != QMessageBox::Yes) return;
    removeRow(r);
}

void MainWindow::removeRow(int r) {
    if (!measurementAt(r)) return;
    const auto at = m_tableRows[r];
    m_material.components[m_component].stages[m_stage].specimens[at.first].measurements.remove(at.second);
    rebuildChart();
    showTable();
    changed();
}

void MainWindow::chooseReferences() {
    const QString now = xrdReferenceFolder();
    QMessageBox q(QMessageBox::NoIcon, QStringLiteral("XRD references"),
                  now.isEmpty() ? QStringLiteral("XRD scans are compared with the built-in structures. Choose a folder with your own CIFs or cards to add them.")
                                : QStringLiteral("XRD scans are also compared with your own structures in\n%1").arg(QDir::toNativeSeparators(now)), QMessageBox::Close, this);
    auto *pick = q.addButton(QStringLiteral("Choose a folder…"), QMessageBox::ActionRole);
    QAbstractButton *none = now.isEmpty() ? nullptr : q.addButton(QStringLiteral("Built-in only"), QMessageBox::ActionRole);
    q.exec();
    if (q.clickedButton() == pick) {
        const QString d = QFileDialog::getExistingDirectory(this, QStringLiteral("Folder with CIFs or cards"), now.isEmpty() ? QDir::homePath() : now);
        if (d.isEmpty()) return;
        QSettings().setValue(QStringLiteral("xrd/references"), d);
    } else if (none && q.clickedButton() == none) {
        QSettings().remove(QStringLiteral("xrd/references"));
    } else {
        return;
    }
    referencesChanged();
}

void MainWindow::referencesChanged() {
    if (!m_material.components.isEmpty() && !m_example) analyseAgain();
}

void MainWindow::setGas(int row, const QString &gas) {
    Measurement *old = measurementAt(row);
    if (!old) return;
    const QVector<Measurement> got = analyseFile(old->file, Technique::TGA, old->sidecars, gas);
    if (got.isEmpty() || got[0].mass.atmosphere != gas) return warn(QStringLiteral("Gas of this run"), got.isEmpty() ? QStringLiteral("The run could not be read again.") : got[0].weightReason);
    Measurement now = got[0];
    now.by = old->by, now.note = old->note, now.extra = analysedExtra(old->extra);
    if (!old->date.isEmpty()) now.date = old->date;
    *old = now;
    rebuildChart();
    showStage(m_component, m_stage);
    changed();
}

void MainWindow::analyseAgain() {   // after new references or a newer version; what was typed stays
    setSampleStructures(m_material.structures);
    if (m_example || m_material.components.isEmpty()) return;
    int total = 0, done = 0, missing = 0, other = 0, unread = 0;
    QHash<QString, QVector<Measurement>> cache;
    for (const Component &c : m_material.components) for (const Stage &s : c.stages) for (const Specimen &sp : s.specimens) total += int(sp.measurements.size());
    QProgressDialog progress(QStringLiteral("Analysing…"), QStringLiteral("Stop"), 0, total, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    for (Component &c : m_material.components)
        for (Stage &s : c.stages)
            for (Specimen &sp : s.specimens) {
                for (Measurement &x : sp.measurements) {
                    progress.setValue(done++);
                    if (progress.wasCanceled() || x.file.isEmpty() || x.technique == Technique::Other) continue;
                    const bool had = hasResult(x);
                    if (!QFileInfo::exists(x.file)) { missing += had; x.stale = QStringLiteral("file missing"); continue; }
                    const QString gas = x.mass.typed ? x.mass.atmosphere : QString();
                    const QString key = gas + x.file + QLatin1Char('\n') + x.sidecars.join(QLatin1Char('\n')) + QLatin1Char('\n') + QString::number(int(x.technique));
                    if (!cache.contains(key))   // a file with several samples is read once
                        cache[key] = x.technique == Technique::XPS ? analyseXps(QStringList{x.file} + x.sidecars) : analyseFile(x.file, x.technique, x.sidecars, gas);
                    const QVector<Measurement> &got = cache[key];
                    const Measurement *mine = sameSample(got, x);   // the sample chosen on import, never another one
                    if (!mine) { other += had; x.stale = QStringLiteral("the file no longer holds this sample"); continue; }
                    if (had && !hasResult(*mine) && mine->weight != Weight::NotReportable && mine->amountWeight == Weight::NotChecked) {   // no longer readable: what was there stays
                        ++unread;
                        x.stale = QStringLiteral("file not readable");
                        continue;
                    }
                    Measurement g = *mine;
                    g.file = x.file, g.sidecars = x.sidecars, g.by = x.by, g.note = x.note, g.extra = analysedExtra(x.extra);
                    if (!x.date.isEmpty()) g.date = x.date;
                    x = g;
                }
            }
    progress.setValue(total);
    rebuildChart();
    setView(m_pages->currentIndex());
    changed();
    QStringList why;
    if (missing) why << QStringLiteral("%1 file(s) missing").arg(missing);
    if (other) why << QStringLiteral("%1 file(s) no longer hold this sample").arg(other);
    if (unread) why << QStringLiteral("%1 file(s) not readable").arg(unread);
    if (!why.isEmpty()) m_status->setText(QStringLiteral("Not analysed again: %1. Their earlier results are kept but no longer count in the amounts; remove them or find the files.").arg(why.join(QStringLiteral(", "))));
}

void MainWindow::moveMeasurements(const QVector<int> &rows, int stage) {
    Component &c = m_material.components[m_component];
    if (stage < 0 || stage >= c.stages.size() || stage == m_stage) return;
    QVector<QPair<int, int>> at;
    for (int r : rows) if (measurementAt(r)) at << qMakePair(int(m_tableRows[r].first), int(m_tableRows[r].second));
    std::sort(at.begin(), at.end());
    at.erase(std::unique(at.begin(), at.end()), at.end());   // a row given twice is moved once
    if (c.stages[stage].specimens.isEmpty()) c.stages[stage].specimens << Specimen{QStringLiteral("specimen"), {}, {}, {}};
    for (const auto &a : at) c.stages[stage].specimens.first().measurements << c.stages[m_stage].specimens[a.first].measurements[a.second];
    for (auto a = at.crbegin(); a != at.crend(); ++a) c.stages[m_stage].specimens[a->first].measurements.remove(a->second);
    rebuildChart();
    showTable();
    changed();
}

void MainWindow::setTechnique(int row, Technique t) {
    Measurement *x = measurementAt(row);
    if (!x || x->technique == t) return;
    QVector<Measurement> got = analyseFile(x->file, t, x->sidecars);
    for (Measurement &g : got) g.date = x->date, g.by = x->by, g.note = x->note;
    if (!got.isEmpty()) got[0].extra = analysedExtra(x->extra), got[0].extra.remove(QStringLiteral("technique"));
    const auto at = m_tableRows[row];
    auto &ms = m_material.components[m_component].stages[m_stage].specimens[at.first].measurements;
    ms[at.second] = got.takeFirst();
    for (int k = 0; k < got.size(); ++k) ms.insert(at.second + 1 + k, got[k]);
    rebuildChart();
    showTable();
    changed();
}

void MainWindow::addData() {
    const QString last = QSettings().value(QStringLiteral("files/last"), QDir::homePath()).toString();
    addFiles(QFileDialog::getOpenFileNames(this, QStringLiteral("Measurements of %1").arg(m_stageTitle->text()), last));
}

void MainWindow::addFiles(const QStringList &files) {
    if (files.isEmpty() || m_component >= m_material.components.size()) return;
    Stage &s = m_material.components[m_component].stages[m_stage];
    if (s.specimens.isEmpty()) s.specimens << Specimen{QStringLiteral("specimen"), {}, {}, {}};
    QSettings().setValue(QStringLiteral("files/last"), QFileInfo(files.first()).absolutePath());
    // pictures and text exports with a data file's name go with it, as when a folder is read
    static const QStringList side{"txt", "jpg", "jpeg", "png", "bmp", "tif", "tiff", "log", "ini"};
    auto stem = [](const QString &f) { return (QFileInfo(f).absolutePath() + QLatin1Char('/') + QFileInfo(f).completeBaseName()).toLower(); };
    auto isSide = [&](const QString &f) { return side.contains(QFileInfo(f).suffix().toLower()); };
    QStringList mains, have;
    for (const Specimen &sp : s.specimens) for (const Measurement &x : sp.measurements) have << x.file << x.sidecars;
    auto rankOf = [&](const QString &f) { return !isSide(f) ? 0 : isPicture(f) ? 2 : 1; };   // data, its text export, its picture
    QStringList order = files;
    std::stable_sort(order.begin(), order.end(), [&](const QString &a, const QString &b) { return rankOf(a) < rankOf(b); });
    QHash<QString, QStringList> given;   // a row's file -> the files that go with it
    for (const QString &g : order) {
        const QString f = QFileInfo(g).absoluteFilePath();
        QString to;
        if (rankOf(f) > 0)
            for (const QString &m : mains) if (stem(m) == stem(f) && rankOf(m) < rankOf(f)) { to = m; break; }
        if (to.isEmpty()) mains << f;
        else given[to] << f;
    }
    QProgressDialog progress(QStringLiteral("Analysing…"), QStringLiteral("Stop"), 0, int(mains.size()), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    int already = 0, unknown = 0;
    QMap<QString, QStringList> xps;
    for (int i = 0; i < mains.size(); ++i) {
        progress.setValue(i);
        if (progress.wasCanceled()) break;
        const QString f = mains[i];
        if (have.contains(f)) { ++already; continue; }
        QStringList with = given.value(f);
        if (!isSide(f))
            for (const QFileInfo &g : QFileInfo(f).dir().entryInfoList(QDir::Files))
                if (isSide(g.filePath()) && stem(g.filePath()) == stem(f) && !with.contains(g.absoluteFilePath())) with << g.absoluteFilePath();
        // the method from the file and its two nearest folders ("XPS/cathode/C1s.txt")
        const QStringList parts = f.split(QLatin1Char('/'));
        const Technique t = suggestFilingFor(f, parts.mid(std::max(0, int(parts.size()) - 3)).join(QLatin1Char('/'))).technique;
        unknown += t == Technique::Other;
        if (t == Technique::XPS) xps[QFileInfo(f).absolutePath()] << f, given[f] = with;
        else s.specimens.first().measurements << onePart(analyseFile(f, t, with));
    }
    if (!progress.wasCanceled())
        for (auto it = xps.cbegin(); it != xps.cend(); ++it) s.specimens.first().measurements << onePart(analyseXps(it.value(), given));
    progress.setValue(int(mains.size()));
    rebuildChart();
    setView(Table);
    changed();
    QStringList say;
    if (unknown) say << QStringLiteral("%1 file(s) marked ?: right-click ▸ This is… to say which method").arg(unknown);
    if (already) say << QStringLiteral("%1 already there").arg(already);
    if (!say.isEmpty()) m_status->setText(say.join(QStringLiteral(" · ")));
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e) {
    QStringList files;
    for (const QUrl &u : e->mimeData()->urls()) if (u.isLocalFile()) files << u.toLocalFile();
    if (files.isEmpty()) return;
    e->acceptProposedAction();
    QTimer::singleShot(0, this, [this, files] {   // after the drop is over: a dialog may open
        const QFileInfo f(files.first());
        if (files.size() == 1 && (f.suffix().compare(QLatin1String("lmproj"), Qt::CaseInsensitive) == 0 || f.suffix().compare(QLatin1String("lmsample"), Qt::CaseInsensitive) == 0)) {
            if (okToReplace()) openAny(files.first());
        } else if (files.size() == 1 && f.isDir()) {
            if (okToReplace()) importFolder(files.first());
        } else {
            if (m_material.components.isEmpty()) setMaterial(Material::single(QStringLiteral("New sample")), {}, false);
            QStringList only;
            for (const QString &g : files) if (QFileInfo(g).isFile()) only << g;
            addFiles(only);
        }
    });
}

// --- samples -----------------------------------------------------------------------------------------------------

void MainWindow::newSample() {
    if (!okToReplace()) return;
    QDialog d(this);
    d.setWindowTitle(QStringLiteral("New sample"));
    auto *f = new QFormLayout(&d);
    auto *name = new QLineEdit;
    auto *chem = new QComboBox;
    chem->addItem(QStringLiteral("not listed"), QString());
    for (const Preset &p : presets()) chem->addItem(p.title, p.chemistry);
    f->addRow(QStringLiteral("Name"), name);
    f->addRow(QStringLiteral("Chemistry"), chem);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(name, &QLineEdit::textChanged, bb, [bb](const QString &t) { bb->button(QDialogButtonBox::Ok)->setEnabled(!t.trimmed().isEmpty()); });
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    f->addRow(bb);
    d.resize(420, d.sizeHint().height());
    if (d.exec() != QDialog::Accepted) return;
    startSample(name->text().trimmed(), chem->currentData().toString());
}

void MainWindow::startSample(const QString &name, const QString &chemistry) {
    Material m = Material::single(name);
    m.chemistry = chemistry;
    m.components[0].stages[0].name = m.name;
    m_pages->setCurrentIndex(Table);
    setMaterial(m, {}, false);
    changed();
}

void MainWindow::madeFrom() {
    if (m_component >= m_material.components.size()) return;
    Component &c = m_material.components[m_component];
    QDialog d(this);
    d.setWindowTitle(QStringLiteral("Made from %1").arg(c.stages[m_stage].name));
    auto *f = new QFormLayout(&d);
    auto *what = new QLineEdit;
    what->setPlaceholderText(QStringLiteral("e.g. dried at 80 °C, 12 h"));
    auto *name = new QLineEdit;
    name->setPlaceholderText(QStringLiteral("e.g. batch 2, dried"));
    f->addRow(QStringLiteral("What was done"), what);
    f->addRow(QStringLiteral("Name of the new sample"), name);
    auto *with = new QLineEdit;
    with->setPlaceholderText(QStringLiteral("e.g. CMC, carbon black = 8 : 1 : 1"));
    f->addRow(QStringLiteral("Mixed with"), with);
    QVector<QPair<int, QCheckBox *>> others;
    for (int k = 0; k < c.stages.size(); ++k)
        if (k != m_stage) {
            auto *b = new QCheckBox(c.stages[k].name);
            f->addRow(others.isEmpty() ? QStringLiteral("and with these samples") : QString(), b);
            others << qMakePair(k, b);
        }
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(name, &QLineEdit::textChanged, bb, [bb](const QString &t) { bb->button(QDialogButtonBox::Ok)->setEnabled(!t.trimmed().isEmpty()); });
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    f->addRow(bb);
    d.resize(520, d.sizeHint().height());
    if (d.exec() != QDialog::Accepted) return;
    QVector<int> also;
    for (const auto &o : others) if (o.second->isChecked()) also << o.first;
    addMadeFrom(name->text().trimmed(), what->text().trimmed(), with->text().trimmed(), also);
}

void MainWindow::addMadeFrom(const QString &name, const QString &what, const QString &with, const QVector<int> &others) {
    if (m_component >= m_material.components.size()) return;
    Component &c = m_material.components[m_component];
    Stage s;
    s.name = name;
    s.treatment = what;
    s.parent = m_stage;
    if (!with.isEmpty()) s.parameters << Field{QStringLiteral("mixed with"), with};
    s.mixedWith = others;
    s.specimens << Specimen{QStringLiteral("specimen"), {}, {}, {}};
    c.stages << s;
    m_stage = int(c.stages.size()) - 1;
    rebuildChart();
    setView(Table);
    changed();
}

// --- one file to send ----------------------------------------------------------------------------------------------

QString MainWindow::openedBefore(const QString &sample) const {
    const QString folder = unpackFolder(sample, QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/LibreMaterials"));
    return QFileInfo::exists(folder + QStringLiteral("/sample.lmproj")) ? folder : QString();
}

bool MainWindow::openAny(const QString &path, int again) {
    if (!path.endsWith(QLatin1String(".lmsample"), Qt::CaseInsensitive)) return openProject(path);
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/LibreMaterials");
    QString folder = unpackFolder(path, docs);
    if (QFileInfo::exists(folder + QStringLiteral("/sample.lmproj")) && again == 1) return openProject(folder + QStringLiteral("/sample.lmproj"));
    if (QFileInfo::exists(folder + QStringLiteral("/sample.lmproj")) && again == 0) {   // opened before: maybe worked on since
        QMessageBox q(QMessageBox::Question, QStringLiteral("Opened before"),
                      QStringLiteral("%1 was opened before, in\n%2").arg(QFileInfo(path).fileName(), QDir::toNativeSeparators(folder)), QMessageBox::Cancel, this);
        auto *mine = q.addButton(QStringLiteral("Continue with that copy"), QMessageBox::AcceptRole);
        auto *again = q.addButton(QStringLiteral("Open as a new copy"), QMessageBox::ActionRole);
        q.setDefaultButton(mine);
        q.exec();
        if (q.clickedButton() == mine) return openProject(folder + QStringLiteral("/sample.lmproj"));
        if (q.clickedButton() != again) return false;
    }
    const QString base = folder;
    for (int k = 2; QFileInfo::exists(folder) && !QDir(folder).isEmpty(); ++k) folder = base + QStringLiteral(" (%1)").arg(k);
    QString project, err;
    if (!unpackSample(path, folder, &project, &err)) {
        warn(QStringLiteral("Open"), QStringLiteral("%1 could not be opened: %2").arg(QFileInfo(path).fileName(), err));
        return false;
    }
    if (!openProject(project)) return false;
    m_status->setText(QStringLiteral("Unpacked to %1").arg(QDir::toNativeSeparators(folder)));
    return true;
}

bool MainWindow::sendCopy(const QString &path, const Put &put) {
    QStringList missing;
    QString err;
    QStringList notes;
    QBuffer packed;
    packed.open(QIODevice::WriteOnly);
    if (put ? !packSample(m_material, &packed, &missing, &err, &notes) : !packSample(m_material, path, &missing, &err, &notes)) {
        warn(QStringLiteral("Make a copy to send"), QStringLiteral("Not made: %1").arg(err));
        return false;
    }
    if (put && !put(packed.data())) return false;
    m_status->setText(QStringLiteral("%1 (%2 MB) holds the sample and its data%3")
                          .arg(QDir::toNativeSeparators(path)).arg((put ? packed.size() : QFileInfo(path).size()) / 1e6, 0, 'f', 1)
                          .arg(missing.isEmpty() ? QString() : QStringLiteral("; %1 file(s) were not found and are left out").arg(missing.size())));
    if (!notes.isEmpty() && m_said) m_status->setText(m_status->text() + QStringLiteral(" · ") + notes.join(QStringLiteral(" · ")));
    else if (!notes.isEmpty()) QMessageBox::information(this, QStringLiteral("Make a copy to send"), notes.join(QStringLiteral("\n\n")));
    return true;
}

void MainWindow::editComposition() {
    QString t = m_material.composition;
    for (;;) {
        bool ok = false;
        t = QInputDialog::getText(this, QStringLiteral("Expected composition"), QStringLiteral("Weight %, for example: LiFePO4 90, PVDF 5, C 5. Also “Na-CMC + SBR 4” (together) or “PVDF or PTFE 5”."), QLineEdit::Normal, t, &ok);
        if (!ok) return;
        QVector<Part> parts;
        QString why;
        if (parseComposition(t, &parts, &why)) break;
        QMessageBox::warning(this, QStringLiteral("Expected composition"), why);
    }
    m_material.composition = t.trimmed();
    changed();
    showStage(m_component, m_stage);
}

QJsonObject MainWindow::resultsObject() const {
    const auto ms = stageMeasurements();
    const Combined c = combine(compoundRows(m_preset, ms), int(m_preset.compounds.size()), m_material.composition, ms);
    QJsonObject o = combinedObject(c);
    o["sample"] = m_material.name, o["stage"] = m_material.components.value(m_component).stages.value(m_stage).name, o["expected_composition"] = m_material.composition,
    o["program"] = QStringLiteral("LibreMaterials " LIBREMATERIALS_VERSION);
    if (m_example) o["simulated"] = true;   // the example, or a saved copy of it: made-up data
    if (!m_material.notShown.isEmpty()) o["not_shown"] = QJsonArray::fromStringList(m_material.notShown);
    return o;
}

bool MainWindow::exportResults(const QString &path, const Put &put) {
    if (m_material.components.isEmpty()) return false;
    const auto ms = stageMeasurements();
    const Combined c = combine(compoundRows(m_preset, ms), int(m_preset.compounds.size()), m_material.composition, ms);
    const QString stage = m_material.components[m_component].stages.value(m_stage).name;
    const QByteArray data = path.endsWith(QLatin1String(".json"), Qt::CaseInsensitive) ? QJsonDocument(resultsObject()).toJson()
                                                                                     : (m_material.name + QStringLiteral(" · ") + stage + (m_example ? QStringLiteral(" · simulated data") : QString())
                                                                                        + QStringLiteral("\n\n") + (m_material.notShown.isEmpty() ? QString() : notShownText(m_material) + QStringLiteral("\n\n")) + combinedText(c)).toUtf8();
    if (put) return put(data);
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
}

void MainWindow::sendDialog() {
    if (m_material.components.isEmpty()) return;
    const QString dir = QSettings().value(QStringLiteral("files/last"), QDir::homePath()).toString();
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("One file with the sample and all its data"), dir + QLatin1Char('/') + safeName(m_material.name) + QStringLiteral(".lmsample"),
                                                QStringLiteral("LibreMaterials samples (*.lmsample)"));
    if (path.isEmpty()) return;
    if (!path.endsWith(QLatin1String(".lmsample"))) path += QStringLiteral(".lmsample");
    sendCopy(path);
}

QVector<const Measurement *> MainWindow::stageMeasurements(int stage) const {
    QVector<const Measurement *> v;
    if (m_component >= m_material.components.size()) return v;
    const Component &c = m_material.components[m_component];
    if (stage < 0 || stage >= c.stages.size()) return v;
    for (const Specimen &sp : c.stages[stage].specimens)
        for (const Measurement &m : sp.measurements) v << &m;
    return v;
}

QVector<Technique> MainWindow::stageTechniques() const {
    QVector<Technique> t;
    for (const Measurement *m : stageMeasurements())
        if (!m->evidence.isEmpty() && !t.contains(m->technique)) t << m->technique;   // the others are listed as files
    std::sort(t.begin(), t.end(), [](Technique a, Technique b) { return int(a) < int(b); });
    return t;
}

void MainWindow::showStage(int component, int stage) {
    m_component = component;
    m_stage = stage;
    if (component >= m_material.components.size() || stage >= m_material.components[component].stages.size()) return;
    const Component &c = m_material.components[component];
    const Stage &s = c.stages[stage];
    const Theme &th = Theme::current();
    m_stageTitle->setText(m_material.components.size() > 1 ? c.name + QStringLiteral(" · ") + s.name : s.name);
    QStringList info;
    if (!s.treatment.isEmpty()) info << s.treatment;
    for (const Field &f : s.parameters) info << f.name + QStringLiteral(" ") + f.value;
    QStringList path;
    for (int k : c.path(stage)) path << c.stages[k].name;
    if (path.size() > 1) info << QStringLiteral("from ") + path.mid(0, path.size() - 1).join(QStringLiteral(" → "));
    for (int k : s.mixedWith) info << QStringLiteral("and ") + c.stages.value(k).name;
    m_stageTitle->setVisible(c.stages.size() > 1 || m_material.components.size() > 1);   // else the name is at the top
    m_stageInfo->setText(info.join(QStringLiteral(" · ")));
    m_stageInfo->setVisible(!info.isEmpty());
    m_chart->setCurrent(stage);
    if (m_pages->currentIndex() == Table) return showTable();
    if (m_pages->currentIndex() == Compare) return;
    const QVector<const Measurement *> ms = stageMeasurements();
    const QVector<Technique> techs = stageTechniques();
    const Combined all = combine(compoundRows(m_preset, ms), int(m_preset.compounds.size()), m_material.composition, ms);
    m_rows.clear();
    for (const CompoundRow &r : all.compounds) m_rows << r.compound;

    // the stage's questions, answered from the conclusions
    QLayout *ql = m_questions->layout();
    while (QLayoutItem *it = ql->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    for (const Question &q : m_preset.questions) {
        const Conclusion con = conclude(q.compound, ms);
        const Answer a = con.answer;
        const QString ans = answerQuestion(q, con);
        const QColor col = ans == QLatin1String("yes") || ans == QLatin1String("no") || ans.endsWith(QLatin1String(" seen")) ? th.text
                           : ans == QLatin1String("measurements disagree")          ? th.bad
                                                                                     : th.muted;
        auto *l = new QLabel(QStringLiteral("%1 <b style='color:%2'>%3</b>").arg(esc(q.text), col.name(), esc(ans)));
        l->setStyleSheet(QStringLiteral("QLabel{border:1px solid %1;border-radius:12px;padding:3px 10px;}").arg(th.border2.name()));
        l->setToolTip(QStringLiteral("From %1: %2").arg(prettyFormula(q.compound), answerName(a)) + (con.certain ? QString() : QStringLiteral(". ") + con.why));
        ql->addWidget(l);
    }
    m_questions->setVisible(!m_preset.questions.isEmpty());

    // the grid: compound, answer, then one column per technique measured here
    m_grid->clear();
    m_grid->setRowCount(m_rows.size());
    m_grid->setColumnCount(2 + techs.size());
    QStringList head{QStringLiteral("Compound"), QStringLiteral("Answer")};
    // a technique whose every measurement here is not checked (no checker yet: Raman, IR) says so once, in its header
    QVector<bool> allUnchecked;
    for (Technique t : techs) {
        bool all = true;
        for (const Measurement *m : ms) all &= m->technique != t || m->weight == Weight::NotChecked;
        allUnchecked << all;
        head << (all ? techniqueName(t) + QStringLiteral("\nnot checked") : techniqueName(t));
    }
    const int extra = all.composition.valid ? 1 : 0, wtCol = int(head.size());   // how much, from all methods together
    if (extra) head << QStringLiteral("Amount\nwt%");
    m_grid->setColumnCount(int(head.size()));
    m_grid->setHorizontalHeaderLabels(head);
    for (int r = 0; r < m_rows.size(); ++r) {
        const QString &cmp = m_rows[r];
        const Conclusion con = conclude(cmp, ms);
        auto *ci = new QTableWidgetItem(prettyFormula(cmp).remove(QStringLiteral(" (amorphous)")));
        ci->setFont(Theme::ui(14, QFont::Medium));
        if (r >= m_preset.compounds.size()) ci->setToolTip(QStringLiteral("Not expected for this chemistry"));
        m_grid->setItem(r, 0, ci);
        auto *ai = new QTableWidgetItem(con.answer == Answer::NoData ? QStringLiteral("—") : answerName(con.answer));
        ai->setForeground(answerColour(con.answer));
        ai->setToolTip(con.why);
        ai->setFont(Theme::ui(14, QFont::DemiBold));
        m_grid->setItem(r, 1, ai);
        for (int k = 0; k < techs.size(); ++k) {
            // the strongest-weighted measurement of this technique that speaks about the compound
            const Measurement *best = nullptr;
            const Evidence *be = nullptr;
            int n = 0;
            for (const Measurement *m : ms) {
                if (m->technique != techs[k]) continue;
                const Evidence *e = statement(*m, cmp);
                if (!e) continue;
                ++n;
                if (!best || weightRank(m->weight) > weightRank(best->weight)) { best = m; be = e; }
            }
            auto *it = new QTableWidgetItem;
            if (!best) {
                it->setText(QString());
                it->setToolTip(QStringLiteral("%1 says nothing about it here").arg(techniqueName(techs[k])));
            } else {
                QString t = seenText(be->seen);
                if (best->weight == Weight::WithCare && !be->clear) t += QStringLiteral(" · with care");
                else if (best->weight == Weight::NotChecked && !allUnchecked[k]) t += QStringLiteral(" · not checked");
                else if (best->weight == Weight::NotReportable) t = QStringLiteral("not reportable");
                if (n > 1) t += QStringLiteral(" (%1)").arg(n);
                it->setText(t);
                QColor col = be->seen == Seen::Present ? th.green : be->seen == Seen::Absent ? th.accent : th.warn;
                if (best->weight == Weight::NotReportable || best->weight == Weight::NotChecked) col = th.muted;
                it->setForeground(col);
                if (best->weight == Weight::NotReportable) {
                    QFont f = it->font();
                    f.setStrikeOut(true);
                    it->setFont(f);
                }
                it->setToolTip(be->detail);
            }
            m_grid->setItem(r, 2 + k, it);
        }
        if (extra) {
            const CompoundRow &p = all.compounds[r];
            const QString wt = amountOf(p).replace(QStringLiteral(" if no "), QStringLiteral("\nif no "));
            for (int k = 0; k < extra; ++k) {
                QStringList by;   // the kinds of method; the gases are in the evidence
                for (const QString &f : p.amount.from) if (const QString t = f.section(QLatin1Char(' '), 0, 0); !by.contains(t)) by << t;
                auto *it = new QTableWidgetItem(wt.isEmpty() ? QString() : p.amount.wt.decided ? wt + QLatin1Char('\n') + by.join(QStringLiteral(" + ")) : wt + (p.amount.conflict ? QStringLiteral("\ncontradiction") : !p.amount.without.isEmpty() ? QString() : QStringLiteral("\nnot decided")));
                it->setToolTip(p.amountText);
                it->setForeground(p.amount.wt.decided || !p.amount.without.isEmpty() ? th.text : th.muted);
                m_grid->setItem(r, wtCol + k, it);
            }
        }
    }
    // compound and answer as wide as their text, the techniques share the rest (never sideways; long cells wrap)
    QHeaderView *gh = m_grid->horizontalHeader();
    gh->setStretchLastSection(false);
    for (int k = 0; k < m_grid->columnCount(); ++k) gh->setSectionResizeMode(k, k < 2 || (extra && k >= wtCol) ? QHeaderView::ResizeToContents : QHeaderView::Stretch);
    fitGrid();
    if (ms.isEmpty()) {
        m_evidence->setHtml(QStringLiteral("<p>Nothing measured on this sample.</p>"));
        return;
    }
    m_grid->setCurrentCell(0, 1);
    showEvidence(0, 1);
}

// No word is cut in a narrow window: the methods' cells get a smaller font and their header more lines, and every row the
// height its wrapped text needs at the width the column has now.
void MainWindow::fitGrid() {
    QHeaderView *gh = m_grid->horizontalHeader();
    QVector<int> methods;
    for (int k = 2; k < m_grid->columnCount(); ++k) if (gh->sectionResizeMode(k) == QHeaderView::Stretch) methods << k;
    bool narrow = false;
    const QFontMetrics fm(Theme::ui(14));
    for (int k : methods) narrow |= gh->sectionSize(k) < fm.horizontalAdvance(QStringLiteral("possible")) + 28;   // the longest word of a cell, and its margins
    for (int k : methods) {
        if (QTableWidgetItem *h = m_grid->horizontalHeaderItem(k)) {
            QString t = h->text();
            t.replace(QStringLiteral("not\nchecked"), QStringLiteral("not checked"));
            h->setText(narrow ? t.replace(QStringLiteral("not checked"), QStringLiteral("not\nchecked")) : t);
        }
        for (int r = 0; r < m_grid->rowCount(); ++r)
            if (QTableWidgetItem *it = m_grid->item(r, k)) {
                QFont f = Theme::ui(narrow ? 12 : 14);
                f.setStrikeOut(it->font().strikeOut());
                it->setFont(f);
            }
    }
    m_grid->resizeRowsToContents();
}

void MainWindow::showEvidence(int row, int column) {
    if (row < 0 || row >= m_rows.size()) return;
    const QVector<Technique> techs = stageTechniques();
    showEvidenceFor(m_rows[row], column >= 2 && column - 2 < techs.size() ? int(techs[column - 2]) : -1);
}

void MainWindow::showEvidenceFor(const QString &cmp, int technique) {
    const Theme &th = Theme::current();
    const bool oneTech = technique >= 0;
    const QVector<const Measurement *> ms = stageMeasurements();
    const Conclusion con = conclude(cmp, ms);
    const Component &comp = m_material.components[m_component];
    if (m_stage < 0 || m_stage >= comp.stages.size()) return;
    QString h;
    h += QStringLiteral("<h2 style='margin:0'>%1</h2>").arg(esc(prettyFormula(cmp)));
    h += QStringLiteral("<p style='margin:0;color:%1'>%2%3</p>")
             .arg(th.muted.name(), esc(comp.stages[m_stage].name),
                  oneTech ? QStringLiteral(" · ") + techniqueName(Technique(technique)) : QString());
    h += QStringLiteral("<p style='font-size:15px'><b style='color:%1'>%2</b>").arg(answerColour(con.answer).name(), answerName(con.answer));
    if (con.counted || con.ignored) {
        h += QStringLiteral("<br><span style='color:%1'>%2 measurement%3 counted").arg(th.muted.name()).arg(con.counted).arg(con.counted == 1 ? "" : "s");
        if (con.ignored) h += QStringLiteral(", %1 not reportable").arg(con.ignored);
        h += QStringLiteral("</span>");
    }
    h += QStringLiteral("</p>");
    if (con.answer == Answer::NoData) h += QStringLiteral("<p>No measurement of this sample says anything about it.%1</p>").arg(con.why.isEmpty() ? QString() : QLatin1Char(' ') + esc(con.why));
    else if (!con.why.isEmpty()) h += QStringLiteral("<p>%1</p>").arg(esc(con.why));

    if (!oneTech) {   // all methods together, then the elements
        const Combined all = combine(compoundRows(m_preset, ms), int(m_preset.compounds.size()), m_material.composition, ms);
        for (const CompoundRow &r : all.compounds) {
            if (!sameCompound(r.compound, cmp)) continue;
            if (!r.amount.compound.isEmpty())
                h += QStringLiteral("<p><b>%1</b>%2<br>%3</p>").arg(r.amount.without.isEmpty() ? amountOf(r) + QStringLiteral(" wt%") : amountOf(r).replace(QStringLiteral(" if no "), QStringLiteral(" wt% if no ")), std::isfinite(r.amount.mol.v) && r.amount.without.isEmpty() ? QStringLiteral(" (%1 mol%)").arg(rangeCell(r.amount.mol)) : QString(), esc(r.amountText));
            for (const QString &n : all.notes) h += QStringLiteral("<p>%1</p>").arg(esc(n));
            h += QStringLiteral("<p><b>%1.</b> %2").arg(statusName(r.status), esc(r.text));
            if (!wtCell(r.xrd).isEmpty()) h += QStringLiteral(" XRD alone: %1 wt% of the crystalline part.").arg(esc(wtCell(r.xrd)));
            h += QStringLiteral("</p>");
        }
        if (!all.elements.isEmpty()) {
            h += QStringLiteral("<table cellspacing='0' cellpadding='3'><tr style='color:%1'><td>at.%</td><td>expected</td><td>all methods</td><td>XRD, bulk</td><td>XPS, surface</td></tr>").arg(th.muted.name());
            auto together = [&](const QString &el) { for (const ElementTotal &t : all.composition.elements) if (t.element == el) return rangeCell(t.at); return QString(); };
            for (const ElementRow &e : all.elements)
                h += QStringLiteral("<tr><td><b>%1</b></td><td>%2</td><td>%5</td><td>%3</td><td>%4</td></tr>").arg(e.element, amountCell(e.expected, NAN), amountCell(e.xrd, e.sXrd), amountCell(e.xps, e.sXps), together(e.element));
            h += QStringLiteral("</table>");
            for (const ElementRow &e : all.elements) if (!e.text.isEmpty()) h += QStringLiteral("<p style='margin:2px 0'>%1</p>").arg(esc(e.text));
            h += QStringLiteral("<p style='color:%1'>Without H. %2</p>").arg(th.muted.name(), esc(all.xpsSigma + QLatin1Char(' ') + all.cannotSee.join(QLatin1Char(' '))));
        }
    }
    const Component &c = m_material.components[m_component];
    const Stage &s = c.stages[m_stage];
    for (const Specimen &sp : s.specimens)
        for (const Measurement &m : sp.measurements) {
            if (oneTech && int(m.technique) != technique) continue;
            const Evidence *e = statement(m, cmp);
            if (!e) continue;
            const bool counted = m.weight != Weight::NotReportable;
            const QColor wc = m.weight == Weight::Full       ? th.green
                              : m.weight == Weight::WithCare ? th.warn
                              : m.weight == Weight::NotReportable ? th.bad
                                                                 : th.muted;
            h += QStringLiteral("<hr><p style='margin-bottom:2px'><b>%1</b> · %2%3</p>")
                     .arg(techniqueName(m.technique), counted ? seenText(e->seen) : QStringLiteral("<s>%1</s>").arg(seenText(e->seen)),
                          m.weight == Weight::NotChecked ? QStringLiteral(" · never decides") : QString());
            if (const QString sc = techniqueScope(m.technique); !sc.isEmpty())
                h += QStringLiteral("<p style='margin:0;color:%1'>sees %2</p>").arg(th.muted.name(), esc(sc));
            if (!e->detail.isEmpty()) h += QStringLiteral("<p style='margin:2px 0'>%1</p>").arg(esc(e->detail));
            h += QStringLiteral("<p style='margin:2px 0'><span style='color:%1'>%2</span>%3</p>")
                     .arg(wc.name(), esc(verdictText(m)), m.weightReason.isEmpty() ? QString() : QStringLiteral(": ") + esc(m.weightReason));
            if (!m.todo.isEmpty()) h += QStringLiteral("<p style='margin:2px 0'><b>To do:</b> %1</p>").arg(esc(m.todo));
            else if (m.redo == Redo::Refit) h += QStringLiteral("<p style='margin:2px 0'><b>To do:</b> refit (the data are good)</p>");
            else if (m.redo == Redo::Remeasure) h += QStringLiteral("<p style='margin:2px 0'><b>To do:</b> measure again</p>");
            QString spec = esc(sp.name);
            if (!sp.prep.isEmpty()) spec += QStringLiteral(": ") + esc(sp.prep.join(QStringLiteral(", ")));
            if (!sp.recipe.isEmpty()) spec += QStringLiteral(" (") + esc(sp.recipe) + QStringLiteral(")");
            h += QStringLiteral("<p style='margin:2px 0;color:%1'>Specimen: %2</p>").arg(th.muted.name(), spec);
            QStringList cond;
            for (const Field &f : m.conditions) cond << esc(f.name) + QStringLiteral(" ") + esc(f.value);
            if (!cond.isEmpty()) h += QStringLiteral("<p style='margin:2px 0;color:%1'>%2</p>").arg(th.muted.name(), cond.join(QStringLiteral(" · ")));
            if (!m.file.isEmpty())
                h += QStringLiteral("<p style='margin:2px 0;color:%1;font-family:monospace'>%2</p>").arg(th.muted.name(), esc(m.file));
        }
    m_evidence->setHtml(h);
}

QVector<int> MainWindow::stageOrder() const {
    QVector<int> order;
    if (m_component >= m_material.components.size()) return order;
    const Component &c = m_material.components[m_component];
    std::function<void(int)> add = [&](int s) {
        order << s;
        for (int k : c.children(s)) add(k);
    };
    for (int s = 0; s < c.stages.size(); ++s)
        if (c.stages[s].parent < 0) add(s);
    return order;
}

void MainWindow::setView(int page) {
    if (m_material.components.isEmpty()) return;
    m_pages->setCurrentIndex(page);
    m_viewTable->setChecked(page == Table);
    m_viewStage->setChecked(page == Compounds);
    m_viewHistory->setChecked(page == Compare);
    m_head->setVisible(page != Compare);
    m_rightTitle->setText(page == Table ? QStringLiteral("MEASUREMENT") : QStringLiteral("EVIDENCE"));
    showStage(m_component, m_stage);
    if (page == Compare) showHistory();
}

void MainWindow::showSampleResults() {   // Compare with one row per sample: what each measurement of the chosen one says
    const Component &c = m_material.components[m_component];
    const auto ms = stageMeasurements(m_stage);
    QString h = QStringLiteral("<h2 style='margin:0'>%1</h2>").arg(esc(c.stages[m_stage].name));
    int silent = 0;
    for (const Measurement *x : ms) {
        if (x->evidence.isEmpty() && x->summary.isEmpty()) { ++silent; continue; }
        h += QStringLiteral("<p><b>%1</b> <span style='color:%2'>%3</span><br>%4</p>")
                 .arg(techniqueName(x->technique), Theme::current().muted.name(), esc(QFileInfo(x->file).fileName()), esc(resultLine(*x, m_preset.compounds)));
    }
    if (ms.isEmpty()) h += QStringLiteral("<p>Nothing measured on this sample.</p>");
    else if (silent) h += QStringLiteral("<p style='color:%1'>%2 file%3 without a result</p>").arg(Theme::current().muted.name()).arg(silent).arg(silent == 1 ? "" : "s");
    m_evidence->setHtml(h);
}

void MainWindow::showHistory() {
    const Theme &th = Theme::current();
    if (m_component >= m_material.components.size()) return;
    const Component &c = m_material.components[m_component];
    m_histStages = stageOrder();
    // rows: the questions, then every compound any stage has a row for
    m_histRows.clear();
    QStringList keys;
    for (int s : m_histStages)
        for (const QString &r : compoundRows(m_preset, stageMeasurements(s)))
            if (!keys.contains(canonicalFormula(r))) {
                keys << canonicalFormula(r);
                m_histRows << r;
            }
    const int nq = m_preset.questions.size();
    m_history->clear();
    m_histTurned = m_histStages.size() > 6;
    m_history->horizontalHeader()->setVisible(true);
    if (m_histTurned) {   // many samples: one row each, what was found in one cell, so that no word is cut
        m_history->setRowCount(m_histStages.size());
        m_history->setColumnCount(2);
        m_history->setHorizontalHeaderLabels({QStringLiteral("Sample"), QStringLiteral("Compounds found, wt% (? possible)")});
        for (int k = 0; k < m_histStages.size(); ++k) {
            const auto ms = stageMeasurements(m_histStages[k]);
            QStringList found, maybe;
            for (const CompoundRow &r : combine(compoundRows(m_preset, ms), int(m_preset.compounds.size()), m_material.composition, ms).compounds) {
                const Answer a = r.conclusion.answer;
                const bool sure = a == Answer::Present;
                if (!sure && a != Answer::Open && a != Answer::Undecided && a != Answer::Disagree) continue;
                const QString wt = r.amount.compound.isEmpty() ? QString() : amountOf(r);
                (sure ? found : maybe) << QString(prettyFormula(r.compound) + (sure ? QString() : QStringLiteral("?")) + (wt.isEmpty() ? QString() : QLatin1Char(' ') + wt));
            }
            const QString cells[2] = {c.stages[m_histStages[k]].name, (found + maybe).join(QStringLiteral("; "))};
            for (int j = 0; j < 2; ++j) {
                auto *it = new QTableWidgetItem(cells[j].isEmpty() ? QStringLiteral("—") : cells[j]);
                it->setFont(Theme::ui(12, j == 0 ? QFont::DemiBold : QFont::Medium));
                m_history->setItem(k, j, it);
            }
        }
        m_history->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        m_history->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        m_history->resizeRowsToContents();
        m_history->setCurrentCell(int(m_histStages.indexOf(m_stage)), 0);
        return showSampleResults();
    }
    m_history->setRowCount(nq + m_histRows.size());
    m_history->setColumnCount(1 + m_histStages.size());
    QStringList head{QString()};
    for (int s : m_histStages) {
        QString h = c.stages[s].name;
        if (c.stages[s].parent >= 0 && c.children(c.stages[s].parent).size() > 1)
            h = QStringLiteral("%1\n(from %2)").arg(h, c.stages[c.stages[s].parent].name);
        else if (c.stages[s].parent >= 0 && m_histStages.indexOf(c.stages[s].parent) != m_histStages.indexOf(s) - 1)
            h = QStringLiteral("%1\n(from %2)").arg(h, c.stages[c.stages[s].parent].name);
        head << h;
    }
    m_history->setHorizontalHeaderLabels(head);
    QVector<QVector<Answer>> answers(m_histStages.size());   // [stage column][compound key]
    auto answerAt = [&](int col, const QString &compound) { return conclude(compound, stageMeasurements(m_histStages[col])); };
    for (int r = 0; r < nq + m_histRows.size(); ++r) {
        const bool isQ = r < nq;
        const QString cmp = isQ ? m_preset.questions[r].compound : m_histRows[r - nq];
        auto *name = new QTableWidgetItem(isQ ? m_preset.questions[r].text : prettyFormula(cmp));
        name->setFont(Theme::ui(14, isQ ? QFont::DemiBold : QFont::Medium));
        m_history->setItem(r, 0, name);
        for (int k = 0; k < m_histStages.size(); ++k) {
            const Conclusion con = answerAt(k, cmp);
            const Answer a = con.answer;
            QString t;
            QColor col;
            if (isQ) {
                t = answerQuestion(m_preset.questions[r], con);
                col = t == QLatin1String("yes") || t == QLatin1String("no") || t.endsWith(QLatin1String(" seen")) ? th.text
                      : t == QLatin1String("measurements disagree")          ? th.bad
                                                                              : th.muted;
                if (t == QLatin1String("not known")) t = QStringLiteral("—");
            } else {
                t = a == Answer::NoData     ? QStringLiteral("—")
                    : a == Answer::Present  ? QStringLiteral("Present")
                    : a == Answer::RuledOut ? (con.certain ? QStringLiteral("Not found") : QStringLiteral("Not found, not certain"))
                    : a == Answer::Open     ? QStringLiteral("Possible")
                    : a == Answer::Undecided ? answerName(a)
                                            : QStringLiteral("Disagree");
                col = answerColour(a);
            }
            // the change against the stage it came from (only between settled answers)
            QVector<int> from = c.stages[m_histStages[k]].mixedWith;
            if (c.stages[m_histStages[k]].parent >= 0) from.prepend(c.stages[m_histStages[k]].parent);
            if (!from.isEmpty() && !isQ) {
                bool allOut = true, allIn = true;
                for (int f : from) {
                    const int col = int(m_histStages.indexOf(f));
                    const Conclusion pc = col < 0 ? Conclusion() : answerAt(col, cmp);
                    const Answer pa = pc.answer;
                    allOut = allOut && pa == Answer::RuledOut && pc.certain, allIn = allIn && pa == Answer::Present;
                }
                if (allOut && a == Answer::Present) t += QStringLiteral("  ↑ new");
                if (allIn && a == Answer::RuledOut && con.certain) t += QStringLiteral("  ↓ gone");
            }
            auto *it = new QTableWidgetItem(t);
            it->setForeground(col);
            if (!con.certain) it->setToolTip(con.why);
            if (isQ) it->setFont(Theme::ui(14, QFont::DemiBold));
            m_history->setItem(r, 1 + k, it);
        }
    }
    // the names column as wide as its text, the stages share the rest equally (any number of stages, no scrolling;
    // long cells wrap)
    QHeaderView *hh = m_history->horizontalHeader();
    hh->setStretchLastSection(false);
    hh->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    for (int k = 1; k < m_history->columnCount(); ++k) hh->setSectionResizeMode(k, QHeaderView::Stretch);
    m_history->resizeRowsToContents();
    const int col = std::max(1, int(m_histStages.indexOf(m_stage)) + 1);
    m_history->setCurrentCell(0, col);
}

void MainWindow::editStage() {
    if (m_component >= m_material.components.size()) return;
    Component &c = m_material.components[m_component];
    if (m_stage < 0 || m_stage >= c.stages.size()) return;
    Stage &st = c.stages[m_stage];
    QDialog d(this);
    d.setWindowTitle(st.name);
    auto *f = new QFormLayout(&d);
    auto *name = new QLineEdit(st.name);
    auto *treat = new QLineEdit(st.treatment);
    treat->setPlaceholderText(QStringLiteral("e.g. cycled 100 times"));
    auto *params = new QPlainTextEdit;
    QStringList pl;
    for (const Field &p : st.parameters) pl << p.name + QStringLiteral(": ") + p.value;
    params->setPlainText(pl.join(QLatin1Char('\n')));
    params->setPlaceholderText(QStringLiteral("one per line, e.g.\ntemperature: 350 °C\natmosphere: air\ntime: 2 h"));
    params->setFixedHeight(96);
    f->addRow(QStringLiteral("Name"), name);
    f->addRow(QStringLiteral("What was done"), treat);
    f->addRow(QStringLiteral("Parameters"), params);
    QVector<QLineEdit *> specName, specPrep, specRecipe;
    for (const Specimen &sp : st.specimens) {
        auto *n = new QLineEdit(sp.name);
        auto *p = new QLineEdit(sp.prep.join(QStringLiteral(", ")));
        p->setPlaceholderText(QStringLiteral("e.g. on foil, dried in vacuum, Ar transfer"));
        auto *r = new QLineEdit(sp.recipe);
        r->setPlaceholderText(QStringLiteral("electrodes: e.g. active : CMC : carbon = 8 : 1 : 1"));
        f->addRow(QStringLiteral("Specimen"), n);
        f->addRow(QStringLiteral("  Preparation"), p);
        f->addRow(QStringLiteral("  Recipe"), r);
        specName << n;
        specPrep << p;
        specRecipe << r;
    }
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    f->addRow(bb);
    d.resize(560, d.sizeHint().height());
    if (d.exec() != QDialog::Accepted) return;
    if (!name->text().trimmed().isEmpty()) st.name = name->text().trimmed();
    st.treatment = treat->text().trimmed();
    st.parameters.clear();
    for (const QString &line : params->toPlainText().split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const int k = line.indexOf(QLatin1Char(':'));
        st.parameters << (k > 0 ? Field{line.left(k).trimmed(), line.mid(k + 1).trimmed()} : Field{line.trimmed(), kNotStated});
    }
    for (int i = 0; i < st.specimens.size(); ++i) {
        st.specimens[i].name = specName[i]->text().trimmed();
        st.specimens[i].prep.clear();
        for (const QString &p : specPrep[i]->text().split(QLatin1Char(','), Qt::SkipEmptyParts))
            if (!p.trimmed().isEmpty()) st.specimens[i].prep << p.trimmed();
        st.specimens[i].recipe = specRecipe[i]->text().trimmed();
    }
    m_dirty = true;
    rebuildChart();
    showStage(m_component, m_stage);
    changed();
    refreshTitle();
}

bool MainWindow::okToReplace() {
    if (!m_dirty) return true;
    const auto b = QMessageBox::question(this, QStringLiteral("Unsaved changes"),
                                         QStringLiteral("Save the changes to %1?").arg(m_material.name),
                                         QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return b == QMessageBox::Discard || (b == QMessageBox::Save && save(false));
}

void MainWindow::closeEvent(QCloseEvent *e) {
    if (okToReplace()) e->accept();
    else e->ignore();
}
