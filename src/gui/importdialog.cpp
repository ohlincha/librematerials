#include "gui/importdialog.h"

#include "core/presets.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace lm;

namespace {

const QVector<Technique> kTechniques{Technique::XRD, Technique::XPS, Technique::EDS, Technique::Raman, Technique::IR,
                                     Technique::TGA, Technique::Echem, Technique::Cycling, Technique::NMR,
                                     Technique::SEM, Technique::Other};

// a combo box as the editor of the technique and stage columns
class ComboDelegate : public QStyledItemDelegate {
public:
    ComboDelegate(std::function<QStringList()> items, bool editable, QObject *parent)
        : QStyledItemDelegate(parent), m_items(std::move(items)), m_editable(editable) {}
    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &) const override {
        auto *c = new QComboBox(parent);
        c->addItems(m_items());
        c->setEditable(m_editable);
        return c;
    }
    void setEditorData(QWidget *e, const QModelIndex &i) const override {
        auto *c = static_cast<QComboBox *>(e);
        const QString v = i.data().toString();
        if (c->findText(v) < 0 && m_editable) c->addItem(v);
        c->setCurrentText(v);
    }
    void setModelData(QWidget *e, QAbstractItemModel *m, const QModelIndex &i) const override {
        const QString v = static_cast<QComboBox *>(e)->currentText().trimmed();
        if (!v.isEmpty()) m->setData(i, v);
    }

private:
    std::function<QStringList()> m_items;
    bool m_editable;
};

}  // namespace

ImportDialog::ImportDialog(const QString &folder, QWidget *parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("New sample from a folder"));
    bool truncated = false;
    m_rows = scanFolder(folder, 3000, &truncated);
    auto *v = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    m_name = new QLineEdit(folderSampleName(folder));
    m_chem = new QComboBox;
    m_chem->addItem(QStringLiteral("not listed"), QString());
    for (const Preset &p : presets()) {
        m_chem->addItem(QStringLiteral("%1 (%2)").arg(p.chemistry, p.title), p.chemistry);
        if (folder.contains(p.chemistry, Qt::CaseInsensitive)) m_chem->setCurrentIndex(m_chem->count() - 1);   // the folder's name says it
    }
    form->addRow(QStringLiteral("Name"), m_name);
    form->addRow(QStringLiteral("Chemistry"), m_chem);
    v->addLayout(form);

    m_table = new QTableWidget;
    m_table->setColumnCount(4);
    m_table->setHorizontalHeaderLabels({QStringLiteral("File"), QStringLiteral("Method"), QStringLiteral("Sample"),
                                        QStringLiteral("Method from")});
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked);
    m_table->setItemDelegateForColumn(1, new ComboDelegate([] {
        QStringList l;
        for (Technique t : kTechniques) l << techniqueName(t);
        return l;
    }, false, this));
    m_table->setItemDelegateForColumn(2, new ComboDelegate([this] { return importStages(rows()); }, true, this));
    v->addWidget(m_table, 1);
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        const int r = it->row();
        if (r < 0 || r >= m_rows.size()) return;
        if (it->column() == 1)
            for (Technique t : kTechniques)
                if (techniqueName(t) == it->text()) m_rows[r].technique = t;
        if (it->column() == 2) m_rows[r].stage = it->text().trimmed();
        updateSummary();
    });

    auto *bulk = new QHBoxLayout;
    bulk->addWidget(new QLabel(QStringLiteral("Sample the selected files belong to")));
    m_stageFor = new QComboBox;
    m_stageFor->setEditable(true);
    m_stageFor->setMinimumWidth(200);
    bulk->addWidget(m_stageFor);
    auto *set = new QPushButton(QStringLiteral("Set"));
    connect(set, &QPushButton::clicked, this, &ImportDialog::setSelectedStage);
    bulk->addWidget(set);
    bulk->addStretch(1);
    m_summary = new QLabel;
    bulk->addWidget(m_summary);
    v->addLayout(bulk);
    if (truncated)
        v->addWidget(new QLabel(QStringLiteral("Only the first 3000 files are listed: choose a smaller folder.")));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Create"));
    buttons->button(QDialogButtonBox::Ok)->setEnabled(!m_rows.isEmpty());
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    fill();
    resize(1100, 700);
}

void ImportDialog::fill() {
    const QSignalBlocker b(m_table);
    m_table->setRowCount(m_rows.size());
    for (int r = 0; r < m_rows.size(); ++r) {
        const ImportRow &row = m_rows[r];
        auto *f = new QTableWidgetItem(row.relative + (row.sidecars.isEmpty() ? QString() : QStringLiteral("  (+%1)").arg(row.sidecars.size())));
        f->setFlags(f->flags() & ~Qt::ItemIsEditable);
        f->setToolTip(row.sidecars.isEmpty() ? row.path : row.path + QStringLiteral("\nwith ") + row.sidecars.join(QStringLiteral(", ")));
        m_table->setItem(r, 0, f);
        m_table->setItem(r, 1, new QTableWidgetItem(techniqueName(row.technique)));
        m_table->setItem(r, 2, new QTableWidgetItem(row.stage));
        auto *w = new QTableWidgetItem(!row.suggestion.note.isEmpty() ? row.suggestion.note
                                             : row.suggestion.techniqueFromContent ? QStringLiteral("file type") : row.suggestion.words.join(QStringLiteral(", ")));
        w->setFlags(w->flags() & ~Qt::ItemIsEditable);
        m_table->setItem(r, 3, w);
    }
    m_table->resizeColumnsToContents();
    m_table->setColumnWidth(0, std::min(m_table->columnWidth(0), 560));
    m_table->setColumnWidth(1, std::max(m_table->columnWidth(1), 130));
    m_table->setColumnWidth(2, std::max(m_table->columnWidth(2), 160));
    m_table->horizontalHeader()->setStretchLastSection(true);
    updateSummary();
}

void ImportDialog::setSelectedStage() {
    const QString s = m_stageFor->currentText().trimmed();
    if (s.isEmpty()) return;
    QSet<int> sel;
    for (const QModelIndex &i : m_table->selectionModel()->selectedIndexes()) sel << i.row();
    for (int r : sel) {
        m_rows[r].stage = s;
        m_table->item(r, 2)->setText(s);   // itemChanged keeps m_rows in step too
    }
    updateSummary();
}

void ImportDialog::updateSummary() {
    const QStringList st = importStages(m_rows);
    const QString cur = m_stageFor->currentText();
    {
        const QSignalBlocker b(m_stageFor);
        m_stageFor->clear();
        m_stageFor->addItems(st);
        m_stageFor->setCurrentText(cur.isEmpty() ? st.value(0) : cur);
    }
    m_summary->setText(QStringLiteral("%1 file%2 · %3 sample%4").arg(m_rows.size()).arg(m_rows.size() == 1 ? "" : "s")
                           .arg(st.size()).arg(st.size() == 1 ? "" : "s"));
}

QVector<ImportRow> ImportDialog::rows() const { return m_rows; }
QString ImportDialog::name() const { return m_name->text().trimmed(); }
QString ImportDialog::chemistry() const { return m_chem->currentData().toString(); }
