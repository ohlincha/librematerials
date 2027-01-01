#pragma once
// One sample is a table: a row per measurement (method, file, date, who, result, notes). Once something is made from
// it, a flow chart at the left shows where every sample comes from; a click shows that sample's table. Compounds sums
// the results up per compound, Compare puts the samples side by side; the right panel explains the selected row.
#include "core/importer.h"
#include "core/presets.h"
#include "core/samplemodel.h"

#include <QJsonObject>
#include <QMainWindow>

#include <functional>

class QLabel;
class QMenu;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTextBrowser;
class FlowChart;
class QComboBox;
class QTableWidgetItem;
class QDragEnterEvent;
class QDropEvent;
class QWidget;
class Remote;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    // put: the bytes are handed to it instead of being written to the path (the remote writes them; remote.cpp place()).
    // false from put: nothing is said, the caller says why
    using Put = std::function<bool(const QByteArray &)>;
    void editComposition();                   // what the user expects, weight %
    bool exportResults(const QString &path, const Put &put = {});  // .json, else plain text: the sample shown
    void showExample();                       // the offline simulator: the example sample
    bool openProject(const QString &path);    // false: an error was shown
    enum View { Table, Compounds, Compare };
    void setView(int page);
    bool openAny(const QString &path, int again = 0);   // a project, or a sample sent as one file (unpacked first). Opened
                                                        // before: 0 ask, 1 continue with that copy, 2 a new copy
    bool sendCopy(const QString &path, const Put &put = {});       // the sample and its data in one file
    void addFiles(const QStringList &files);  // to the shown sample
    void importFolder(const QString &folder); // new sample from this folder (asks for confirmation)
    Remote *remote() const { return m_remote; }   // commands from outside (remote.h)

private:
    friend class Remote;
    void about();
    void warn(const QString &title, const QString &text);   // a message box; from outside: the command's answer
    QVector<lm::Measurement> onePart(QVector<lm::Measurement> got);   // a file with several samples: which one is this?
    void importRows(const QString &folder, QVector<lm::ImportRow> rows, const QString &name, const QString &chemistry);
    void startSample(const QString &name, const QString &chemistry);
    void addMadeFrom(const QString &name, const QString &what, const QString &with, const QVector<int> &others);
    bool saveTo(const QString &path, const Put &put = {});   // the project becomes path's only when written
    void removeRow(int row);
    QString openedBefore(const QString &sample) const;   // the folder a sent sample was unpacked to before; empty: never
    QJsonObject resultsObject() const;                   // the shown sample's combined result, as exported
    void openDialog();
    void newFromFolder();
    bool save(bool askName);
    void setMaterial(const lm::Material &m, const QString &path, bool example);
    void newSample();
    void addData();
    void madeFrom();                          // a new sample made from the shown one
    void sendDialog();
    void chooseReferences();                  // a folder of own CIFs and cards
    void referencesChanged();
    void analyseAgain();
    void removeMeasurement();
    void moveMeasurements(const QVector<int> &rows, int stage);
    void showSampleResults();
    void setGas(int row, const QString &gas);
    void setTechnique(int row, lm::Technique t);   // the user says what a file is: analysed again
    void rebuildChart();
    void showTable();
    void showMeasurement(int row);
    lm::Measurement *measurementAt(int row);
    void changed();                           // unsaved, and the counts
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void showStage(int component, int stage);
    void fitGrid();
    void showEvidence(int row, int column);              // a cell of the stage grid
    void showEvidenceFor(const QString &compound, int technique);   // at m_stage; technique < 0: every technique
    void showHistory();
    QVector<int> stageOrder() const;   // the component's stages, depth first (branches after their parent)
    void openFile(int row);            // in the program the system uses for it
    void refreshTitle();
    void editStage();                         // the sample's name, what was done, parameters, preparation
    bool okToReplace();                       // unsaved changes: save, discard or stay (false: stay)
    void closeEvent(QCloseEvent *e) override; // unsaved changes: save, discard or stay
    void help(const QString &page);

    QVector<const lm::Measurement *> stageMeasurements() const { return stageMeasurements(m_stage); }
    QVector<const lm::Measurement *> stageMeasurements(int stage) const;
    QVector<lm::Technique> stageTechniques() const;   // the techniques with evidence at this stage, in a fixed order

    lm::Material m_material;
    lm::Preset m_preset;
    QString m_path;              // the project file; empty: not saved yet
    bool m_dirty = false;        // changed since opened or saved
    quint64 m_revision = 0;      // counts every change (changed()): a quit asked before a change does not drop it
    bool m_example = false;      // the example sample: never saved over a file without asking for a name
    int m_component = 0, m_stage = 0;
    QStringList m_rows;          // the grid's compounds
    bool m_histTurned = false;   // Compare: one row per sample
    QVector<int> m_histStages;   // the history's columns (after the first)
    QStringList m_histRows;      // the history's compounds (after the questions)

    QLabel *m_name = nullptr, *m_kind = nullptr;
    QWidget *m_left = nullptr;
    QComboBox *m_componentBox = nullptr;
    FlowChart *m_chart = nullptr;
    QWidget *m_head = nullptr;
    QLabel *m_stageTitle = nullptr, *m_stageInfo = nullptr, *m_hint = nullptr;
    QPushButton *m_editStage = nullptr, *m_add = nullptr, *m_made = nullptr;
    QTableWidget *m_table = nullptr;
    QPushButton *m_more = nullptr;          // files that say nothing: hidden until asked for
    bool m_showQuiet = false;
    QVector<QPair<int, int>> m_tableRows;   // the table's rows: specimen, measurement
    QWidget *m_questions = nullptr;
    QTableWidget *m_grid = nullptr;
    QStackedWidget *m_pages = nullptr;
    QTableWidget *m_history = nullptr;
    QPushButton *m_viewTable = nullptr, *m_viewStage = nullptr, *m_viewHistory = nullptr;
    QWidget *m_empty = nullptr;
    QWidget *m_right = nullptr;
    QLabel *m_rightTitle = nullptr;
    QTextBrowser *m_evidence = nullptr;
    QLabel *m_status = nullptr;
    QMenu *m_fileMenu = nullptr, *m_settingsMenu = nullptr, *m_helpMenu = nullptr;
    Remote *m_remote = nullptr;
    QString *m_said = nullptr;   // a command from outside runs: messages go here, not into boxes
    QString m_part;              // from outside: the sample of a file with several ("" : all of them)
    QStringList m_parts;         // the samples such a file held, for the answer
};
